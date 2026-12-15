// Botched Sync for Android — podcasts, kept in step with your computer.
//
// The list of shows and episodes comes from Botched Sync on your computer (the one the
// phone was paired with), over the same relay (see app/phonepodcasts.h for the messages).
// Episodes stream from the podcast's own address, or play from a download on the phone.
// Marking an episode played (by finishing it, or by hand) marks it played on the computer
// too, and both delete their downloads of it. Episodes played on the computer or the
// Zune lose their phone download the next time the list comes in.
//
// Podcasting 2.0: chapters, transcripts (JSON, SRT, WebVTT, HTML, text), hosts and
// guests, funding links, season and episode numbers, and value for value: boosts and
// sats streamed for listening, paid by the wallet connected to Botched Sync on the computer.
// License: GPL-3.0-or-later
package app.botchedsync

import android.content.Context
import android.content.SharedPreferences
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.util.Log
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

data class Person(val name: String, val role: String, val img: String, val href: String)
data class Funding(val url: String, val text: String)

data class PodEpisode(
    val feed: String,
    val guid: String,
    val title: String,
    val url: String,
    val date: Long,
    val ms: Long,
    val played: Boolean,
    val image: String,
    val notes: String,
    val chaptersUrl: String,
    val transcriptUrl: String,
    val transcriptType: String,
    val season: Int,
    val number: Int,
    val persons: List<Person>,
    val hasValue: Boolean,
) {
    val mediaId: String get() = "pod:$guid"
}

data class PodShow(
    val feed: String,
    val title: String,
    val author: String,
    val image: String,
    val funding: List<Funding>,
    val episodes: List<PodEpisode>,
) {
    val unplayed: Int get() = episodes.count { !it.played }
    val newest: Long get() = episodes.maxOfOrNull { it.date } ?: 0
}

data class Chapter(val startMs: Long, val title: String, val img: String, val url: String)
data class TranscriptLine(val startMs: Long, val endMs: Long, val text: String, val speaker: String)

object Pods {
    private const val TAG = "BotchedPods"
    private lateinit var ctx: Context
    private lateinit var prefs: SharedPreferences
    private lateinit var dir: File
    private val main = Handler(Looper.getMainLooper())
    private val io = Executors.newSingleThreadExecutor()
    val http: OkHttpClient = OkHttpClient.Builder()
        .connectTimeout(20, TimeUnit.SECONDS)
        .readTimeout(60, TimeUnit.SECONDS)
        .followRedirects(true).followSslRedirects(true)
        .build()

    val shows = MutableStateFlow<List<PodShow>>(emptyList())
    val status = MutableStateFlow("")
    val positions = MutableStateFlow<Map<String, Long>>(emptyMap())     // guid -> ms
    val downloaded = MutableStateFlow<Set<String>>(emptySet())          // guids on the phone
    val progress = MutableStateFlow<Map<String, Float>>(emptyMap())     // guid -> 0..1 while downloading
    val boostResult = MutableStateFlow("")
    val streamSats = MutableStateFlow(true)

    private val raw = LinkedHashMap<String, JSONObject>()   // feed -> pod-show message, as kept on disk
    private var listenedMs = 0L
    private var listenedGuid = ""
    private var lastTick = 0L

    fun init(context: Context) {
        ctx = context.applicationContext
        prefs = ctx.getSharedPreferences("podcasts", Context.MODE_PRIVATE)
        dir = File(ctx.getExternalFilesDir(Environment.DIRECTORY_PODCASTS) ?: File(ctx.filesDir, "podcasts"), "episodes").apply { mkdirs() }
        dir.listFiles()?.filter { it.name.endsWith(".part") }?.forEach { it.delete() }
        streamSats.value = prefs.getBoolean("streamSats", true)
        positions.value = prefs.all.filterKeys { it.startsWith("pos:") }
            .mapNotNull { (k, v) -> (v as? Long)?.let { k.removePrefix("pos:") to it } }.toMap()
        downloaded.value = dir.list()?.map { it.substringBefore('.') }?.toSet() ?: emptySet()
        try {
            val f = File(ctx.filesDir, "podcasts.json")
            if (f.exists()) {
                val a = JSONArray(f.readText())
                for (i in 0 until a.length()) a.optJSONObject(i)?.let { raw[it.optString("feed")] = it }
            }
        } catch (e: Exception) {
            Log.w(TAG, "saved podcast list unreadable", e)
        }
        publish()
        updateStatus()
    }

    // ---------------- your computer ----------------

