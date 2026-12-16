// Botched Sync for Android — your audiobooks, with your place kept in step with your computer.
//
// The list of books comes from Botched Sync on your computer (the one the phone was paired
// with), over the relay (see app/phonebooks.h). Parts are fetched with the same transfers as
// songs, so they stream while they arrive and can be saved for offline. Where you are in each
// book (part and spot) goes both ways and the newest wins: stop on the phone, carry on at the
// computer, and the other way round. Changes made while the computer is off go when it's back.
// License: GPL-3.0-or-later
package app.botchedsync

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.util.Base64
import android.util.Log
import kotlinx.coroutines.flow.MutableStateFlow
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

data class Book(
    val id: String,
    val title: String,
    val author: String,
    val series: String,
    val seriesIndex: Double,
    val parts: List<Song>,
) {
    val ms: Long get() = parts.sumOf { it.ms }
}

/** Where you are in a book: part (from 1) and the spot in it. */
data class BookSpot(val part: Int, val ms: Long, val at: Long)

object Books {
    private const val TAG = "BotchedBooks"
    private lateinit var ctx: Context
    private val main = Handler(Looper.getMainLooper())

    val books = MutableStateFlow<List<Book>>(emptyList())
    val spots = MutableStateFlow<Map<String, BookSpot>>(emptyMap())
    val covers = MutableStateFlow(0)
    val status = MutableStateFlow("")

    private val pending = HashSet<String>()          // book ids whose spot isn't sent yet
    private val coverAsked = HashSet<String>()
    private var partOf = HashMap<String, Pair<String, Int>>()   // part key -> (book id, part number)
    private var lastSent = 0L

    fun init(context: Context) {
        ctx = context.applicationContext
        try {
            val f = File(ctx.filesDir, "books.json")
            if (f.exists()) {
                val o = JSONObject(f.readText())
                apply(o.optJSONArray("books") ?: JSONArray())
                val sp = HashMap<String, BookSpot>()
                o.optJSONObject("spots")?.let { s -> s.keys().forEach { k -> s.optJSONArray(k)?.let { sp[k] = BookSpot(it.optInt(0), it.optLong(1), it.optLong(2)) } } }
                spots.value = sp
                o.optJSONArray("pending")?.let { a -> for (i in 0 until a.length()) pending.add(a.optString(i)) }
            }
        } catch (e: Exception) {
            Log.w(TAG, "saved book list unreadable", e)
        }
        updateStatus()
    }

    private fun apply(a: JSONArray) {
        val list = ArrayList<Book>()
        val map = HashMap<String, Pair<String, Int>>()
        for (i in 0 until a.length()) {
            val b = a.optJSONObject(i) ?: continue
            val id = b.optString("id")
            val title = b.optString("title")
            val author = b.optString("author")
            val ps = b.optJSONArray("parts") ?: JSONArray()
            val parts = (0 until ps.length()).mapNotNull { j ->
                ps.optJSONObject(j)?.let { p ->
                    Song(p.optString("k"), author, author, title, p.optString("title").ifBlank { "part ${j + 1}" }, j + 1, 0, "",
                        p.optDouble("ms", 0.0).toLong(), p.optDouble("size", 0.0).toLong(), p.optString("ext"))
                }
            }
            parts.forEachIndexed { j, s -> map[s.key] = id to (j + 1) }
            list.add(Book(id, title, author, b.optString("series"), b.optDouble("seriesIndex", 0.0), parts))
        }
        partOf = map
        books.value = list
        // the parts can be fetched from your computer like songs
        Repo.setExtraSongs(Pods.ownerId(), list.flatMap { it.parts })
    }

    private fun save(raw: JSONArray? = null) {
        val o = JSONObject()
        o.put("books", raw ?: JSONArray().apply {
            books.value.forEach { b ->
                put(JSONObject().put("id", b.id).put("title", b.title).put("author", b.author).put("series", b.series)
                    .put("seriesIndex", b.seriesIndex).put("parts", JSONArray().apply {
                        b.parts.forEach { p -> put(JSONObject().put("k", p.key).put("title", p.title).put("ms", p.ms).put("size", p.size).put("ext", p.ext)) }
                    }))
            }
        })
        o.put("spots", JSONObject().apply { spots.value.forEach { (k, s) -> put(k, JSONArray().put(s.part).put(s.ms).put(s.at)) } })
        o.put("pending", JSONArray(pending.toList()))
        val text = o.toString()
        Thread {
            val tmp = File(ctx.filesDir, "books.json.tmp")
            tmp.writeText(text)
            tmp.renameTo(File(ctx.filesDir, "books.json"))
        }.start()
    }

