// Botched Sync for Android — the link to the relay server and the song transfers.
//
// The phone joins the friend-sync group like another copy of Botched Sync, but it
// shares nothing: it says it's a phone (so computers don't list it as a friend),
// reads everyone's song lists, and asks for songs one at a time with the same
// want / file / chunks / end messages the computers use with each other.
// A song being streamed is written to the stream cache as it arrives and played
// from there while it downloads. Saved songs live in the app's music folder.
// License: GPL-3.0-or-later
package app.botchedsync

import android.content.Context
import android.content.SharedPreferences
import android.graphics.BitmapFactory
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.util.Base64
import android.util.Log
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.mapLatest
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.Response
import okhttp3.WebSocket
import okhttp3.WebSocketListener
import okio.ByteString
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.security.MessageDigest
import java.util.UUID
import java.util.concurrent.TimeUnit

const val PLAY = 0
const val PREFETCH = 1
const val SAVE = 2

/** One song on its way from a computer. Read by the player while it's still arriving. */
class Transfer(val peer: String, val song: Song, var purpose: Int, val part: File, val dest: File) {
    @Volatile var size = -1L
    @Volatile var got = 0L
    @Volatile var done = false
    @Volatile var failed: String? = null
    var out: FileOutputStream? = null
    val digest: MessageDigest = MessageDigest.getInstance("SHA-256")
    var lastData = System.currentTimeMillis()
    var lastShown = 0L
    var keep = false   // save it once it's here
}

data class Settings(val server: String, val group: String, val password: String, val name: String) {
    val ready: Boolean get() = server.isNotBlank() && group.length >= 8
}

@OptIn(ExperimentalCoroutinesApi::class)
object Repo {
    private const val TAG = "BotchedSync"
    private const val ID_LEN = 36
    private const val CACHE_LIMIT = 3L * 1024 * 1024 * 1024   // stream cache: 3 GB, oldest go first

    private lateinit var ctx: Context
    private lateinit var prefs: SharedPreferences
    val lock = Object()
    private val main = Handler(Looper.getMainLooper())
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val http = OkHttpClient.Builder()
        .pingInterval(30, TimeUnit.SECONDS)
        .readTimeout(0, TimeUnit.MILLISECONDS)
        .build()

    lateinit var myId: String
        private set
    val settings = MutableStateFlow(Settings("", "", "", ""))
    val status = MutableStateFlow("not set up")
    val online = MutableStateFlow(false)
    val peers = MutableStateFlow<Map<String, Peer>>(emptyMap())
    val saved = MutableStateFlow<Map<String, Song>>(emptyMap())
    val progress = MutableStateFlow<Map<String, Float>>(emptyMap())   // song key -> 0..1 while it arrives
    val waiting = MutableStateFlow<Set<String>>(emptySet())           // queued to be saved
    val cached = MutableStateFlow<Set<String>>(emptySet())            // in the stream cache
    val activity = MutableStateFlow<List<String>>(emptyList())        // newest first, for settings
    val covers = MutableStateFlow(0)                                  // bumps when a cover arrives
    lateinit var library: StateFlow<MusicLibrary>
        private set

    private var ws: WebSocket? = null
    private var backoff = 5
    private val active = HashMap<String, Transfer>()         // peer id -> the song coming from them
    private val byKey = HashMap<String, Transfer>()
    private val queue = ArrayList<Pair<String, Int>>()        // song key, purpose
    private val discarding = HashSet<String>()                // peers whose cancelled song is still arriving
    private val indexParts = HashMap<String, ArrayList<Song>>()
    private val coverAsked = HashSet<String>()
    private val coverPending = HashMap<String, Pair<String, Long>>()   // song key -> album id, when asked
    private val coverQueue = ArrayList<Pair<String, String>>()         // peer id, song key
    private val songIndex = HashMap<String, Song>()                    // every friend's songs by key
    private val holders = HashMap<String, MutableList<String>>()       // song key -> who has it
    private val reconnect = Runnable { connect() }

