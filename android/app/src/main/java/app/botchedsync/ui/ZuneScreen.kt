// Botched Sync for Android — the Zune page (testing builds): a Zune plugged into the
// phone's USB port, what's on it, and sending the songs saved on the phone to it.
// License: GPL-3.0-or-later
package app.botchedsync.ui

import android.widget.Toast
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.botchedsync.Repo
import app.botchedsync.ZuneUsb

private fun gb(bytes: Long) = "%.1f GB".format(bytes / 1_000_000_000.0)

@Composable
fun ZuneScreen() {
    val ctx = LocalContext.current
    val z by ZuneUsb.state.collectAsState()
    val saved by Repo.saved.collectAsState()
    var keysRev by remember { mutableIntStateOf(0) }
    LaunchedEffect(Unit) { ZuneUsb.look() }
    val pickKeys = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            val ok = ZuneUsb.importKeys(uri)
            keysRev++
            Toast.makeText(ctx, if (ok) "Zune keys saved on this phone." else "Couldn't read that file.", Toast.LENGTH_SHORT).show()
        }
    }
    val (toSend, cantPlay) = remember(z.songs, saved, z.connected) { if (z.connected) ZuneUsb.toSend() else emptyList<app.botchedsync.Song>() to 0 }
    val hasKeys = remember(keysRev) { ZuneUsb.hasKeys }

    LazyColumn(Modifier.fillMaxSize().padding(horizontal = 20.dp)) {
        item {
            Caption("botched sync · testing", Modifier.padding(top = 14.dp))
            BigTitle(if (z.connected) z.name.ifBlank { "zune" } else "zune", 50.sp)
            Text(z.status, color = Z.dim, fontSize = 14.sp)
            if (z.busy && z.total > 0) {
                Text("${z.done} of ${z.total}", color = Z.orange, fontSize = 13.sp)
                Link("stop") { ZuneUsb.stop() }
            }

            if (z.connected) {
                Caption("on your zune", Modifier.padding(top = 20.dp))
                Text("${z.songs.size} songs · ${gb(z.free)} free of ${gb(z.capacity)}", color = Z.text, fontSize = 16.sp)
                if (z.model.isNotBlank()) Text(z.model, color = Z.dim, fontSize = 13.sp)

                Caption("from this phone", Modifier.padding(top = 20.dp))
                Text(
                    when {
                        saved.isEmpty() -> "No songs saved on the phone yet. Save albums from your friends' music first."
                        toSend.isEmpty() -> "Every saved song is on the Zune."
                        else -> "${toSend.size} saved songs aren't on the Zune yet."
                    },
                    color = Z.text, fontSize = 16.sp)
                if (cantPlay > 0)
                    Text("$cantPlay more are in a format the Zune can't play (like FLAC); converting them isn't in this test version yet.",
                        color = Z.dim, fontSize = 13.sp)
                if (toSend.isNotEmpty() && !z.busy)
                    Link("send ${toSend.size} songs to the zune", accent = true) { ZuneUsb.send(toSend) }
            } else if (!z.busy) {
                Link("look for the zune again") { ZuneUsb.look() }
            }

            Caption("zune keys", Modifier.padding(top = 20.dp))
            Text(
                if (hasKeys) "Your Zune keys file is on this phone."
                else "The Zune only talks to programs that prove who they are with a keys file (.mtpz-data, in your " +
                    "home folder on the computer). Copy it to the phone, then pick it here. It stays on this phone.",
                color = Z.dim, fontSize = 13.sp)
            Link(if (hasKeys) "replace the keys file" else "pick the keys file") { pickKeys.launch(arrayOf("*/*")) }

            Caption("how to connect", Modifier.padding(top = 20.dp))
            Text("Plug the Zune into the phone with a USB-C OTG adapter and your Zune cable (or a USB-C to Zune cable). " +
                "Android asks whether Botched Sync may use it: allow it. The Zune charges from the phone while it's connected.",
                color = Z.dim, fontSize = 13.sp)

            if (z.connected && z.songs.isNotEmpty()) Caption("songs on it", Modifier.padding(top = 20.dp))
        }
        if (z.connected)
            items(z.songs.sortedWith(compareBy({ it.artist.lowercase() }, { it.album.lowercase() }, { it.title.lowercase() }))) { s ->
                Column(Modifier.padding(bottom = 6.dp)) {
                    Text(s.title, color = Z.text, fontSize = 15.sp)
                    Text(listOf(s.artist, s.album).filter { it.isNotBlank() }.joinToString(" · "), color = Z.dim, fontSize = 12.sp)
                }
            }
        item { Spacer(Modifier.height(40.dp)) }
    }
}
