// Botched Sync for Android — updates itself from the GitHub release it was built for,
// like the computer app does: android-latest for the regular app, android-testing for
// the testing build. Each APK is named BotchedSync-<build>.apk (or BotchedSync-testing-<build>.apk),
// and the build number is the app's versionCode, so a bigger number is newer.
//
// It downloads the APK and hands it to Android's installer (you confirm once; Android
// asks the first time whether Botched Sync may install apps). Android only installs an
// update signed with the same key as the app you have, so the builds must be signed with
// the repo's fixed key (the ANDROID_KEYSTORE_B64 / ANDROID_KEYSTORE_PASSWORD secrets).
// A build signed with another key is caught before installing, with what to do about it.
// License: GPL-3.0-or-later
package app.botchedsync

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageInfo
import android.content.pm.PackageInstaller
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.provider.Settings
import kotlinx.coroutines.flow.MutableStateFlow
import okhttp3.OkHttpClient
import okhttp3.Request
import org.json.JSONObject
import java.io.File
import java.security.MessageDigest
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

data class UpdateState(
    val status: String = "",
    val available: Int = 0,          // build number that's out, if newer than this one
    val url: String = "",
    val size: Long = 0,
    val progress: Float = -1f,       // 0..1 while downloading
    val notes: String = "",
)

object Updater {
    private const val ACTION = "botched.UPDATE_INSTALLED"
    private lateinit var ctx: Context
    private val io = Executors.newSingleThreadExecutor()
    private val http = OkHttpClient.Builder().connectTimeout(20, TimeUnit.SECONDS).readTimeout(60, TimeUnit.SECONDS).build()
    val state = MutableStateFlow(UpdateState())

    val build: Int get() = BuildConfig.VERSION_CODE
    val repo: String get() = BuildConfig.UPDATE_REPO
    val release: String get() = BuildConfig.UPDATE_TAG
    val enabled: Boolean get() = repo.isNotEmpty() && release.isNotEmpty()

    fun init(context: Context) {
        ctx = context.applicationContext
        val filter = IntentFilter(ACTION)
        if (Build.VERSION.SDK_INT >= 33) ctx.registerReceiver(installResult, filter, Context.RECEIVER_NOT_EXPORTED)
        else ctx.registerReceiver(installResult, filter)
        // check once at start, at most every few hours
        val prefs = ctx.getSharedPreferences("updates", Context.MODE_PRIVATE)
        if (enabled && System.currentTimeMillis() - prefs.getLong("checked", 0) > 4 * 3600_000L) {
            prefs.edit().putLong("checked", System.currentTimeMillis()).apply()
            check(quiet = true)
        }
    }

    /** Ask GitHub what's on the release. */
    fun check(quiet: Boolean = false) {
        if (!enabled) {
            state.value = UpdateState(status = "This copy wasn't built on GitHub, so it can't update itself.")
            return
        }
        if (!quiet) state.value = state.value.copy(status = "checking...")
        io.execute {
            try {
                val req = Request.Builder().url("https://api.github.com/repos/$repo/releases/tags/$release")
                    .header("Accept", "application/vnd.github+json").header("User-Agent", "BotchedSync").build()
                http.newCall(req).execute().use { r ->
                    if (r.code == 404) throw java.io.IOException("can't see the $release release (a private repo needs a sign-in, so updates only come from a public one)")
                    if (!r.isSuccessful) throw java.io.IOException("GitHub said ${r.code}")
                    val o = JSONObject(r.body?.string() ?: "{}")
                    val assets = o.optJSONArray("assets")
                    var best = 0
                    var url = ""
                    var size = 0L
                    for (i in 0 until (assets?.length() ?: 0)) {
                        val a = assets!!.getJSONObject(i)
                        val n = Regex("""(\d+)\.apk$""").find(a.optString("name"))?.groupValues?.get(1)?.toIntOrNull() ?: continue
                        if (n > best) {
                            best = n; url = a.optString("browser_download_url"); size = a.optLong("size")
                        }
                    }
                    state.value = if (best > build) UpdateState("build $best is out (you have $build)", best, url, size, notes = o.optString("body"))
                    else UpdateState("up to date (build $build)")
                }
            } catch (e: Exception) {
                state.value = UpdateState(if (quiet) "" else "couldn't check: ${e.message}")
            }
        }
    }

