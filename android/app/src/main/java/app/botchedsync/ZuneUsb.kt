// Botched Sync for Android — Zune syncing over the phone's USB port (testing build).
//
// Plug the Zune into the phone (USB-C OTG adapter + Zune cable), allow Botched Sync
// to use it, and the songs saved on the phone go onto the Zune, put into their albums
// like the computer does. libzune does the talking (src/main/cpp); this file asks
// Android for the Zune and keeps it to one job at a time.
//
// Only in builds made with -PzuneUsb=true (BuildConfig.ZUNE_USB); the regular app
// never loads the native part.
// License: GPL-3.0-or-later
package app.botchedsync

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbManager
import android.net.Uri
import android.os.Build
import android.util.Log
import androidx.core.content.ContextCompat
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.launch
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** libzune, through src/main/cpp/zune_jni.c. Every call blocks; only ZuneUsb's one thread calls them. */
object ZuneNative {
    external fun init(home: String)
    external fun connect(fd: Int): String
    external fun disconnect()
    external fun tracks(): String
    external fun send(path: String, title: String, artist: String, album: String, genre: String, trackNo: Int, durationMs: Int): Long
    external fun linkAlbum(name: String, artist: String, genre: String, ids: IntArray): Int
    external fun remove(id: Long): Int
    external fun finish(): Int
    external fun abort()
    external fun lastError(): String
}

data class ZuneSong(val id: Long, val title: String, val artist: String, val album: String, val ms: Long, val size: Long)

data class ZuneState(
    val supported: Boolean = BuildConfig.ZUNE_USB,
    val plugged: Boolean = false,        // a Zune is on the USB port
    val connected: Boolean = false,      // talking to it
    val busy: Boolean = false,
    val name: String = "",
    val model: String = "",
    val capacity: Long = 0,
    val free: Long = 0,
    val songs: List<ZuneSong> = emptyList(),
    val status: String = "Plug your Zune into the phone's USB port.",
    val done: Int = 0,                   // while sending
    val total: Int = 0,
)

@OptIn(ExperimentalCoroutinesApi::class)
object ZuneUsb {
    private const val TAG = "BotchedZune"
    private const val ACTION_PERMISSION = "botched.ZUNE_USB_PERMISSION"
    private const val VID = 0x045E                       // Microsoft
    private val PIDS = setOf(0x0710, 0x063E)             // Zune 4/8/16/30/80/120, Zune HD
    // what the Zune plays as it is (others would need converting first, not done yet)
    val PLAYS = setOf("mp3", "m4a", "aac", "wma", "mp4")