    /** The computer this phone syncs podcasts with: the one it was paired with. */
    fun ownerId(): String {
        Repo.ownerId().takeIf { it.isNotEmpty() }?.let { return it }
        // paired before pairing codes carried the computer's id: the computer whose name the phone took
        val base = Repo.settings.value.name.removeSuffix("'s phone")
        return Repo.peers.value.values.firstOrNull { !it.phone && it.name == base }?.id ?: ""
    }

    fun ownerName(): String = ownerId().let { id -> if (id.isEmpty()) "" else Repo.nameOf(id) }

    private fun send(o: JSONObject) {
        val owner = ownerId()
        if (owner.isEmpty()) return
        Repo.sendMessage(o.put("owner", owner), owner)
    }

    /** Connected to the relay, or someone came online: ask your computer for the list. */
    fun peerOnline(id: String) {
        if (id.isNotEmpty() && id == ownerId()) {
            send(JSONObject().put("t", "pod-get"))
        }
        updateStatus()
    }

    fun connected() {
        val owner = ownerId()
        if (owner.isNotEmpty() && Repo.peers.value[owner]?.online == true) send(JSONObject().put("t", "pod-get"))
        updateStatus()
    }

    fun updateStatus() {
        val owner = ownerId()
        status.value = when {
            owner.isEmpty() -> "Pick your computer in settings to see its podcasts."
            !Repo.online.value -> "Not connected. Showing what was synced last."
            Repo.peers.value[owner]?.online != true -> "${Repo.nameOf(owner)} is off. Showing what was synced last; downloads still play."
            else -> "In sync with ${Repo.nameOf(owner)}."
        }
    }

    fun onMessage(m: JSONObject) {
        if (m.optString("from") != ownerId()) return
        when (m.optString("t")) {
            "pod-show" -> {
                raw[m.optString("feed")] = m
                save()
                publish()
                dropPlayedDownloads()
            }
            "pod-gone" -> {
                raw.remove(m.optString("feed"))
                save()
                publish()
            }
            "pod-done" -> {
                val keep = m.optJSONArray("feeds") ?: JSONArray()
                val feeds = (0 until keep.length()).map { keep.optString(it) }.toSet()
                raw.keys.retainAll(feeds)
                save()
                publish()
                dropPlayedDownloads()
                updateStatus()
            }
            "pod-boosted" -> boostResult.value =
                if (m.optBoolean("ok")) "Boost sent. ${m.optString("message")}".trim()
                else "The boost didn't go through: ${m.optString("message")}"
        }
    }

    private fun save() {
        val a = JSONArray()
        raw.values.forEach { a.put(it) }
        io.execute {
            val tmp = File(ctx.filesDir, "podcasts.json.tmp")
            tmp.writeText(a.toString())
            tmp.renameTo(File(ctx.filesDir, "podcasts.json"))
        }
    }

    private fun publish() {
        shows.value = raw.values.map { parseShow(it) }.sortedByDescending { it.newest }
    }

    private fun parseShow(o: JSONObject): PodShow {
        val feed = o.optString("feed")
        val eps = o.optJSONArray("episodes") ?: JSONArray()
        val fund = o.optJSONArray("funding") ?: JSONArray()
        return PodShow(
            feed = feed,
            title = o.optString("title").ifBlank { "Podcast" },
            author = o.optString("author"),
            image = o.optString("image"),
            funding = (0 until fund.length()).mapNotNull { i ->
                fund.optJSONObject(i)?.let { Funding(it.optString("url"), it.optString("text").ifBlank { "Support the show" }) }
            }.filter { it.url.startsWith("http") },
            episodes = (0 until eps.length()).mapNotNull { i -> eps.optJSONObject(i)?.let { parseEpisode(feed, it, o.optString("image")) } },
        )
    }

    private fun parseEpisode(feed: String, e: JSONObject, showImage: String): PodEpisode {
        val ps = e.optJSONArray("persons") ?: JSONArray()
        return PodEpisode(
            feed = feed,
            guid = e.optString("guid"),
            title = e.optString("title"),
            url = e.optString("url"),
            date = e.optDouble("date", 0.0).toLong(),
            ms = e.optDouble("ms", 0.0).toLong(),
            played = e.optBoolean("played"),
            image = e.optString("image").ifBlank { showImage },
            notes = e.optString("notes"),
            chaptersUrl = e.optString("chaptersUrl"),
            transcriptUrl = e.optString("transcriptUrl"),
            transcriptType = e.optString("transcriptType"),
            season = e.optInt("season"),
            number = e.optInt("number"),
            persons = (0 until ps.length()).mapNotNull { i ->
                ps.optJSONObject(i)?.let { Person(it.optString("name"), it.optString("role").ifBlank { "host" }, it.optString("img"), it.optString("href")) }
            }.filter { it.name.isNotBlank() },
            hasValue = (e.optJSONArray("value")?.length() ?: 0) > 0,
        )
    }