    private lateinit var streamDir: File
    private lateinit var savedDir: File
    private lateinit var coverDir: File
    private lateinit var peerDir: File

    fun init(context: Context) {
        ctx = context.applicationContext
        prefs = ctx.getSharedPreferences("botched", Context.MODE_PRIVATE)
        myId = prefs.getString("id", null) ?: UUID.randomUUID().toString().also { prefs.edit().putString("id", it).apply() }
        streamDir = File(ctx.cacheDir, "stream").apply { mkdirs() }
        savedDir = File(ctx.getExternalFilesDir(Environment.DIRECTORY_MUSIC) ?: File(ctx.filesDir, "music"), "saved").apply { mkdirs() }
        coverDir = File(ctx.filesDir, "covers").apply { mkdirs() }
        peerDir = File(ctx.filesDir, "peers").apply { mkdirs() }
        streamDir.listFiles()?.filter { it.name.endsWith(".part") }?.forEach { it.delete() }
        cached.value = streamDir.list()?.map { it.substringBefore('.') }?.toSet() ?: emptySet()
        settings.value = Settings(
            prefs.getString("server", "") ?: "",
            prefs.getString("group", "") ?: "",
            prefs.getString("password", "") ?: "",
            prefs.getString("name", "") ?: "",
        )
        loadSaved()
        loadPeers()
        library = combine(peers, saved) { p, s -> p to s }
            .mapLatest { (p, s) ->
                delay(250)
                val sources = HashMap<String, MutableList<String>>()
                val all = ArrayList<Song>()
                for (peer in p.values.sortedBy { it.name.lowercase() }) {
                    if (peer.phone) continue
                    for (song in peer.songs) {
                        sources.getOrPut(song.key) { ArrayList() }.add(peer.id)
                        all.add(song)
                    }
                }
                all.addAll(s.values.filter { !it.key.startsWith("bk") })   // saved book parts belong to books
                MusicLibrary.build(all, sources)
            }
            .stateIn(scope, SharingStarted.Eagerly, MusicLibrary())
        watchdog()
        connect()
    }

    // ---- settings ----

    fun configure(server: String, group: String, password: String, name: String) {
        val s = Settings(server.trim(), group.trim(), password, name.trim().ifEmpty { "phone" })
        prefs.edit().putString("server", s.server).putString("group", s.group)
            .putString("password", s.password).putString("name", s.name).apply()
        settings.value = s
        backoff = 5
        connect()
    }

    /** botched://pair?s=server&g=group&p=password&n=name, from the code on the computer's settings page. */
    /** The computer this phone belongs to (its podcasts show here). From the pairing code, or picked in settings. */
    fun ownerId(): String = prefs.getString("owner", "") ?: ""

    fun setOwner(id: String) {
        prefs.edit().putString("owner", id).apply()
        main.post { Pods.connected(); Books.connected() }
    }

    fun pairFrom(text: String): Boolean {
        val uri = android.net.Uri.parse(text.trim())
        if (uri.scheme != "botched" || uri.host != "pair") return false
        val server = uri.getQueryParameter("s") ?: return false
        val group = uri.getQueryParameter("g") ?: return false
        val name = uri.getQueryParameter("n")?.takeIf { it.isNotBlank() }?.let { "$it's phone" } ?: "phone"
        setOwner(uri.getQueryParameter("i") ?: "")   // the computer that showed the code: podcasts sync with it
        configure(server, group, uri.getQueryParameter("p") ?: "", name)
        return true
    }

    private val purposeName = arrayOf("play", "next up", "save")

    fun note(text: String) {
        val t = java.text.SimpleDateFormat("h:mm:ss", java.util.Locale.US).format(java.util.Date())
        activity.value = (listOf("$t  $text") + activity.value).take(60)
    }

    private fun who(peer: String) = peers.value[peer]?.name?.ifBlank { null } ?: "someone"

    // ---- connection ----

