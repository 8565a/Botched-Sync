// Botched Sync for Android — listen party: everyone hears what the host plays, at the same time.
//
// Same messages as the computer app (app/listenparty.h), so phones and computers share parties:
//   party-open {name, title, artist} host -> everyone, every 20 s · party-close
//   party-join / party-leave guest -> host · party-members {host, names}
//   party-state {host, seq, key, title, artist, album, durMs, posMs, playing}, every 4 s and on any change
//   party-want {k} -> party-file {k, size, ext, img?}, party-chunk {k, d}, party-end {k, sha256} | party-nope {k}
// A guest plays the song from the phone if it's there, streams it from whoever has it if it can,
// and otherwise asks the host to send it. Everything here runs on the main thread, except the
// host's uploads, which have a thread of their own.
// License: GPL-3.0-or-later
package app.botchedsync

import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Base64
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.common.Player
import kotlinx.coroutines.flow.MutableStateFlow
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.security.MessageDigest
import java.util.concurrent.LinkedBlockingQueue
import kotlin.math.abs

data class OpenParty(val id: String, val name: String, val title: String, val artist: String, val seen: Long)

data class PartyUi(
    val hosting: Boolean = false,
    val hostId: String = "",
    val hostName: String = "",
    val members: List<String> = emptyList(),
    val status: String = "",
    val open: List<OpenParty> = emptyList(),
) {
    val active: Boolean get() = hosting || hostId.isNotEmpty()
}

object Party {
    private const val CHUNK = 96 * 1024
    private const val DRIFT_MS = 2000L
    private val main = Handler(Looper.getMainLooper())

    val ui = MutableStateFlow(PartyUi())

    /** The background player, set by PlaybackService while it runs. */
    var player: Player? = null
        set(value) {
            field = value
            if (value != null && ui.value.hostId.isNotEmpty()) applyState()
        }

    private val open = HashMap<String, OpenParty>()

    // hosting
    private val members = java.util.concurrent.ConcurrentHashMap<String, String>()   // id -> name (read by the uploader too)
    private var seq = 0

    // joined
    private var state = JSONObject()
    private var stateAt = 0L
    private var playingKey = ""
    private var wantKey = ""
    private var dl: FileOutputStream? = null
    private var dlPart: File? = null
    private var dlFinal: File? = null
    private var dlSize = 0L
    private var dlGot = 0L
    private var dlImg = ""
    private var dlHash = MessageDigest.getInstance("SHA-256")
    private var lastHeard = 0L
    private var wantFrom = ""                       // who we asked for the song
    private val tried = HashSet<String>()
    private var askedAt = 0L

    private fun title(): String = state.optString("title").ifBlank { "this song" }

    private fun update(f: (PartyUi) -> PartyUi) {
        ui.value = f(ui.value)
    }

    private fun status(s: String) = update { it.copy(status = s) }

    private fun send(o: JSONObject, to: String) = Repo.sendMessage(o, to)

    private val tick = object : Runnable {
        override fun run() {
            val u = ui.value
            if (u.hosting) {
                if (members.isNotEmpty()) sendState("*")
                if ((SystemClock.elapsedRealtime() / 4000) % 5 == 0L) sendOpen()
            } else if (u.hostId.isNotEmpty()) {
                if (SystemClock.elapsedRealtime() - lastHeard > 25_000) {
                    status("lost ${u.hostName}'s listen party (nothing heard for a while)")
                    update { it.copy(hostId = "", members = emptyList()) }
                } else {
                    if (wantKey.isNotEmpty() && askedAt > 0 && SystemClock.elapsedRealtime() - askedAt > 15_000) {
                        askedAt = 0
                        finishSong(false, "no answer")
                    }
                    applyState()
                }
            }
            // forget parties not announced for a minute
            val now = System.currentTimeMillis()
            if (open.values.any { now - it.seen > 60_000 }) {
                open.values.removeAll { now - it.seen > 60_000 }
                update { it.copy(open = open.values.toList()) }
            }
            main.postDelayed(this, 4000)
        }
    }

    init {
        main.postDelayed(tick, 4000)
    }

    // ---------------- hosting ----------------

    fun start() {
        if (ui.value.active || !Repo.online.value) return
        members.clear()
        seq = 0
        update { it.copy(hosting = true, members = listOf(Repo.settings.value.name)) }
        status("hosting a listen party. Friends can join from their friends tab.")
        sendOpen()
        sendState("*")
    }

    /** The host's player changed: new song, play/pause, or a jump. */
    fun hostChanged() {
        if (!ui.value.hosting) return
        sendState("*")
        sendOpen()
    }