    fun show(feed: String): PodShow? = shows.value.firstOrNull { it.feed == feed }
    fun episode(guid: String): PodEpisode? = shows.value.firstNotNullOfOrNull { s -> s.episodes.firstOrNull { it.guid == guid } }

    // ---------------- played ----------------

    /** Played here, or by hand: tell the computer (it marks it played and deletes its copy), and delete ours. */
    fun setPlayed(ep: PodEpisode, played: Boolean) {
        send(JSONObject().put("t", "pod-played").put("feed", ep.feed).put("guids", JSONArray().put(ep.guid)).put("played", played))
        raw[ep.feed]?.optJSONArray("episodes")?.let { a ->
            for (i in 0 until a.length()) a.optJSONObject(i)?.let { if (it.optString("guid") == ep.guid) it.put("played", played) }
        }
        save()
        publish()
        if (played) {
            deleteDownload(ep.guid)
            setPosition(ep.guid, 0)
        }
    }

    /** Episodes the computer (or the Zune) says are played don't need their phone download. */
    private fun dropPlayedDownloads() {
        val have = downloaded.value
        for (s in shows.value) for (e in s.episodes)
            if (e.played && e.guid.toKey() in have && Party.player?.currentMediaItem?.mediaId != e.mediaId) deleteDownload(e.guid)
    }

    fun setPosition(guid: String, ms: Long) {
        positions.value = if (ms <= 0) positions.value - guid else positions.value + (guid to ms)
        prefs.edit().apply { if (ms <= 0) remove("pos:$guid") else putLong("pos:$guid", ms) }.apply()
    }

    fun setStreamSats(on: Boolean) {
        streamSats.value = on
        prefs.edit().putBoolean("streamSats", on).apply()
    }

    /**
     * Every few seconds while the player runs (from PlaybackService): keep the spot, mark the
     * episode played near its end, and count listening time for value-for-value streaming.
     */
    fun tick(mediaId: String?, positionMs: Long, durationMs: Long, playing: Boolean) {
        val now = System.currentTimeMillis()
        val dt = if (lastTick == 0L) 0 else (now - lastTick).coerceAtMost(10_000)
        lastTick = now
        if (mediaId == null || !mediaId.startsWith("pod:")) {
            flushStream()
            return
        }
        val guid = mediaId.removePrefix("pod:")
        if (guid != listenedGuid) {
            flushStream()
            listenedGuid = guid
        }
        val ep = episode(guid) ?: return
        if (positionMs > 5_000) setPosition(guid, positionMs)
        if (playing) {
            listenedMs += dt
            if (listenedMs >= 5 * 60_000) flushStream()
        }
        if (!ep.played && durationMs > 60_000 && positionMs >= durationMs - 20_000) setPlayed(ep, true)
    }

    fun ended(mediaId: String?) {
        if (mediaId == null || !mediaId.startsWith("pod:")) return
        episode(mediaId.removePrefix("pod:"))?.let { if (!it.played) setPlayed(it, true) }
        flushStream()
    }

    private fun flushStream() {
        val minutes = (listenedMs / 60_000).toInt()
        val ep = episode(listenedGuid)
        if (minutes > 0 && ep != null && ep.hasValue && streamSats.value)
            send(JSONObject().put("t", "pod-stream").put("feed", ep.feed).put("guid", ep.guid).put("minutes", minutes))
        listenedMs -= minutes * 60_000L
        if (minutes == 0 && ep == null) listenedMs = 0
    }

    // ---------------- subscribing and boosts ----------------

    fun subscribe(feed: String) {
        send(JSONObject().put("t", "pod-subscribe").put("feed", feed))
    }

    fun unsubscribe(feed: String) {
        send(JSONObject().put("t", "pod-unsubscribe").put("feed", feed))
        show(feed)?.episodes?.forEach { deleteDownload(it.guid) }
        raw.remove(feed)
        save()
        publish()
    }

    fun boost(ep: PodEpisode, sats: Int, message: String, positionMs: Long) {
        boostResult.value = "Sending $sats sats through ${ownerName().ifEmpty { "your computer" }}'s wallet..."
        send(JSONObject().put("t", "pod-boost").put("feed", ep.feed).put("guid", ep.guid)
            .put("sats", sats).put("message", message).put("posSec", positionMs / 1000.0))
    }

    // ---------------- downloads ----------------

    private fun String.toKey() = sha1Hex(this).take(24)

