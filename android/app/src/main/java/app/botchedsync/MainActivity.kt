// Botched Sync for Android — the app window, and the link to the player in the background.
// License: GPL-3.0-or-later
package app.botchedsync

import android.content.ComponentName
import android.net.Uri
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.core.content.ContextCompat
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.common.Player
import androidx.media3.session.MediaController
import androidx.media3.session.SessionToken
import com.google.common.util.concurrent.ListenableFuture
import app.botchedsync.ui.BotchedApp

/** What the screens need from the player: what's on, and buttons. */
class PlayerConn {
    var controller: MediaController? = null
    var currentKey by mutableStateOf<String?>(null)
    var title by mutableStateOf("")
    var artist by mutableStateOf("")
    var album by mutableStateOf("")
    var albumId by mutableStateOf<String?>(null)
    var playing by mutableStateOf(false)
    var buffering by mutableStateOf(false)
    var position by mutableLongStateOf(0L)
    var duration by mutableLongStateOf(0L)
    var queue by mutableStateOf<List<Song>>(emptyList())
    var shuffle by mutableStateOf(false)
    private val songsById = HashMap<String, Song>()

    fun attach(c: MediaController) {
        controller = c
        c.addListener(object : Player.Listener {
            override fun onEvents(player: Player, events: Player.Events) = refresh()
        })
        refresh()
    }

    fun refresh() {
        val c = controller ?: return
        val item = c.currentMediaItem
        currentKey = item?.mediaId
        title = item?.mediaMetadata?.title?.toString() ?: ""
        artist = item?.mediaMetadata?.artist?.toString() ?: ""
        album = item?.mediaMetadata?.albumTitle?.toString() ?: ""
        albumId = item?.mediaId?.let { songsById[it]?.albumId }
        playing = c.isPlaying
        buffering = c.playbackState == Player.STATE_BUFFERING
        position = c.currentPosition
        duration = c.duration.coerceAtLeast(0)
        shuffle = c.shuffleModeEnabled
    }

    fun play(songs: List<Song>, start: Int = 0, shuffled: Boolean = false) {
        val c = controller ?: return
        if (speed != 1f) setPlaybackSpeed(1f)   // music plays at normal speed
        if (songs.isEmpty()) return
        songs.forEach { songsById[it.key] = it }
        // Shuffle here rather than with the player's shuffle mode: a mixed-up list played in order.
        // It starts on a song that's already on the phone when there is one, so music starts at once.
        val list = if (shuffled) {
            val first = songs.filter { Repo.isLocal(it.key) }.randomOrNull() ?: songs.random()
            listOf(first) + songs.filter { it.key != first.key }.shuffled()
        } else songs
        queue = list
        c.shuffleModeEnabled = false
        c.setMediaItems(list.map { item(it) }, if (shuffled) 0 else start, 0L)
        c.prepare()
        c.play()
    }

    fun toggle() {
        val c = controller ?: return
        if (c.isPlaying) c.pause() else {
            if (c.playbackState == Player.STATE_IDLE) c.prepare()
            c.play()
        }
    }

    var speed by mutableStateOf(1f)

    /** A podcast episode: streams from its address, or plays the phone's download; starts where you left off. */
    fun playPodcast(ep: PodEpisode, show: PodShow?) {
        val c = controller ?: return
        val local = Pods.localFile(ep.guid)
        val uri = local?.let { Uri.fromFile(it) } ?: Uri.parse(ep.url)
        val meta = MediaMetadata.Builder()
            .setTitle(ep.title)
            .setArtist(show?.title ?: "")
            .setAlbumTitle(show?.title ?: "")
            .setIsPlayable(true)
            .setIsBrowsable(false)
        if (ep.image.startsWith("http")) meta.setArtworkUri(Uri.parse(ep.image))
        val item = MediaItem.Builder()
            .setMediaId(ep.mediaId)
            .setUri(uri)
            .setRequestMetadata(MediaItem.RequestMetadata.Builder().setMediaUri(uri).build())
            .setMediaMetadata(meta.build())
            .build()
        queue = emptyList()
        c.shuffleModeEnabled = false
        val start = Pods.positions.value[ep.guid] ?: 0L
        c.setMediaItems(listOf(item), 0, if (ep.ms > 0 && start > ep.ms - 30_000) 0L else start)
        c.setPlaybackSpeed(speed)
        c.prepare()
        c.play()
    }