    /** What the host is playing: key, title, artist, album. Never blank while a song is on. */
    private fun nowPlaying(): List<String> {
        val item = player?.currentMediaItem ?: return listOf("", "", "", "")
        if (item.mediaId.startsWith("pod:") || item.mediaId.startsWith("bk")) return listOf("", "", "", "")   // podcasts and books aren't shared in a party
        val key = item.mediaId   // every MediaItem's id is the song key (artist + album + title)
        val m = item.mediaMetadata
        val s = Repo.songFor(key)
        val title = m.title?.toString()?.ifBlank { null } ?: s?.title ?: ""
        val artist = m.artist?.toString()?.ifBlank { null } ?: s?.artist?.ifBlank { null } ?: s?.shownArtist ?: ""
        val album = m.albumTitle?.toString()?.ifBlank { null } ?: s?.album ?: ""
        return listOf(if (title.isEmpty()) "" else key, title, artist, album)
    }

    private var lastSentKey = ""

    private fun sendOpen() {
        if (!ui.value.hosting) return
        val (_, title, artist) = nowPlaying()
        send(JSONObject().put("t", "party-open").put("name", Repo.settings.value.name)
            .put("title", title).put("artist", artist), "*")
    }

    private fun sendState(to: String) {
        if (!ui.value.hosting) return
        val p = player
        val (key, title, artist, album) = nowPlaying()
        if (key != lastSentKey) {
            lastSentKey = key
            Repo.note("listen party: sent \"$title\" (${if (key.isEmpty()) "nothing playing" else "playing"})")
        }
        send(JSONObject().put("t", "party-state").put("host", Repo.myId).put("seq", ++seq)
            .put("key", key)
            .put("title", title)
            .put("artist", artist)
            .put("album", album)
            .put("durMs", (p?.duration ?: 0L).coerceAtLeast(0))
            .put("posMs", p?.currentPosition ?: 0L)
            .put("playing", p?.isPlaying == true), to)
    }

    private fun sendMembers() {
        val names = listOf(Repo.settings.value.name) + members.values
        update { it.copy(members = names) }
        send(JSONObject().put("t", "party-members").put("host", Repo.myId).put("names", JSONArray(names)), "*")
        status(if (members.isEmpty()) "hosting a listen party. Friends can join from their friends tab."
               else "hosting a listen party with ${members.values.joinToString(", ")}")
    }

    // songs for guests who don't have them: one at a time, on a thread of its own
    private val uploads = LinkedBlockingQueue<Pair<String, String>>()
    private val uploader = Thread {
        while (true) {
            val (peer, key) = uploads.take()
            try {
                upload(peer, key)
            } catch (e: Exception) {
                Repo.note("listen party: couldn't send a song (${e.message})")
            }
        }
    }.apply { isDaemon = true; name = "party-upload" }

    private fun upload(peer: String, key: String) {
        val f = Repo.localFile(key)
        if (f == null || f.length() > 300L * 1024 * 1024) {
            send(JSONObject().put("t", "party-nope").put("k", key), peer)
            return
        }
        val o = JSONObject().put("t", "party-file").put("k", key).put("size", f.length().toDouble()).put("ext", f.extension.lowercase())
        Repo.songFor(key)?.let { s ->
            val c = Repo.coverFile(s.albumId)
            if (c.exists() && c.length() < 400 * 1024) o.put("img", Base64.encodeToString(c.readBytes(), Base64.NO_WRAP))
        }
        send(o, peer)
        val hash = MessageDigest.getInstance("SHA-256")
        val buf = ByteArray(CHUNK)
        f.inputStream().use { input ->
            while (true) {
                val n = input.read(buf)
                if (n <= 0) break
                if (!members.containsKey(peer) || !ui.value.hosting) return   // they left
                while (Repo.sendBacklog() > 1_000_000) Thread.sleep(20)
                hash.update(buf, 0, n)
                send(JSONObject().put("t", "party-chunk").put("k", key)
                    .put("d", Base64.encodeToString(buf, 0, n, Base64.NO_WRAP)), peer)
            }
        }
        send(JSONObject().put("t", "party-end").put("k", key)
            .put("sha256", hash.digest().joinToString("") { "%02x".format(it) }), peer)
    }

    // ---------------- joining ----------------

