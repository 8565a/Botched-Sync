// Botched Sync for Android — lets the player read a song while it's still arriving.
// Songs are addressed as botched://song/<key>. If the song is on the phone (saved or
// in the stream cache) it's read from there; otherwise it's asked for and read from
// the growing file, waiting for each part as it comes in.
// License: GPL-3.0-or-later
package app.botchedsync

import android.net.Uri
import androidx.annotation.OptIn
import androidx.media3.common.C
import androidx.media3.common.PlaybackException
import androidx.media3.common.util.UnstableApi
import androidx.media3.datasource.BaseDataSource
import androidx.media3.datasource.DataSource
import androidx.media3.datasource.DataSourceException
import androidx.media3.datasource.DataSpec
import java.io.IOException
import java.io.InterruptedIOException
import java.io.RandomAccessFile

@OptIn(UnstableApi::class)
class RelayDataSource : BaseDataSource(true) {

    class Factory : DataSource.Factory {
        override fun createDataSource(): DataSource = RelayDataSource()
    }

    private var uri: Uri? = null
    private var file: RandomAccessFile? = null
    private var transfer: Transfer? = null
    private var size = 0L
    private var pos = 0L
    private var remaining = 0L
    private var opened = false

    override fun open(dataSpec: DataSpec): Long {
        uri = dataSpec.uri
        val key = dataSpec.uri.lastPathSegment ?: throw IOException("no song")
        transferInitializing(dataSpec)
        val local = Repo.localFile(key)
        if (local != null) {
            local.setLastModified(System.currentTimeMillis())
            file = RandomAccessFile(local, "r")
            size = local.length()
        } else {
            Repo.request(key, PLAY)
            val t = try {
                Repo.awaitTransfer(key, 90_000)
            } catch (e: InterruptedException) {
                throw InterruptedIOException()
            }
            if (t == null) {
                val f = Repo.localFile(key) ?: throw IOException("the song isn't here")
                file = RandomAccessFile(f, "r")
                size = f.length()
            } else {
                t.failed?.let { throw IOException(it) }
                transfer = t
                file = RandomAccessFile(if (t.done) t.dest else t.part, "r")
                size = t.size
            }
        }
        pos = dataSpec.position
        if (pos > size) throw DataSourceException(PlaybackException.ERROR_CODE_IO_READ_POSITION_OUT_OF_RANGE)
        remaining = if (dataSpec.length != C.LENGTH_UNSET.toLong()) minOf(dataSpec.length, size - pos) else size - pos
        opened = true
        transferStarted(dataSpec)
        return remaining
    }

    override fun read(buffer: ByteArray, offset: Int, length: Int): Int {
        if (length == 0) return 0
        if (remaining <= 0) return C.RESULT_END_OF_INPUT
        val f = file ?: throw IOException("not open")
        val t = transfer
        var avail = size - pos
        if (t != null && !t.done) {
            synchronized(Repo.lock) {
                while (t.got <= pos && !t.done && t.failed == null) {
                    try {
                        Repo.lock.wait(500)
                    } catch (e: InterruptedException) {
                        throw InterruptedIOException()
                    }
                }
            }
            t.failed?.let { throw IOException(it) }
            if (!t.done) avail = t.got - pos
        }
        val n = minOf(length.toLong(), remaining, avail).toInt()
        if (n <= 0) return C.RESULT_END_OF_INPUT
        f.seek(pos)
        val r = f.read(buffer, offset, n)
        if (r < 0) return C.RESULT_END_OF_INPUT
        pos += r
        remaining -= r
        bytesTransferred(r)
        return r
    }

    override fun getUri(): Uri? = uri

    override fun close() {
        uri = null
        transfer = null
        try {
            file?.close()
        } finally {
            file = null
            if (opened) {
                opened = false
                transferEnded()
            }
        }
    }
}