    fun connect() {
        val s = settings.value
        main.removeCallbacks(reconnect)
        ws?.cancel()
        ws = null
        if (!s.ready) {
            status.value = "not set up"
            return
        }
        val url = if (s.server.contains("://")) s.server else "wss://${s.server}"
        status.value = "connecting..."
        val request = try {
            Request.Builder().url(url.replaceFirst("wss://", "https://").replaceFirst("ws://", "http://")).build()
        } catch (e: IllegalArgumentException) {
            status.value = "that server address doesn't look right"
            return
        }
        ws = http.newWebSocket(request, object : WebSocketListener() {
            override fun onOpen(webSocket: WebSocket, response: Response) {
                val hello = JSONObject()
                    .put("t", "hello").put("group", s.group).put("id", myId)
                    .put("name", s.name).put("password", s.password).put("v", 1)
                webSocket.send(hello.toString())
            }

            override fun onMessage(webSocket: WebSocket, text: String) {
                if (webSocket !== ws) return
                try {
                    onText(JSONObject(text))
                } catch (e: Exception) {
                    Log.w(TAG, "bad message", e)
                }
            }

            override fun onMessage(webSocket: WebSocket, bytes: ByteString) {
                if (webSocket !== ws) return
                onBinary(bytes)
            }

            override fun onFailure(webSocket: WebSocket, t: Throwable, response: Response?) {
                if (webSocket === ws) lost("can't reach the server (${t.message ?: "no connection"})")
            }

            override fun onClosed(webSocket: WebSocket, code: Int, reason: String) {
                if (webSocket === ws) lost("lost the connection to the server")
            }
        })
    }

    /** Try again now, e.g. when the app comes back to the front. */
    fun reconnectIfNeeded() {
        if (!online.value && settings.value.ready) {
            backoff = 5
            connect()
        }
    }

    private fun lost(why: String) {
        ws = null
        main.post { Party.connectionLost() }
        online.value = false
        status.value = why
        synchronized(lock) {
            for (t in active.values.toList()) fail(t, "the connection dropped", retry = false)
            peers.value = peers.value.mapValues { it.value.copy(online = false) }
        }
        note(why)
        main.postDelayed(reconnect, backoff * 1000L)
        backoff = minOf(backoff * 2, 120)
    }

    private fun send(o: JSONObject, to: String) {
        ws?.send(o.put("to", to).toString())
    }

    fun sendMessage(o: JSONObject, to: String) = send(o, to)

    /** Bytes waiting to go out; listen-party uploads hold back while this is large. */
    fun sendBacklog(): Long = ws?.queueSize() ?: Long.MAX_VALUE

    // ---- messages ----