    val state = MutableStateFlow(ZuneState())
    private lateinit var ctx: Context
    private lateinit var usb: UsbManager
    private var conn: UsbDeviceConnection? = null
    private var device: UsbDevice? = null
    private var loaded = false
    @Volatile private var stopping = false
    // one job at a time on one thread: libzune isn't meant to be called from two at once
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO.limitedParallelism(1))

    val keysFile: File get() = File(ctx.filesDir, ".mtpz-data")
    val hasKeys: Boolean get() = ::ctx.isInitialized && keysFile.length() > 0

    fun init(context: Context) {
        if (!BuildConfig.ZUNE_USB || ::ctx.isInitialized) return
        ctx = context.applicationContext
        usb = ctx.getSystemService(Context.USB_SERVICE) as UsbManager
        loaded = runCatching { System.loadLibrary("botchedzune"); ZuneNative.init(ctx.filesDir.absolutePath); true }
            .onFailure { Log.e(TAG, "native part didn't load", it) }.getOrDefault(false)
        val filter = IntentFilter().apply {
            addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED)
            addAction(UsbManager.ACTION_USB_DEVICE_DETACHED)
            addAction(ACTION_PERMISSION)
        }
        ContextCompat.registerReceiver(ctx, object : BroadcastReceiver() {
            override fun onReceive(c: Context, i: Intent) {
                val d = deviceFrom(i)
                when (i.action) {
                    UsbManager.ACTION_USB_DEVICE_ATTACHED -> if (d != null && isZune(d)) look()
                    UsbManager.ACTION_USB_DEVICE_DETACHED -> if (d != null && d.deviceName == device?.deviceName) unplugged()
                    ACTION_PERMISSION -> if (i.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false) && d != null) open(d)
                        else set { it.copy(status = "Botched Sync wasn't allowed to use the Zune. Unplug it and plug it back in to be asked again.") }
                }
            }
        }, filter, ContextCompat.RECEIVER_NOT_EXPORTED)
        look()
    }

    private fun deviceFrom(i: Intent): UsbDevice? =
        if (Build.VERSION.SDK_INT >= 33) i.getParcelableExtra(UsbManager.EXTRA_DEVICE, UsbDevice::class.java)
        else @Suppress("DEPRECATION") i.getParcelableExtra(UsbManager.EXTRA_DEVICE)

    private fun isZune(d: UsbDevice) = d.vendorId == VID && d.productId in PIDS
    private fun set(f: (ZuneState) -> ZuneState) { state.value = f(state.value) }

    /** Is a Zune plugged in? Ask to use it (Android shows "allow Botched Sync to access Zune?"). */
    fun look() {
        if (!::ctx.isInitialized) return
        if (!loaded) { set { it.copy(status = "This build can't talk to a Zune (its native part didn't load).") }; return }
        val d = usb.deviceList.values.firstOrNull { isZune(it) }
        if (d == null) {
            if (state.value.plugged) unplugged()
            return
        }
        if (conn != null && d.deviceName == device?.deviceName) return   // already talking to it
        set { it.copy(plugged = true, status = "Zune found.") }
        if (usb.hasPermission(d)) open(d)
        else {
            val flags = PendingIntent.FLAG_UPDATE_CURRENT or (if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0)
            val pi = PendingIntent.getBroadcast(ctx, 0, Intent(ACTION_PERMISSION).setPackage(ctx.packageName), flags)
            usb.requestPermission(d, pi)
            set { it.copy(status = "Allow Botched Sync to use the Zune.") }
        }
    }

    private fun open(d: UsbDevice) {
        scope.launch {
            set { it.copy(busy = true, status = "Connecting to the Zune...") }
            closeQuietly()
            val c = usb.openDevice(d)
            if (c == null) {
                set { it.copy(busy = false, status = "Android wouldn't open the Zune. Unplug it and try again.") }
                return@launch
            }
            conn = c
            device = d
            val r = JSONObject(ZuneNative.connect(c.fileDescriptor))
            if (!r.optBoolean("ok")) {
                closeQuietly()
                val why = r.optString("error")
                set { it.copy(busy = false, connected = false, status = "Couldn't connect: $why" +
                    if (!hasKeys) "\nImport your Zune keys file first (below)." else "") }
                return@launch
            }
            set { it.copy(connected = true, name = r.optString("name"), model = r.optString("model"),
                capacity = r.optLong("capacity"), free = r.optLong("free"), status = "Reading what's on it...") }
            readSongs()
            set { it.copy(busy = false, status = "Connected.") }
        }
    }

    private fun readSongs() {
        val a = JSONArray(ZuneNative.tracks())
        val list = (0 until a.length()).map { i ->
            val o = a.getJSONObject(i)
            ZuneSong(o.optLong("id"), o.optString("title"), o.optString("artist"), o.optString("album"),
                o.optLong("durationMs"), o.optLong("size"))
        }
        set { it.copy(songs = list) }
    }

    private fun closeQuietly() {
        runCatching { if (state.value.connected || conn != null) ZuneNative.disconnect() }
        runCatching { conn?.close() }
        conn = null
        device = null
    }

    private fun unplugged() {
        stopping = true
        runCatching { ZuneNative.abort() }
        scope.launch {
            closeQuietly()
            stopping = false
            state.value = ZuneState(status = "Zune unplugged.")
        }
    }

    // ---- what to send ----

    private fun same(title: String, artist: String) = norm(title) + "\u001F" + norm(artist)

    /** Saved songs the Zune doesn't have yet, and how many of those it can't play as they are. */
    fun toSend(): Pair<List<Song>, Int> {
        val have = state.value.songs.mapTo(HashSet()) { same(it.title, it.artist) }
        val missing = Repo.saved.value.values.filter { same(it.title, it.artist) !in have && same(it.title, it.shownArtist) !in have }
        val ok = missing.filter { it.fileExt in PLAYS && Repo.localFile(it.key) != null }
        return ok to (missing.size - ok.size)
    }

    fun stop() {
        stopping = true
        runCatching { ZuneNative.abort() }
    }

    /** Send these songs, then put them into their albums. */
    fun send(songs: List<Song>) {
        if (songs.isEmpty() || state.value.busy || !state.value.connected) return
        scope.launch {
            stopping = false
            set { it.copy(busy = true, done = 0, total = songs.size, status = "Sending ${songs.size} songs...") }
            val byAlbum = LinkedHashMap<String, MutableList<Int>>()
            val albumInfo = HashMap<String, Triple<String, String, String>>()   // name, artist, genre
            var sent = 0
            var failed = 0
            var lastError = ""
            for ((i, s) in songs.withIndex()) {
                if (stopping) break
                val f = Repo.localFile(s.key)
                set { it.copy(done = i, status = "Sending ${i + 1} of ${songs.size}: ${s.title}") }
                val id = if (f == null) -1L else ZuneNative.send(f.absolutePath, s.title, s.artist.ifBlank { s.shownArtist },
                    s.shownAlbum, s.genre, s.track, s.ms.toInt())
                if (id <= 0) {
                    failed++
                    lastError = ZuneNative.lastError()
                    Log.w(TAG, "couldn't send ${s.title}: $lastError")
                    continue
                }
                sent++
                byAlbum.getOrPut(s.albumId) { ArrayList() }.add(id.toInt())
                albumInfo[s.albumId] = Triple(s.shownAlbum, s.shownArtist, s.genre)
            }
            set { it.copy(done = songs.size, status = "Putting the songs into their albums...") }
            for ((key, ids) in byAlbum) {
                val (name, artist, genre) = albumInfo.getValue(key)
                if (ZuneNative.linkAlbum(name, artist, genre, ids.toIntArray()) < 0)
                    Log.w(TAG, "album $name: ${ZuneNative.lastError()}")
            }
            if (sent > 0) ZuneNative.finish()
            runCatching { readSongs() }
            set { it.copy(busy = false, status = buildString {
                append(if (stopping) "Stopped. " else "Done. ")
                append("$sent sent")
                if (failed > 0) append(", $failed didn't go ($lastError)")
                append(".")
            }) }
            stopping = false
        }
    }

    /** The Zune keys file (.mtpz-data) from your computer: the Zune makes us prove who we are with it. */
    fun importKeys(uri: Uri): Boolean = runCatching {
        ctx.contentResolver.openInputStream(uri)!!.use { inp -> keysFile.outputStream().use { inp.copyTo(it) } }
        keysFile.length() > 0
    }.getOrDefault(false).also { if (it) look() }
}