    fun localFile(guid: String): File? =
        dir.listFiles { f -> f.name.startsWith(guid.toKey() + ".") && !f.name.endsWith(".part") }?.firstOrNull()

    fun download(ep: PodEpisode) {
        val key = ep.guid.toKey()
        if (key in downloaded.value || progress.value.containsKey(ep.guid) || !ep.url.startsWith("http")) return
        progress.value = progress.value + (ep.guid to 0f)
        io.execute {
            val ext = ep.url.substringBefore('?').substringAfterLast('/').substringAfterLast('.', "mp3")
                .lowercase().filter { it.isLetterOrDigit() }.take(5).ifEmpty { "mp3" }
            val part = File(dir, "$key.$ext.part")
            try {
                http.newCall(Request.Builder().url(ep.url).header("User-Agent", "BotchedSync").build()).execute().use { r ->
                    if (!r.isSuccessful) throw java.io.IOException("the podcast's server said ${r.code}")
                    val body = r.body ?: throw java.io.IOException("empty answer")
                    val total = body.contentLength()
                    var got = 0L
                    var shown = 0L
                    body.byteStream().use { input ->
                        part.outputStream().use { out ->
                            val buf = ByteArray(64 * 1024)
                            while (true) {
                                val n = input.read(buf)
                                if (n < 0) break
                                out.write(buf, 0, n)
                                got += n
                                if (total > 0 && got - shown > 512 * 1024) {
                                    shown = got
                                    progress.value = progress.value + (ep.guid to got.toFloat() / total)
                                }
                                if (!progress.value.containsKey(ep.guid)) throw java.io.IOException("cancelled")
                            }
                        }
                    }
                }
                part.renameTo(File(dir, "$key.$ext"))
                downloaded.value = downloaded.value + key
                Repo.note("podcast downloaded: \"${ep.title}\"")
            } catch (e: Exception) {
                part.delete()
                if (e.message != "cancelled") Repo.note("couldn't download \"${ep.title}\": ${e.message}")
            } finally {
                progress.value = progress.value - ep.guid
            }
        }
    }

    fun isDownloaded(guid: String) = guid.toKey() in downloaded.value

    fun deleteDownload(guid: String) {
        progress.value = progress.value - guid   // stops one that's under way
        val key = guid.toKey()
        dir.listFiles { f -> f.name.startsWith("$key.") }?.forEach { it.delete() }
        downloaded.value = downloaded.value - key
    }

    fun downloadedBytes(): Long = dir.listFiles()?.sumOf { it.length() } ?: 0

    // ---------------- chapters and transcripts ----------------

    private val chapterCache = HashMap<String, List<Chapter>>()
    private val transcriptCache = HashMap<String, List<TranscriptLine>>()

    private fun fetch(url: String): String {
        http.newCall(Request.Builder().url(url).header("User-Agent", "BotchedSync").build()).execute().use { r ->
            if (!r.isSuccessful) throw java.io.IOException("${r.code}")
            return r.body?.string() ?: ""
        }
    }

    suspend fun chapters(ep: PodEpisode): List<Chapter> {
        if (ep.chaptersUrl.isEmpty()) return emptyList()
        chapterCache[ep.chaptersUrl]?.let { return it }
        return withContext(Dispatchers.IO) {
            try {
                val a = JSONObject(fetch(ep.chaptersUrl)).optJSONArray("chapters") ?: JSONArray()
                (0 until a.length()).mapNotNull { i ->
                    a.optJSONObject(i)?.let {
                        Chapter((it.optDouble("startTime", 0.0) * 1000).toLong(), it.optString("title"), it.optString("img"), it.optString("url"))
                    }
                }.sortedBy { it.startMs }
            } catch (e: Exception) {
                Log.w(TAG, "chapters", e)
                emptyList()
            }
        }.also { if (it.isNotEmpty()) chapterCache[ep.chaptersUrl] = it }
    }

    suspend fun transcript(ep: PodEpisode): List<TranscriptLine> {
        if (ep.transcriptUrl.isEmpty()) return emptyList()
        transcriptCache[ep.transcriptUrl]?.let { return it }
        return withContext(Dispatchers.IO) {
            try {
                val text = fetch(ep.transcriptUrl)
                val type = ep.transcriptType.lowercase()
                val url = ep.transcriptUrl.lowercase().substringBefore('?')
                val lines = when {
                    "json" in type || url.endsWith(".json") -> parseJsonTranscript(text)
                    "vtt" in type || url.endsWith(".vtt") || text.startsWith("WEBVTT") -> parseCues(text)
                    "srt" in type || "subrip" in type || url.endsWith(".srt") -> parseCues(text)
                    "html" in type || url.endsWith(".html") -> plainLines(android.text.Html.fromHtml(text, android.text.Html.FROM_HTML_MODE_COMPACT).toString())
                    else -> plainLines(text)
                }
                mergeLines(lines)
            } catch (e: Exception) {
                Log.w(TAG, "transcript", e)
                emptyList()
            }
        }.also { if (it.isNotEmpty()) transcriptCache[ep.transcriptUrl] = it }
    }