    fun join(hostId: String) {
        if (ui.value.hosting || hostId.isEmpty()) return
        if (ui.value.hostId.isNotEmpty()) leave()
        val name = open[hostId]?.name ?: Repo.nameOf(hostId)
        state = JSONObject()
        playingKey = ""
        wantKey = ""
        lastHeard = SystemClock.elapsedRealtime()
        update { it.copy(hostId = hostId, hostName = name, members = emptyList()) }
        send(JSONObject().put("t", "party-join"), hostId)
        status("joining $name's listen party...")
    }

    /** Guests leave; the host ends it. */
    fun leave() {
        val u = ui.value
        if (u.hosting) {
            send(JSONObject().put("t", "party-close"), "*")
            members.clear()
            uploads.clear()
            update { it.copy(hosting = false, members = emptyList()) }
            status("you ended the listen party")
            return
        }
        if (u.hostId.isEmpty()) return
        send(JSONObject().put("t", "party-leave"), u.hostId)
        dropDownload()
        update { it.copy(hostId = "", members = emptyList()) }
        status("you left ${u.hostName}'s listen party")
    }

    private fun expected(): Long {
        var pos = state.optLong("posMs")
        if (state.optBoolean("playing")) pos += SystemClock.elapsedRealtime() - stateAt + 100
        return pos
    }

    private fun applyState() {
        val p = player ?: return
        val u = ui.value
        val key = state.optString("key")
        if (state.length() == 0) return
        if (key.isEmpty()) {
            p.pause()
            status(if (state.optBoolean("playing"))
                "${u.hostName}'s music isn't coming through. Their Botched Sync needs the latest update."
            else "in ${u.hostName}'s listen party: nothing playing yet")
            return
        }
        if (p.currentMediaItem?.mediaId != key || playingKey != key) {
            if (!Repo.isLocal(key) && !Repo.canStream(key)) {
                if (wantKey != key) askForSong()
                return
            }
            playingKey = key
            p.setMediaItem(itemFor(key), expected())
            p.prepare()
            p.playWhenReady = state.optBoolean("playing")
            status("listening with " + (u.members.ifEmpty { listOf(u.hostName) }).joinToString(", "))
            return
        }
        val playing = state.optBoolean("playing")
        if (p.playWhenReady != playing) p.playWhenReady = playing
        if (p.playbackState == Player.STATE_READY && abs(p.currentPosition - expected()) > DRIFT_MS) p.seekTo(expected())
    }

    private fun itemFor(key: String): MediaItem {
        val s = Repo.songFor(key)
        val meta = MediaMetadata.Builder()
            .setTitle(s?.title ?: state.optString("title"))
            .setArtist(s?.artist?.ifBlank { null } ?: state.optString("artist"))
            .setAlbumTitle(s?.shownAlbum ?: state.optString("album"))
            .setIsPlayable(true)
            .setIsBrowsable(false)
        s?.let { Repo.coverFile(it.albumId) }?.takeIf { it.exists() }?.let { meta.setArtworkUri(Uri.fromFile(it)) }
        return MediaItem.Builder().setMediaId(key).setUri(songUri(key)).setMediaMetadata(meta.build()).build()
    }

    private fun askForSong() {
        wantKey = state.optString("key")
        tried.clear()
        dropDownload()
        player?.pause()   // don't keep playing the last song over the new one
        Repo.note("listen party: ${ui.value.hostName} is playing \"${title()}\", which isn't on the phone or in anyone's shared music; asking them for it")
        askFrom(ui.value.hostId)
    }

    private fun askFrom(id: String) {
        wantFrom = id
        askedAt = SystemClock.elapsedRealtime()
        send(JSONObject().put("t", "party-want").put("k", wantKey), id)
        status("getting \"${title()}\" from ${if (id == ui.value.hostId) ui.value.hostName else Repo.nameOf(id)}...")
    }

    /** The host couldn't send it: anyone else online whose library has it (computers help with songs they have). */
    private fun askNext(): Boolean {
        tried.add(wantFrom)
        val next = Repo.holdersOf(wantKey).firstOrNull { it !in tried } ?: return false
        askFrom(next)
        return true
    }

    private fun dropDownload() {
        try { dl?.close() } catch (_: Exception) {}
        dl = null
        dlPart?.delete()
        dlPart = null
    }

    private fun finishSong(ok: Boolean, why: String = "") {
        try { dl?.close() } catch (_: Exception) {}
        dl = null
        val part = dlPart
        val final = dlFinal
        dlPart = null
        if (ok && part != null && final != null && part.renameTo(final)) {
            Repo.markCached(wantKey)
            Repo.note("listen party: got \"${title()}\"")
            wantKey = ""
            applyState()   // play it, at where the host is now
        } else {
            part?.delete()
            val who = if (wantFrom == ui.value.hostId) ui.value.hostName else Repo.nameOf(wantFrom)
            Repo.note("listen party: couldn't get \"${title()}\" from $who: $why")
            if (askNext()) return
            status("couldn't get \"${title()}\" ($why), and nobody else online has it; waiting for the next song")
            // wantKey stays, so this song isn't asked for again in a loop
        }
    }