    /** An audiobook: its parts in order, from where you are in it (here or on your computer). */
    fun playBook(book: Book, fromPart: Int = 0, fromMs: Long = -1) {
        val c = controller ?: return
        if (book.parts.isEmpty()) return
        val spot = Books.spots.value[book.id]
        val part = (if (fromPart > 0) fromPart else spot?.part ?: 1).coerceIn(1, book.parts.size)
        val ms = if (fromMs >= 0) fromMs else if (spot != null && spot.part == part) spot.ms else 0L
        book.parts.forEach { songsById[it.key] = it }
        queue = book.parts
        c.shuffleModeEnabled = false
        val cover = Books.coverFile(book.id)
        c.setMediaItems(book.parts.map { s ->
            val meta = MediaMetadata.Builder().setTitle(s.title).setArtist(book.author).setAlbumTitle(book.title)
                .setTrackNumber(s.track).setIsPlayable(true).setIsBrowsable(false)
            if (cover.exists()) meta.setArtworkUri(Uri.fromFile(cover))
            MediaItem.Builder().setMediaId(s.key).setUri(songUri(s.key))
                .setRequestMetadata(MediaItem.RequestMetadata.Builder().setMediaUri(songUri(s.key)).build())
                .setMediaMetadata(meta.build()).build()
        }, part - 1, ms)
        c.setPlaybackSpeed(speed)
        c.prepare()
        c.play()
    }

    fun setPlaybackSpeed(s: Float) {
        speed = s
        controller?.setPlaybackSpeed(s)
    }

    fun seekBy(ms: Long) {
        val c = controller ?: return
        c.seekTo((c.currentPosition + ms).coerceIn(0, if (c.duration > 0) c.duration else Long.MAX_VALUE))
    }

    fun next() = controller?.seekToNextMediaItem()
    fun prev() = controller?.seekToPrevious()
    fun seek(ms: Long) = controller?.seekTo(ms)

    private fun item(s: Song): MediaItem {
        val cover = Repo.coverFile(s.albumId)
        val meta = MediaMetadata.Builder()
            .setTitle(s.title)
            .setArtist(s.artist.ifBlank { s.shownArtist })
            .setAlbumTitle(s.shownAlbum)
            .setAlbumArtist(s.shownArtist)
            .setTrackNumber(s.track.takeIf { it > 0 })
            .setIsPlayable(true)
            .setIsBrowsable(false)
        if (cover.exists()) meta.setArtworkUri(Uri.fromFile(cover))
        return MediaItem.Builder()
            .setMediaId(s.key)
            .setUri(songUri(s.key))
            .setRequestMetadata(MediaItem.RequestMetadata.Builder().setMediaUri(songUri(s.key)).build())
            .setMediaMetadata(meta.build())
            .build()
    }
}

class MainActivity : ComponentActivity() {
    private val player = PlayerConn()
    private var future: ListenableFuture<MediaController>? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent { BotchedApp(player) }
    }

    override fun onStart() {
        super.onStart()
        ZuneUsb.look()   // testing builds: a Zune plugged in while away
        Repo.reconnectIfNeeded()
        val token = SessionToken(this, ComponentName(this, PlaybackService::class.java))
        val f = MediaController.Builder(this, token).buildAsync()
        future = f
        f.addListener({
            try {
                player.attach(f.get())
            } catch (_: Exception) {
            }
        }, ContextCompat.getMainExecutor(this))
    }

    override fun onStop() {
        future?.let { MediaController.releaseFuture(it) }
        future = null
        player.controller = null
        super.onStop()
    }
}