    private fun parseJsonTranscript(text: String): List<TranscriptLine> {
        val segs = JSONObject(text).optJSONArray("segments") ?: return emptyList()
        return (0 until segs.length()).mapNotNull { i ->
            segs.optJSONObject(i)?.let {
                 TranscriptLine((it.optDouble("startTime", 0.0) * 1000).toLong(), (it.optDouble("endTime", 0.0) * 1000).toLong(),
                    it.optString("body").trim(), it.optString("speaker"))
            }
        }.filter { it.text.isNotEmpty() }
    }

    private val cueTime = Regex("""(?:(\d+):)?(\d{1,2}):(\d{2})[.,](\d{1,3})""")

    private fun cueMs(s: String): Long {
        val m = cueTime.find(s) ?: return 0
        val (h, mi, se, ms) = m.destructured
        return ((h.ifEmpty { "0" }.toLong() * 60 + mi.toLong()) * 60 + se.toLong()) * 1000 + ms.padEnd(3, '0').toLong()
    }

    /** SRT and WebVTT: cues of "start --> end" and text; VTT's <v Speaker> tags give the speaker. */
    private fun parseCues(text: String): List<TranscriptLine> {
        val out = ArrayList<TranscriptLine>()
        val blocks = text.replace("\r\n", "\n").split(Regex("\n\\s*\n"))
        for (b in blocks) {
            val rows = b.lines().filter { it.isNotBlank() }
            val at = rows.indexOfFirst { "-->" in it }
            if (at < 0) continue
            val (a, z) = rows[at].split("-->").let { it[0] to it.getOrElse(1) { "" } }
            var body = rows.drop(at + 1).joinToString(" ")
            var speaker = ""
            Regex("""<v(?:\.[^ >]*)?\s+([^>]+)>""").find(body)?.let { speaker = it.groupValues[1].trim() }
            body = body.replace(Regex("<[^>]+>"), "").trim()
            if (body.isNotEmpty()) out.add(TranscriptLine(cueMs(a), cueMs(z), body, speaker))
        }
        return out
    }

    private fun plainLines(text: String): List<TranscriptLine> =
        text.lines().map { it.trim() }.filter { it.isNotEmpty() }.map {  TranscriptLine(-1, -1, it, "") }

    /** Word-by-word transcripts become sentences: same speaker, until a full stop or a pause. */
    private fun mergeLines(lines: List<TranscriptLine>): List<TranscriptLine> {
        if (lines.isEmpty() || lines.first().startMs < 0) return lines
        val out = ArrayList<TranscriptLine>()
        var cur: TranscriptLine? = null
        for (l in lines) {
            val c = cur
            cur = if (c != null && c.speaker == l.speaker && l.startMs - c.endMs < 1500 && c.text.length < 220 &&
                !c.text.trimEnd().let { it.endsWith(".") || it.endsWith("?") || it.endsWith("!") }) {
                c.copy(endMs = l.endMs, text = c.text + " " + l.text)
            } else {
                c?.let { out.add(it) }
                l
            }
        }
        cur?.let { out.add(it) }
        return out
    }

    // ---------------- finding new shows ----------------

    data class Found(val title: String, val author: String, val image: String, val feed: String)

    /** Apple's public podcast directory, the same one the computer app searches. */
    suspend fun search(term: String): List<Found> = withContext(Dispatchers.IO) {
        if (term.trim().startsWith("http")) return@withContext listOf(Found(term.trim(), "a feed address", "", term.trim()))
        try {
            val q = java.net.URLEncoder.encode(term.trim(), "UTF-8")
            val a = JSONObject(fetch("https://itunes.apple.com/search?media=podcast&entity=podcast&limit=30&term=$q"))
                .optJSONArray("results") ?: JSONArray()
            (0 until a.length()).mapNotNull { i ->
                a.optJSONObject(i)?.let {
                    Found(it.optString("collectionName"), it.optString("artistName"), it.optString("artworkUrl100"), it.optString("feedUrl"))
                }
            }.filter { it.feed.startsWith("http") }
        } catch (e: Exception) {
            Log.w(TAG, "search", e)
            emptyList()
        }
    }
}