    // ---------------- messages ----------------

    fun onMessage(m: JSONObject) {
        val t = m.optString("t")
        val from = m.optString("from")
        if (from.isEmpty() || from == Repo.myId) return
        val u = ui.value
        when {
            t == "party-open" -> {
                open[from] = OpenParty(from, m.optString("name"), m.optString("title"), m.optString("artist"), System.currentTimeMillis())
                update { it.copy(open = open.values.toList()) }
            }
            t == "party-close" -> {
                open.remove(from)
                update { it.copy(open = open.values.toList()) }
                if (from == u.hostId) {
                    dropDownload()
                    update { it.copy(hostId = "", members = emptyList()) }
                    status("${u.hostName} ended the listen party")
                }
            }
            t == "party-join" && u.hosting -> {
                members[from] = Repo.nameOf(from)
                sendMembers()
                sendState(from)
            }
            t == "party-leave" && u.hosting -> peerLeft(from)
            t == "party-members" && from == u.hostId -> {
                val a = m.optJSONArray("names") ?: JSONArray()
                update { it.copy(members = (0 until a.length()).map { i -> a.optString(i) }) }
            }
            t == "party-state" && from == u.hostId -> {
                if (m.optInt("seq") < state.optInt("seq") && m.optString("key") == state.optString("key")) return
                if (m.optString("key") != state.optString("key") || state.length() == 0) {
                    Repo.note(if (m.optString("key").isEmpty())
                        "listen party: ${u.hostName} isn't playing a song" + (if (m.optBoolean("playing")) " (but music is on: their Botched Sync needs updating)" else "")
                    else "listen party: host is on \"${m.optString("title")}\" by ${m.optString("artist")}")
                }
                state = m
                stateAt = SystemClock.elapsedRealtime()
                lastHeard = stateAt
                applyState()
            }
            t == "party-want" && u.hosting && members.containsKey(from) -> {
                if (uploads.none { it.first == from && it.second == m.optString("k") }) {
                    if (!uploader.isAlive) uploader.start()
                    uploads.put(from to m.optString("k"))
                }
            }
            from == wantFrom && wantKey.isNotEmpty() && m.optString("k") == wantKey -> {
                if (from == u.hostId) lastHeard = SystemClock.elapsedRealtime()
                askedAt = SystemClock.elapsedRealtime()
                when (t) {
                    "party-file" -> {
                        dlSize = m.optDouble("size", 0.0).toLong()
                        dlGot = 0
                        dlImg = m.optString("img")
                        dlHash = MessageDigest.getInstance("SHA-256")
                        val final = Repo.partyFile(wantKey, m.optString("ext"))
                        dlFinal = final
                        dlPart = File(final.path + ".part").also { dl = FileOutputStream(it) }
                    }
                    "party-chunk" -> {
                        val out = dl ?: return
                        val data = Base64.decode(m.optString("d"), Base64.DEFAULT)
                        out.write(data)
                        dlHash.update(data)
                        dlGot += data.size
                        if (dlGot > dlSize) finishSong(false, "more arrived than was sent")
                    }
                    "party-end" -> if (dl != null) {
                        val hex = dlHash.digest().joinToString("") { "%02x".format(it) }
                        finishSong(dlGot == dlSize && hex == m.optString("sha256"),
                            if (dlGot != dlSize) "only part of it arrived" else "it arrived damaged")
                    }
                    "party-nope" -> finishSong(false, "they don't have the file for it")
                }
            }
        }
    }

    fun peerLeft(id: String) {
        val u = ui.value
        if (open.remove(id) != null) update { it.copy(open = open.values.toList()) }
        if (u.hosting && members.remove(id) != null) sendMembers()
        if (id == u.hostId) {
            dropDownload()
            update { it.copy(hostId = "", members = emptyList()) }
            status("${u.hostName} went offline, so the listen party ended")
        }
    }

    fun connectionLost() {
        if (!ui.value.active && open.isEmpty()) return
        dropDownload()
        members.clear()
        open.clear()
        ui.value = PartyUi(status = if (ui.value.active) "the listen party ended: lost the connection to the server" else "")
    }
}