    private fun onText(m: JSONObject) {
        val t = m.optString("t")
        val from = m.optString("from")
        when (t) {
            "error" -> {
                status.value = "the server said: " + m.optString("message")
                note(status.value)
                ws?.close(1000, null)
                ws = null
                online.value = false
                if (m.optString("code") != "password") main.postDelayed(reconnect, 60_000)
                return
            }
            "welcome" -> {
                backoff = 5
                online.value = true
                synchronized(lock) {
                    val p = peers.value.mapValues { it.value.copy(online = false) }.toMutableMap()
                    val list = m.optJSONArray("peers") ?: JSONArray()
                    for (i in 0 until list.length()) {
                        val o = list.getJSONObject(i)
                        val id = o.optString("id")
                        p[id] = (p[id] ?: Peer(id, o.optString("name"), true)).copy(name = o.optString("name"), online = true)
                    }
                    peers.value = p
                }
                updateStatus()
                sendProfile("*")
                main.post { Pods.connected(); Books.connected() }
                return
            }
            "join" -> {
                val id = m.optString("id")
                synchronized(lock) {
                    val p = peers.value.toMutableMap()
                    p[id] = (p[id] ?: Peer(id, m.optString("name"), true)).copy(name = m.optString("name"), online = true)
                    peers.value = p
                }
                updateStatus()
                sendProfile(id)
                main.post { Pods.peerOnline(id); Books.peerOnline(id) }
                return
            }
            "leave" -> {
                val id = m.optString("id")
                main.post { Party.peerLeft(id) }
                synchronized(lock) {
                    peers.value[id]?.let { peers.value = peers.value + (id to it.copy(online = false)) }
                    active[id]?.let { fail(it, "they went offline", retry = true) }
                    discarding.remove(id)
                }
                updateStatus()
                return
            }
            "check" -> {
                // "Does anyone have this album?" The phone keeps no library of its own.
                send(JSONObject().put("t", "check-result").put("id", m.opt("id")).put("albums", JSONArray()), "relay")
                return
            }
        }
        if (from.isEmpty()) return
        if (t.startsWith("party-")) {
            main.post { Party.onMessage(m) }
            return
        }
        if (t.startsWith("pod-")) {
            main.post { Pods.onMessage(m) }
            return
        }
        if (t.startsWith("book-")) {
            main.post { Books.onMessage(m) }
            return
        }
        when (t) {
            "profile" -> synchronized(lock) {
                val old = peers.value[from] ?: Peer(from, "", true)
                peers.value = peers.value + (from to old.copy(
                    name = m.optString("name").ifBlank { old.name }.take(60),
                    phone = m.optString("device") == "phone",
                ))
                if (old.phone != (m.optString("device") == "phone")) reindex()
            }
            "index" -> {
                val part = m.optInt("part")
                val parts = m.optInt("parts", 1)
                val list = if (part == 0) ArrayList<Song>().also { indexParts[from] = it } else indexParts[from] ?: return
                val songs = m.optJSONArray("songs") ?: JSONArray()
                for (i in 0 until songs.length()) Song.fromJson(songs.optJSONArray(i) ?: continue)?.let { list.add(it) }
                if (part + 1 >= parts) {
                    indexParts.remove(from)
                    synchronized(lock) {
                        val old = peers.value[from] ?: Peer(from, m.optString("name"), true)
                        val peer = old.copy(name = m.optString("name").ifBlank { old.name }, songs = list, online = true)
                        peers.value = peers.value + (from to peer)
                        reindex()
                        savePeer(peer)
                        startNext(from)
                    }
                    updateStatus()
                }
            }
            "cover" -> gotCover(m.optString("k"), m.optString("img"))
            "file" -> synchronized(lock) {
                val tr = active[from] ?: return
                if (tr.song.key != m.optString("k")) return
                discarding.remove(from)
                tr.size = m.optDouble("size", 0.0).toLong()
                tr.out = FileOutputStream(tr.part)
                note("${who(from)} started sending \"${tr.song.title}\"")
                tr.lastData = System.currentTimeMillis()
                lock.notifyAll()
            }
            "end" -> synchronized(lock) {
                val tr = active[from] ?: return
                if (tr.song.key != m.optString("k") || tr.out == null) return
                tr.out?.close()
                tr.out = null
                val hash = tr.digest.digest().joinToString("") { "%02x".format(it) }
                if (tr.got != tr.size || hash != m.optString("sha256")) {
                    fail(tr, "it didn't arrive intact", retry = true)
                    return
                }
                tr.part.renameTo(tr.dest)
                tr.done = true
                note("got \"${tr.song.title}\" from ${who(from)} (${tr.size / 1024} KB)")
                finish(tr)
                cached.value = cached.value + tr.song.key
                if (tr.keep || tr.purpose == SAVE) keepSong(tr.song)
                lock.notifyAll()
                trimCache()
                startNext(from)
            }
            "nope" -> synchronized(lock) {
                val tr = active[from] ?: return
                if (tr.song.key == m.optString("k")) fail(tr, "they don't have it any more", retry = true)
            }
        }
    }

    private fun onBinary(bytes: ByteString) {
        if (bytes.size < ID_LEN) return
        val from = bytes.substring(0, ID_LEN).utf8()
        synchronized(lock) {
            if (from in discarding) {
                active[from]?.lastData = System.currentTimeMillis()
                return
            }
            val tr = active[from] ?: return
            val out = tr.out ?: return
            val chunk = bytes.substring(ID_LEN).toByteArray()
            out.write(chunk)
            out.flush()
            tr.digest.update(chunk)
            tr.got += chunk.size
            tr.lastData = System.currentTimeMillis()
            if (tr.got > tr.size + 512 * 1024) {
                fail(tr, "too much data", retry = false)
                return
            }
            lock.notifyAll()
            if (tr.lastData - tr.lastShown > 300) {
                tr.lastShown = tr.lastData
                progress.value = progress.value + (tr.song.key to (if (tr.size > 0) tr.got.toFloat() / tr.size else 0f))
            }
        }
    }

