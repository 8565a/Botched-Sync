// Botched Sync for Android — plays in the background, with the usual media
// notification, lock screen and headphone controls.
// License: GPL-3.0-or-later
package app.botchedsync

import android.app.PendingIntent
import android.content.Intent
import android.os.Handler
import android.os.Looper
import androidx.annotation.OptIn
import androidx.media3.common.AudioAttributes
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.PlaybackException
import androidx.media3.common.Player
import androidx.media3.common.util.UnstableApi
import androidx.media3.exoplayer.ExoPlayer
import androidx.media3.exoplayer.source.ProgressiveMediaSource
import androidx.media3.session.MediaSession
import androidx.media3.session.MediaSessionService
import com.google.common.util.concurrent.Futures
import com.google.common.util.concurrent.ListenableFuture

@OptIn(UnstableApi::class)
class PlaybackService : MediaSessionService() {

    private var session: MediaSession? = null
    private lateinit var player: ExoPlayer
    private val handler = Handler(Looper.getMainLooper())
    private var skips = 0

    override fun onCreate() {
        super.onCreate()
        player = ExoPlayer.Builder(this)
            .setMediaSourceFactory(ProgressiveMediaSource.Factory(RelayDataSource.Factory()))
            .setAudioAttributes(
                AudioAttributes.Builder().setUsage(C.USAGE_MEDIA).setContentType(C.AUDIO_CONTENT_TYPE_MUSIC).build(),
                true,
            )
            .setHandleAudioBecomingNoisy(true)
            .setWakeMode(C.WAKE_MODE_NETWORK)
            .build()
        player.addListener(object : Player.Listener {
            override fun onMediaItemTransition(mediaItem: MediaItem?, reason: Int) {
                mediaItem?.mediaId?.let { Repo.focus(it) }
                Party.hostChanged()
            }

            override fun onPositionDiscontinuity(oldPosition: Player.PositionInfo, newPosition: Player.PositionInfo, reason: Int) {
                if (reason == Player.DISCONTINUITY_REASON_SEEK) Party.hostChanged()   // the host moved the slider
            }

            override fun onPlayerError(error: PlaybackException) {
                // Say why, and move on only when nobody online has the song, at most a few times in a row:
                // skipping on every error made one problem start a download of every song.
                val why = generateSequence<Throwable>(error) { it.cause }.mapNotNull { it.message }.lastOrNull()
                    ?: error.errorCodeName
                Repo.note("couldn't play \"${player.currentMediaItem?.mediaMetadata?.title ?: "?"}\": $why")
                if (why.contains("nobody who has this song is online") && skips < 3 && player.hasNextMediaItem()) {
                    skips++
                    player.seekToNextMediaItem()
                    player.prepare()
                    player.play()
                }
            }

            override fun onIsPlayingChanged(isPlaying: Boolean) {
                if (isPlaying) skips = 0
                Party.hostChanged()
            }
        })
        val open = PendingIntent.getActivity(
            this, 0, Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )
        session = MediaSession.Builder(this, player)
            .setSessionActivity(open)
            .setCallback(object : MediaSession.Callback {
                override fun onAddMediaItems(
                    mediaSession: MediaSession,
                    controller: MediaSession.ControllerInfo,
                    mediaItems: MutableList<MediaItem>,
                ): ListenableFuture<MutableList<MediaItem>> =
                    // the song's address travels in requestMetadata (the controller strips the uri)
                    Futures.immediateFuture(mediaItems.map { item ->
                        item.buildUpon().setUri(item.requestMetadata.mediaUri ?: songUri(item.mediaId)).build()
                    }.toMutableList())
            })
            .build()
        handler.post(prefetch)
        Party.player = player
    }

    /** While the current song is on the phone, get the next one ready too. */
    private val prefetch = object : Runnable {
        override fun run() {
            try {
                val cur = player.currentMediaItem?.mediaId
                val nextIndex = player.nextMediaItemIndex
                if (cur != null && Repo.isLocal(cur) && nextIndex != C.INDEX_UNSET) {
                    val next = player.getMediaItemAt(nextIndex).mediaId
                    if (!Repo.isLocal(next)) Repo.request(next, PREFETCH)
                }
            } catch (_: Exception) {
            }
            handler.postDelayed(this, 3000)
        }
    }

    override fun onGetSession(controllerInfo: MediaSession.ControllerInfo): MediaSession? = session

    override fun onTaskRemoved(rootIntent: Intent?) {
        val p = session?.player
        if (p == null || !p.playWhenReady || p.mediaItemCount == 0) stopSelf()
    }

    override fun onDestroy() {
        handler.removeCallbacks(prefetch)
        if (Party.player === player) Party.player = null
        session?.run {
            player.release()
            release()
        }
        session = null
        super.onDestroy()
    }
}