    /** Download the new build and install it. */
    fun update(activity: Context) {
        val s = state.value
        if (s.available <= build || s.url.isEmpty() || s.progress >= 0) return
        if (Build.VERSION.SDK_INT >= 26 && !ctx.packageManager.canRequestPackageInstalls()) {
            state.value = s.copy(status = "Allow Botched Sync to install apps, then tap update again.")
            activity.startActivity(Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:${ctx.packageName}"))
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
            return
        }
        state.value = s.copy(status = "downloading build ${s.available}...", progress = 0f)
        io.execute {
            val dir = File(ctx.cacheDir, "update").apply { mkdirs(); listFiles()?.forEach { it.delete() } }
            val apk = File(dir, "BotchedSync-${s.available}.apk")
            try {
                http.newCall(Request.Builder().url(s.url).header("User-Agent", "BotchedSync").build()).execute().use { r ->
                    if (!r.isSuccessful) throw java.io.IOException("GitHub said ${r.code}")
                    val body = r.body ?: throw java.io.IOException("empty download")
                    val total = body.contentLength().takeIf { it > 0 } ?: s.size
                    var got = 0L
                    body.byteStream().use { input ->
                        apk.outputStream().use { out ->
                            val buf = ByteArray(64 * 1024)
                            while (true) {
                                val n = input.read(buf)
                                if (n < 0) break
                                out.write(buf, 0, n)
                                got += n
                                if (total > 0) state.value = state.value.copy(progress = got.toFloat() / total)
                            }
                        }
                    }
                }
                // Android won't install a build signed with another key over this one: say so plainly.
                if (!sameSigner(apk)) {
                    state.value = state.value.copy(progress = -1f, status =
                        "Build ${s.available} is signed with a different key than this copy, so Android won't install it over this one. " +
                        "Uninstall Botched Sync and install build ${s.available} from the ${release} release once. " +
                        "Updates install in place after that, as long as the builds keep using the repo's signing key.")
                    return@execute
                }
                install(apk)
            } catch (e: Exception) {
                state.value = state.value.copy(progress = -1f, status = "the update didn't download: ${e.message}")
            }
        }
    }

    private fun signers(info: PackageInfo?): Set<String> {
        if (info == null) return emptySet()
        val sigs = if (Build.VERSION.SDK_INT >= 28) info.signingInfo?.apkContentsSigners else info.signatures
        return sigs?.map { sig -> MessageDigest.getInstance("SHA-256").digest(sig.toByteArray()).joinToString("") { "%02x".format(it) } }?.toSet()
            ?: emptySet()
    }

    private fun sameSigner(apk: File): Boolean {
        val flags = if (Build.VERSION.SDK_INT >= 28) PackageManager.GET_SIGNING_CERTIFICATES else PackageManager.GET_SIGNATURES
        val pm = ctx.packageManager
        val mine = signers(pm.getPackageInfo(ctx.packageName, flags))
        val theirs = signers(pm.getPackageArchiveInfo(apk.path, flags))
        return mine.isNotEmpty() && mine == theirs
    }

    private fun install(apk: File) {
        state.value = state.value.copy(progress = -1f, status = "installing build ${state.value.available}...")
        val installer = ctx.packageManager.packageInstaller
        val params = PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL)
        params.setAppPackageName(ctx.packageName)
        val id = installer.createSession(params)
        installer.openSession(id).use { session ->
            session.openWrite("botched-sync.apk", 0, apk.length()).use { out ->
                apk.inputStream().use { it.copyTo(out) }
                session.fsync(out)
            }
            val pi = PendingIntent.getBroadcast(ctx, id, Intent(ACTION).setPackage(ctx.packageName),
                PendingIntent.FLAG_UPDATE_CURRENT or (if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0))
            session.commit(pi.intentSender)
        }
    }

    private val installResult = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            when (val st = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)) {
                PackageInstaller.STATUS_PENDING_USER_ACTION -> {
                    // Android's "update this app?" screen
                    @Suppress("DEPRECATION")
                    val confirm = intent.getParcelableExtra<Intent>(Intent.EXTRA_INTENT)
                    confirm?.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)?.let { context.startActivity(it) }
                }
                PackageInstaller.STATUS_SUCCESS -> state.value = UpdateState("updated")
                else -> {
                    val msg = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE) ?: "status $st"
                    state.value = state.value.copy(progress = -1f, status =
                        if (st == PackageInstaller.STATUS_FAILURE_CONFLICT || st == PackageInstaller.STATUS_FAILURE_INCOMPATIBLE)
                            "Android wouldn't install it over this copy ($msg). Uninstall Botched Sync and install the new build once."
                        else if (st == PackageInstaller.STATUS_FAILURE_ABORTED) "update cancelled"
                        else "the update didn't install: $msg")
                }
            }
        }
    }
}