    private fun sendProfile(to: String) {
        send(JSONObject().put("t", "profile").put("name", settings.value.name).put("matrix", "")
            .put("pic", "").put("device", "phone"), to)
    }

    private fun updateStatus() {
        if (!online.value) return
        val friends = peers.value.values.filter { it.online && !it.phone }
        status.value = when (friends.size) {
            0 -> "connected, but no one's computer is on"
            1 -> "connected to ${friends[0].name}"
            else -> "connected to ${friends.joinToString(", ") { it.name }}"
        }
    }

    // ---- songs on the phone ----

    fun localFile(key: String): File? {
        val s = saved.value[key]
        if (s != null) File(savedDir, "$key.${s.fileExt}").takeIf { it.exists() }?.let { return it }
        if (key !in cached.value) return null
        songIndex[key]?.let { song -> File(streamDir, "$key.${song.fileExt}").takeIf { it.exists() }?.let { return it } }
        return streamDir.listFiles { f -> f.name.startsWith("$key.") && !f.name.endsWith(".part") }?.firstOrNull()
    }

    private fun reindex() {
        songIndex.clear()
        holders.clear()
        for (p in peers.value.values) {
            if (p.phone) continue
            for (s in p.songs) {
                songIndex.putIfAbsent(s.key, s)
                holders.getOrPut(s.key) { ArrayList(2) }.add(p.id)
            }
        }
    }

    private fun onlineHolders(key: String): List<String> {
        extraSongs[key]?.let { (_, peer) -> return if (peers.value[peer]?.online == true) listOf(peer) else emptyList() }
        return holders[key]?.filter { id -> peers.value[id]?.let { it.online && !it.phone } == true } ?: emptyList()
    }

    // Files that aren't songs in anyone's library but can be fetched the same way: your
    // computer's audiobook parts (Books.kt). Key -> (what it is, who has it).
    private val extraSongs = HashMap<String, Pair<Song, String>>()

    fun setExtraSongs(peer: String, songs: List<Song>) {
        synchronized(lock) {
            extraSongs.clear()
            if (peer.isNotEmpty()) songs.forEach { extraSongs[it.key] = it to peer }
        }
    }

    fun isLocal(key: String) = saved.value.containsKey(key) || key in cached.value

    /** Where a song can come from right now: someone online who has it. */
    private fun sourceFor(key: String): String? {
        val who = onlineHolders(key)
        return who.firstOrNull { it !in active } ?: who.firstOrNull()
    }

    fun songFor(key: String): Song? = saved.value[key] ?: songIndex[key] ?: extraSongs[key]?.first

    /** Someone online has it, so it can be streamed the usual way. */
    fun canStream(key: String): Boolean = synchronized(lock) { songIndex.containsKey(key) && onlineHolders(key).isNotEmpty() }

    /** Who online has this song in their shared music. */
    fun holdersOf(key: String): List<String> = synchronized(lock) { onlineHolders(key) }

    fun nameOf(id: String): String = peers.value[id]?.name?.ifBlank { null } ?: "a friend"

    /** Where a listen-party song fetched from the host goes: the stream cache. */
    fun partyFile(key: String, ext: String): File =
        File(streamDir, "$key.${ext.lowercase().filter { it.isLetterOrDigit() }.ifEmpty { "mp3" }}")

    /** A file the player can't read (say, WMA from before the computer converted for phones): drop it so it's fetched again. */
    fun forgetCached(key: String) {
        synchronized(lock) {
            streamDir.listFiles { f -> f.name.startsWith("$key.") }?.forEach { it.delete() }
            cached.value = cached.value - key
            if (saved.value.containsKey(key)) unsave(listOfNotNull(saved.value[key]))
        }
    }