    // ---------------- your computer ----------------

    private fun ownerOnline(): Boolean = Pods.ownerId().let { it.isNotEmpty() && Repo.online.value && Repo.peers.value[it]?.online == true }

    private fun send(o: JSONObject): Boolean {
        val owner = Pods.ownerId()
        if (owner.isEmpty() || !ownerOnline()) return false
        Repo.sendMessage(o.put("owner", owner), owner)
        return true
    }

    fun peerOnline(id: String) {
        if (id.isNotEmpty() && id == Pods.ownerId()) catchUp()
        updateStatus()
    }

    fun connected() {
        if (ownerOnline()) catchUp()
        updateStatus()
    }

    private fun catchUp() {
        for (id in pending.toList()) sendSpot(id)
        send(JSONObject().put("t", "book-get"))
        // the parts' owner may have changed (picked another computer)
        Repo.setExtraSongs(Pods.ownerId(), books.value.flatMap { it.parts })
    }

    fun updateStatus() {
        val owner = Pods.ownerId()
        status.value = when {
            owner.isEmpty() -> "Pick your computer in settings to see its audiobooks."
            !Repo.online.value -> "Not connected. Saved books play; your place syncs when you're back."
            Repo.peers.value[owner]?.online != true -> "${Repo.nameOf(owner)} is off. Saved books play; your place syncs when it's back."
            else -> "Your place in each book stays in step with ${Repo.nameOf(owner)}."
        }
    }

    fun onMessage(m: JSONObject) {
        if (m.optString("from") != Pods.ownerId()) return
        when (m.optString("t")) {
            "book-list" -> {
                val a = m.optJSONArray("books") ?: JSONArray()
                apply(a)
                m.optJSONObject("positions")?.let { po -> po.keys().forEach { k -> po.optJSONArray(k)?.let { merge(k, it.optInt(0), it.optLong(1), it.optLong(2)) } } }
                save(a)
                updateStatus()
            }
            "book-pos" -> { merge(m.optString("id"), m.optInt("part"), m.optLong("ms"), m.optLong("at")); save() }
            "book-cover" -> {
                val id = m.optString("id")
                try {
                    coverFile(id).writeBytes(Base64.decode(m.optString("img"), Base64.DEFAULT))
                    covers.value = covers.value + 1
                } catch (e: Exception) {
                    Log.w(TAG, "bad cover", e)
                }
            }
        }
    }

    /** A place from the computer: the newer one wins (not while this phone is playing that book). */
    private fun merge(id: String, part: Int, ms: Long, at: Long) {
        if (id.isEmpty() || part < 1 || at <= (spots.value[id]?.at ?: 0)) return
        val playing = Party.player?.let { p -> p.isPlaying && partOf[p.currentMediaItem?.mediaId ?: ""]?.first == id } == true
        if (playing) return
        spots.value = spots.value + (id to BookSpot(part, ms, at))
        pending.remove(id)
    }

    private fun sendSpot(id: String) {
        val s = spots.value[id] ?: return
        if (send(JSONObject().put("t", "book-pos").put("id", id).put("part", s.part).put("ms", s.ms).put("at", s.at))) pending.remove(id)
    }

    // ---------------- playing ----------------

    fun book(id: String): Book? = books.value.firstOrNull { it.id == id }

    /** The book and part number a player item belongs to, if it's a book part. */
    fun partInfo(mediaId: String?): Pair<String, Int>? = mediaId?.let { partOf[it] }

    /** Every few seconds while the player runs (from PlaybackService): keep your place. */
    fun tick(mediaId: String?, positionMs: Long, playing: Boolean) {
        val (id, part) = partInfo(mediaId) ?: return
        val old = spots.value[id]
        if (playing && positionMs > 0 && (old == null || old.part != part || kotlin.math.abs(old.ms - positionMs) > 1500)) {
            spots.value = spots.value + (id to BookSpot(part, positionMs, System.currentTimeMillis()))
            pending.add(id)
        }
        val now = System.currentTimeMillis()
        if (pending.isNotEmpty() && (!playing || now - lastSent > 15_000)) {
            lastSent = now
            for (p in pending.toList()) sendSpot(p)
            save()
        }
    }

    // ---------------- covers ----------------

    fun coverFile(id: String) = File(File(ctx.filesDir, "book-covers").apply { mkdirs() }, sha1Hex(id) + ".jpg")

    fun wantCover(id: String) {
        if (coverFile(id).exists() || !coverAsked.add(id)) return
        if (!send(JSONObject().put("t", "book-cover-get").put("id", id))) coverAsked.remove(id)
    }
}
