// Botched Sync for Android — songs come through the relay (botched://song/<key>);
// podcasts come from the internet or a download (https://, file://).
// License: GPL-3.0-or-later
package app.botchedsync

import android.content.Context
import android.net.Uri
import androidx.annotation.OptIn
import androidx.media3.common.util.UnstableApi
import androidx.media3.datasource.DataSource
import androidx.media3.datasource.DataSpec
import androidx.media3.datasource.DefaultDataSource
import androidx.media3.datasource.DefaultHttpDataSource
import androidx.media3.datasource.TransferListener

@OptIn(UnstableApi::class)
class RoutingDataSource(context: Context) : DataSource {

    class Factory(private val context: Context) : DataSource.Factory {
        override fun createDataSource(): DataSource = RoutingDataSource(context)
    }

    private val relay = RelayDataSource()
    private val other: DataSource = DefaultDataSource.Factory(
        context,
        DefaultHttpDataSource.Factory()
            .setUserAgent("BotchedSync")
            .setAllowCrossProtocolRedirects(true)   // podcast hosts bounce http <-> https through trackers
            .setConnectTimeoutMs(20_000)
            .setReadTimeoutMs(30_000),
    ).createDataSource()
    private var current: DataSource? = null

    override fun addTransferListener(transferListener: TransferListener) {
        relay.addTransferListener(transferListener)
        other.addTransferListener(transferListener)
    }

    override fun open(dataSpec: DataSpec): Long {
        val src = if (dataSpec.uri.scheme == "botched") relay else other
        current = src
        return src.open(dataSpec)
    }

    override fun read(buffer: ByteArray, offset: Int, length: Int): Int =
        current?.read(buffer, offset, length) ?: throw java.io.IOException("not open")

    override fun getUri(): Uri? = current?.uri

    override fun getResponseHeaders(): Map<String, List<String>> = current?.responseHeaders ?: emptyMap()

    override fun close() {
        try {
            current?.close()
        } finally {
            current = null
        }
    }
}