    fun markCached(key: String) {
        cached.value = cached.value + key
    }

    /**
     * Start (or join) the transfer of a song. Returns null when it's already on the phone,
     * or throws when nobody online has it.
     */
    fun request(key: String, purpose: Int): Transfer? {
        synchronized(lock) {
            if (localFile(key) != null) return null
            byKey[key]?.let { if (purpose < it.purpose) it.purpose = purpose; return it }
            val song = songFor(key) ?: throw java.io.IOException("unknown song")
            val peer = sourceFor(key) ?: throw java.io.IOException("nobody who has this song is online")
            if (purpose == PLAY && active[peer]?.purpose != PLAY) {
                preempt(peer)
                return start(peer, song, purpose)
            }
            if (active.containsKey(peer)) {
                queue.removeAll { it.first == key }
                val at = queue.indexOfFirst { it.second > purpose }.let { if (it < 0) queue.size else it }
                queue.add(at, key to purpose)
                if (purpose == SAVE) waiting.value = waiting.value + key
                lock.notifyAll()
                return null
            }
            return start(peer, song, purpose)
        }
    }

    /** Waits (on the player's loading thread) until the song is coming, or fails. */
    fun awaitTransfer(key: String, timeoutMs: Long): Transfer? {
        val end = System.currentTimeMillis() + timeoutMs
        var seen: Transfer? = null
        synchronized(lock) {
            while (true) {
                if (localFile(key) != null) return null
                val t = byKey[key]
                if (t != null) seen = t
                if (t != null && (t.out != null || t.done || t.failed != null)) return t
                if (t == null && queue.none { it.first == key }) {
                    // it was tried and failed (not just stopped to make way): say why instead of asking again
                    seen?.failed?.let { if (it != "skipped") throw java.io.IOException(it) }
                    // fell out of the queue (failed) or never got in: ask again
                    request(key, PLAY)?.let { if (it.out != null) return it }
                }
                val left = end - System.currentTimeMillis()
                if (left <= 0) throw java.io.IOException("the song didn't start in time")
                lock.wait(minOf(left, 500))
            }
        }
    }

    private fun start(peer: String, song: Song, purpose: Int): Transfer {
        val tr = Transfer(peer, song, purpose, File(streamDir, "${song.key}.part"), File(streamDir, "${song.key}.${song.fileExt}"))
        tr.part.delete()
        active[peer] = tr
        byKey[song.key] = tr
        waiting.value = waiting.value - song.key
        progress.value = progress.value + (song.key to 0f)
        send(JSONObject().put("t", "want").put("k", song.key), peer)
        note("asking ${who(peer)} for \"${song.title}\" (${purposeName[purpose]})")
        lock.notifyAll()
        return tr
    }

    private fun finish(tr: Transfer) {
        if (active[tr.peer] === tr) active.remove(tr.peer)
        if (byKey[tr.song.key] === tr) byKey.remove(tr.song.key)
        progress.value = progress.value - tr.song.key
    }

    private fun fail(tr: Transfer, why: String, retry: Boolean, next: Boolean = true) {
        Log.i(TAG, "\"${tr.song.title}\": $why")
        note("stopped \"${tr.song.title}\": $why")
        try { tr.out?.close() } catch (_: Exception) {}
        tr.out = null
        tr.part.delete()
        tr.failed = why
        finish(tr)
        lock.notifyAll()
        if (retry && ws != null) {
            // someone else may have it
            val other = onlineHolders(tr.song.key).firstOrNull { it != tr.peer }
            if (other != null && tr.purpose != PREFETCH) {
                queue.add(0, tr.song.key to tr.purpose)
                if (!active.containsKey(other)) startNext(other)
            }
        }
        if (next) startNext(tr.peer)
    }

