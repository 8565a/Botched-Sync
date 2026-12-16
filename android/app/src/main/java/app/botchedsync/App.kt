// Botched Sync for Android
// License: GPL-3.0-or-later
package app.botchedsync

import android.app.Application
import android.net.Uri

class App : Application() {
    override fun onCreate() {
        super.onCreate()
        Repo.init(this)
        ZuneUsb.init(this)   // testing builds only: a Zune on the USB port
        Pods.init(this)
        Books.init(this)
        Updater.init(this)
    }
}

fun songUri(key: String): Uri = Uri.parse("botched://song/$key")