    private fun startNext(peer: String) {
        if (active.containsKey(peer)) return
        val it = queue.iterator()
        while (it.hasNext()) {
            val (key, purpose) = it.next()
            if (localFile(key) != null || byKey.containsKey(key)) {
                it.remove(); continue
            }
            if (peer !in onlineHolders(key)) continue
            it.remove()
            val song = songFor(key) ?: continue
            start(peer, song, purpose)
            return
        }
    }

    /**
     * The player moved to this song: anything else being streamed from the same
     * computer is stopped (saves go back in the queue), so this one comes next.
     */
    fun focus(key: String) {
        synchronized(lock) {
            queue.removeAll { it.second == PREFETCH }   // "next song" guesses from before are stale now
            if (localFile(key) != null || byKey.containsKey(key)) return
            val peer = sourceFor(key) ?: return
            val song = songFor(key) ?: return
            queue.removeAll { it.first == key }
            if (active.containsKey(peer)) preempt(peer)
            start(peer, song, PLAY)
        }
    }

    /** Stop what's coming from this computer (a save goes back in the queue) to make way for a song to play. */
    private fun preempt(peer: String) {
        val cur = active[peer] ?: return
        if (cur.purpose == SAVE || cur.keep) queue.add(cur.song.key to SAVE)
        send(JSONObject().put("t", "cancel").put("k", cur.song.key), peer)
        discarding.add(peer)   // older computers send the rest anyway: ignore it
        fail(cur, "skipped", retry = false, next = false)
    }

    // ---- saving for offline ----

    fun save(songs: List<Song>) {
        synchronized(lock) {
            for (s in songs) {
                if (saved.value.containsKey(s.key)) continue
                if (localFile(s.key) != null) {
                    keepSong(s); continue
                }
                val coming = byKey[s.key]
                if (coming != null) {
                    coming.keep = true; continue
                }
                try {
                    request(s.key, SAVE)
                } catch (e: java.io.IOException) {
                    // nobody online has it right now
                }
            }
        }
    }

    fun unsave(songs: List<Song>) {
        synchronized(lock) {
            val s = saved.value.toMutableMap()
            for (song in songs) {
                s.remove(song.key)
                File(savedDir, "${song.key}.${song.fileExt}").delete()
                queue.removeAll { it.first == song.key && it.second == SAVE }
                byKey[song.key]?.keep = false
            }
            waiting.value = waiting.value - songs.map { it.key }.toSet()
            saved.value = s
            writeSaved()
        }
    }

    private fun keepSong(song: Song) {
        val src = localFile(song.key) ?: return
        val dst = File(savedDir, "${song.key}.${song.fileExt}")
        if (src != dst) {
            try {
                src.copyTo(dst, overwrite = true)
            } catch (e: Exception) {
                Log.w(TAG, "couldn't save ${song.title}", e)
                return
            }
            src.delete()
            cached.value = cached.value - song.key
        }
        saved.value = saved.value + (song.key to song)
        waiting.value = waiting.value - song.key
        writeSaved()
    }

    private fun loadSaved() {
        val f = File(ctx.filesDir, "saved.json")
        if (!f.exists()) return
        try {
            val a = JSONArray(f.readText())
            val map = LinkedHashMap<String, Song>()
            for (i in 0 until a.length()) Song.fromJson(a.getJSONArray(i))?.let {
                if (File(savedDir, "${it.key}.${it.fileExt}").exists()) map[it.key] = it
            }
            saved.value = map
        } catch (e: Exception) {
            Log.w(TAG, "saved list unreadable", e)
        }
    }

    private fun writeSaved() {
        val a = JSONArray()
        for (s in saved.value.values) a.put(s.toJson())
        val f = File(ctx.filesDir, "saved.json.tmp")
        f.writeText(a.toString())
        f.renameTo(File(ctx.filesDir, "saved.json"))
    }

    fun savedBytes(): Long = savedDir.listFiles()?.sumOf { it.length() } ?: 0
    fun cacheBytes(): Long = streamDir.listFiles()?.sumOf { it.length() } ?: 0

    fun clearCache() {
        synchronized(lock) {
            streamDir.listFiles()?.forEach { f ->
                if (!f.name.endsWith(".part")) f.delete()
            }
            cached.value = emptySet()
        }
    }

    private fun trimCache() {
        val files = streamDir.listFiles()?.filter { !it.name.endsWith(".part") }?.sortedBy { it.lastModified() } ?: return
        var total = files.sumOf { it.length() }
        for (f in files) {
            if (total <= CACHE_LIMIT) break
            total -= f.length()
            f.delete()
            cached.value = cached.value - f.name.substringBefore('.')
        }
    }

    /** Stops transfers that went quiet, and covers that never came. */
    private fun watchdog() {
        main.postDelayed(object : Runnable {
            override fun run() {
                val now = System.currentTimeMillis()
                synchronized(lock) {
                    for (t in active.values.toList())
                        if (now - t.lastData > 45_000) fail(t, "it stopped arriving", retry = true)
                    coverPending.entries.removeAll { now - it.value.second > 15_000 }
                    pumpCovers()
                }
                main.postDelayed(this, 5_000)
            }
        }, 5_000)
    }

    // ---- people's song lists, kept for when they're offline ----

    private fun savePeer(p: Peer) {
        val a = JSONArray()
        for (s in p.songs) a.put(s.toJson())
        val o = JSONObject().put("name", p.name).put("phone", p.phone).put("songs", a)
        scope.launch(Dispatchers.IO) {
            val tmp = File(peerDir, "${p.id}.tmp")
            tmp.writeText(o.toString())
            tmp.renameTo(File(peerDir, "${p.id}.json"))
        }
    }

    private fun loadPeers() {
        val map = HashMap<String, Peer>()
        for (f in peerDir.listFiles { f -> f.name.endsWith(".json") } ?: emptyArray()) {
            try {
                val o = JSONObject(f.readText())
                val a = o.optJSONArray("songs") ?: JSONArray()
                val songs = ArrayList<Song>(a.length())
                for (i in 0 until a.length()) Song.fromJson(a.getJSONArray(i))?.let { songs.add(it) }
                val id = f.name.removeSuffix(".json")
                map[id] = Peer(id, o.optString("name"), false, o.optBoolean("phone"), songs)
            } catch (e: Exception) {
                f.delete()
            }
        }
        peers.value = map
        reindex()
    }

    fun forgetPeer(id: String) {
        synchronized(lock) {
            peers.value = peers.value - id
            reindex()
            File(peerDir, "$id.json").delete()
        }
    }

    // ---- album covers (asked from whoever has the album, kept on the phone) ----

    fun coverFile(albumId: String) = File(coverDir, sha1Hex(albumId) + ".jpg")

    fun wantCover(album: Album) {
        if (coverFile(album.id).exists()) return
        synchronized(lock) {
            if (!coverAsked.add(album.id)) return
            for (s in album.songs) {
                val peer = onlineHolders(s.key).firstOrNull() ?: continue
                coverQueue.add(peer to s.key)
                coverPending[s.key] = album.id to Long.MAX_VALUE
                break
            }
            if (coverQueue.isEmpty()) coverAsked.remove(album.id)   // try again once someone's online
            pumpCovers()
        }
    }

    private fun pumpCovers() {
        val inFlight = coverPending.values.count { it.second != Long.MAX_VALUE }
        var room = 3 - inFlight
        while (room > 0 && coverQueue.isNotEmpty()) {
            val (peer, key) = coverQueue.removeAt(0)
            val album = coverPending[key]?.first ?: continue
            coverPending[key] = album to System.currentTimeMillis()
            send(JSONObject().put("t", "getcover").put("k", key), peer)
            room--
        }
    }

    private fun gotCover(key: String, b64: String) {
        val album = synchronized(lock) { coverPending.remove(key)?.first.also { pumpCovers() } } ?: return
        try {
            val bytes = Base64.decode(b64, Base64.DEFAULT)
            val opts = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size, opts)
            if (opts.outWidth <= 0) return
            coverFile(album).writeBytes(bytes)
            covers.value = covers.value + 1
        } catch (e: Exception) {
            Log.w(TAG, "bad cover", e)
        }
    }
}
