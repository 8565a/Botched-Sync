// Botched Sync for Android — the screens.
// License: GPL-3.0-or-later
package app.botchedsync.ui

import app.botchedsync.BuildConfig
import app.botchedsync.ZuneUsb

import android.widget.Toast
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.google.mlkit.vision.barcode.common.Barcode
import com.google.mlkit.vision.codescanner.GmsBarcodeScannerOptions
import com.google.mlkit.vision.codescanner.GmsBarcodeScanning
import app.botchedsync.Album
import app.botchedsync.MusicLibrary
import app.botchedsync.Party
import app.botchedsync.Books
import app.botchedsync.Pods
import app.botchedsync.Peer
import app.botchedsync.PlayerConn
import app.botchedsync.Repo
import app.botchedsync.Song
import app.botchedsync.Updater
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

sealed class Screen {
    data class AlbumPage(val album: Album) : Screen()
    data class ArtistPage(val name: String, val albums: List<Album>) : Screen()
    data class PersonPage(val id: String) : Screen()
    data object NowPlaying : Screen()
    data object Settings : Screen()
    data object Zune : Screen()
    data class PodShowPage(val feed: String) : Screen()
    data class PodEpisodePage(val guid: String) : Screen()
    data object PodSearch : Screen()
    data class BookPage(val id: String) : Screen()
    data class BookSeriesPage(val series: String) : Screen()
}

/** Whether a song can be played right now, and how it's doing. */
class Avail(
    private val lib: MusicLibrary,
    private val peers: Map<String, Peer>,
    val saved: Map<String, Song>,
    private val cached: Set<String>,
    val progress: Map<String, Float>,
    val waiting: Set<String>,
) {
    fun local(s: Song) = saved.containsKey(s.key) || s.key in cached
    fun playable(s: Song) = local(s) || lib.sources[s.key]?.any { peers[it]?.online == true } == true
}

@Composable
fun avail(lib: MusicLibrary): Avail {
    val peers by Repo.peers.collectAsState()
    val saved by Repo.saved.collectAsState()
    val cached by Repo.cached.collectAsState()
    val progress by Repo.progress.collectAsState()
    val waiting by Repo.waiting.collectAsState()
    return Avail(lib, peers, saved, cached, progress, waiting)
}

@Composable
fun BotchedApp(player: PlayerConn) {
    val settings by Repo.settings.collectAsState()
    val stack = remember { mutableStateListOf<Screen>() }
    LaunchedEffect(Unit) {
        while (true) {
            player.refresh()
            delay(500)
        }
    }
    Box(Modifier.fillMaxSize().background(Z.bg)) {
        if (!settings.ready) {
            SetupScreen(onDone = {})
            return@Box
        }
        BackHandler(enabled = stack.isNotEmpty()) { stack.removeAt(stack.lastIndex) }
        Column(Modifier.fillMaxSize().statusBarsPadding().navigationBarsPadding()) {
            Box(Modifier.weight(1f)) {
                val open: (Screen) -> Unit = { stack.add(it) }
                when (val s = stack.lastOrNull()) {
                    null -> Home(player, open)
                    is Screen.AlbumPage -> AlbumScreen(s.album, player, open)
                    is Screen.ArtistPage -> ArtistScreen(s.name, s.albums, open)
                    is Screen.PersonPage -> PersonScreen(s.id, open)
                    Screen.NowPlaying ->
                        if (player.currentKey?.startsWith("pod:") == true) PodNowPlaying(player, open)
                        else if (Books.partInfo(player.currentKey) != null) BookNowPlaying(player, open)
                        else NowPlayingScreen(player)
                    Screen.Settings -> SettingsScreen()
                    Screen.Zune -> ZuneScreen()
                    is Screen.PodShowPage -> PodShowScreen(s.feed, open) { if (stack.isNotEmpty()) stack.removeAt(stack.lastIndex) }
                    is Screen.PodEpisodePage -> PodEpisodeScreen(s.guid, player, open)
                    Screen.PodSearch -> PodSearchScreen(open)
                    is Screen.BookPage -> BookScreen(s.id, player)
                    is Screen.BookSeriesPage -> BookSeriesScreen(s.series, open)
                }
            }
            if (player.currentKey != null && stack.lastOrNull() != Screen.NowPlaying)
                MiniPlayer(player) { stack.add(Screen.NowPlaying) }
        }
    }
}

// ---- pieces ----

@Composable
fun Caption(text: String, modifier: Modifier = Modifier) =
    Text(text.uppercase(), modifier, color = Z.dim, fontSize = 11.sp, letterSpacing = 1.4.sp, fontWeight = FontWeight.SemiBold)

@Composable
fun BigTitle(text: String, size: TextUnit = 46.sp, color: Color = Z.text, modifier: Modifier = Modifier) =
    Text(text.lowercase(), modifier, color = color, fontSize = size, fontWeight = FontWeight.Light, maxLines = 1,
        softWrap = false, overflow = TextOverflow.Clip, letterSpacing = (-1).sp)

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun Line(title: String, sub: String? = null, dim: Boolean = false, onLong: (() -> Unit)? = null, trailing: @Composable () -> Unit = {}, onClick: () -> Unit) {
    Row(
        Modifier.fillMaxWidth().combinedClickable(onClick = onClick, onLongClick = onLong).padding(horizontal = 20.dp, vertical = 9.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f)) {
            Text(title.lowercase(), color = if (dim) Z.faint else Z.text, fontSize = 22.sp, fontWeight = FontWeight.Light,
                maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (!sub.isNullOrEmpty())
                Text(sub, color = if (dim) Z.faint else Z.dim, fontSize = 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        trailing()
    }
}

@Composable
fun Link(text: String, accent: Boolean = false, onClick: () -> Unit) {
    Text(text.lowercase(), Modifier.clickable(onClick = onClick).padding(vertical = 8.dp),
        color = if (accent) Z.pink else Z.text, fontSize = 18.sp, fontWeight = FontWeight.Normal)
}

@Composable
fun SongState(s: Song, a: Avail) {
    val p = a.progress[s.key]
    when {
        a.saved.containsKey(s.key) -> GlyphIcon(Glyph.Saved, Modifier.size(20.dp), Z.dim)
        p != null -> Text("${(p * 100).toInt()}%", color = Z.pink, fontSize = 13.sp)
        s.key in a.waiting -> Text("waiting", color = Z.dim, fontSize = 12.sp)
    }
}

fun mmss(ms: Long): String {
    val s = (ms / 1000).coerceAtLeast(0)
    return if (s >= 3600) "%d:%02d:%02d".format(s / 3600, s / 60 % 60, s % 60) else "%d:%02d".format(s / 60, s % 60)
}

// ---- home: the pivot ----

@Composable
fun Home(player: PlayerConn, open: (Screen) -> Unit) {
    val lib by Repo.library.collectAsState()
    val status by Repo.status.collectAsState()
    val online by Repo.online.collectAsState()
    val pages = listOf("music", "podcasts", "books", "people", "saved")
    val pager = rememberPagerState { pages.size }
    val scope = rememberCoroutineScope()
    Column(Modifier.fillMaxSize()) {
        Row(Modifier.fillMaxWidth().padding(start = 20.dp, end = 12.dp, top = 12.dp), verticalAlignment = Alignment.CenterVertically) {
            Caption("botched sync", Modifier.weight(1f))
            if (BuildConfig.ZUNE_USB) {
                val zune by ZuneUsb.state.collectAsState()
                Text("zune", Modifier.clickable { open(Screen.Zune) }.padding(8.dp),
                    color = if (zune.connected) Z.orange else Z.dim, fontSize = 13.sp)
            }
            Text("settings", Modifier.clickable { open(Screen.Settings) }.padding(8.dp), color = Z.dim, fontSize = 13.sp)
        }
        Row(Modifier.padding(start = 20.dp), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(7.dp).clip(CircleShape).background(if (online) Z.orange else Z.faint))
            Spacer(Modifier.width(6.dp))
            Text(status, color = Z.dim, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        val update by Updater.state.collectAsState()
        if (update.available > Updater.build)
            Text("build ${update.available} is out · tap to update", Modifier.clickable { open(Screen.Settings) }
                .padding(start = 20.dp, top = 2.dp), color = Z.pink, fontSize = 12.sp)
        Row(Modifier.horizontalScroll(rememberScrollState()).padding(start = 16.dp, top = 4.dp)) {
            pages.forEachIndexed { i, name ->
                BigTitle(name, 50.sp, if (pager.currentPage == i) Z.text else Z.faint,
                    Modifier.clickable { scope.launch { pager.animateScrollToPage(i) } }.padding(end = 22.dp))
            }
        }
        HorizontalPager(pager, Modifier.weight(1f)) { page ->
            when (page) {
                0 -> MusicPivot(lib, player, open)
                1 -> PodcastsPivot(open)
                2 -> BooksPivot(open)
                3 -> PeoplePivot(open)
                else -> SavedPivot(lib, open)
            }
        }
    }
}

@Composable
fun SubTabs(tabs: List<String>, current: String, onPick: (String) -> Unit) {
    Row(Modifier.padding(start = 20.dp, bottom = 6.dp)) {
        tabs.forEach {
            Text(it, Modifier.clickable { onPick(it) }.padding(end = 20.dp, top = 4.dp, bottom = 4.dp),
                color = if (it == current) Z.text else Z.dim, fontSize = 17.sp)
        }
    }
}

@Composable
fun MusicPivot(lib: MusicLibrary, player: PlayerConn, open: (Screen) -> Unit) {
    var tab by remember { mutableStateOf("albums") }
    val a = avail(lib)
    Column(Modifier.fillMaxSize()) {
        SubTabs(listOf("albums", "artists", "songs"), tab) { tab = it }
        if (lib.songs.isEmpty()) {
            Empty("No music yet. Once a computer running Botched Sync is on, its music shows up here.")
            return@Column
        }
        when (tab) {
            "albums" -> AlbumGrid(lib.albums, a, open)
            "artists" -> LazyColumn(Modifier.fillMaxSize()) {
                items(lib.artists) { ar ->
                    Line(ar.name, "${ar.albums.size} albums, ${ar.songCount} songs") { open(Screen.ArtistPage(ar.name, ar.albums)) }
                }
            }
            else -> LazyColumn(Modifier.fillMaxSize()) {
                itemsIndexed(lib.songs, key = { _, s -> s.key }) { i, s ->
                    Line(s.title, "${s.shownArtist} · ${s.shownAlbum}", dim = !a.playable(s), trailing = { SongState(s, a) }) {
                        val list = lib.songs.filter { a.playable(it) }
                        player.play(list, list.indexOf(s).coerceAtLeast(0))
                    }
                }
            }
        }
    }
}

@Composable
fun Empty(text: String) {
    Text(text, Modifier.padding(20.dp), color = Z.dim, fontSize = 15.sp)
}

@Composable
fun AlbumGrid(albums: List<Album>, a: Avail, open: (Screen) -> Unit) {
    LazyVerticalGrid(
        GridCells.Adaptive(150.dp),
        Modifier.fillMaxSize(),
        contentPadding = PaddingValues(start = 16.dp, end = 16.dp, bottom = 16.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        verticalArrangement = Arrangement.spacedBy(14.dp),
    ) {
        items(albums, key = { it.id }) { al ->
            val any = al.songs.any { a.playable(it) }
            Column(Modifier.clickable { open(Screen.AlbumPage(al)) }) {
                Cover(al, Modifier.fillMaxWidth().aspectRatio(1f))
                Text(al.title.lowercase(), color = if (any) Z.text else Z.faint, fontSize = 15.sp, maxLines = 1,
                    overflow = TextOverflow.Ellipsis, modifier = Modifier.padding(top = 4.dp))
                Text(al.artist.lowercase(), color = Z.dim, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
        }
    }
}

@Composable
fun PartyBox() {
    val party by Party.ui.collectAsState()
    val online by Repo.online.collectAsState()
    Column(Modifier.fillMaxWidth().padding(horizontal = 20.dp, vertical = 4.dp)) {
        Caption("listen party")
        when {
            party.active -> {
                Text(
                    if (party.hosting) "You're the host: whatever you play, everyone in the party hears."
                    else "In ${party.hostName}'s party. ${party.hostName} picks the music.",
                    color = Z.text, fontSize = 15.sp,
                )
                if (party.members.isNotEmpty())
                    Text("listening: " + party.members.joinToString(", "), color = Z.dim, fontSize = 13.sp)
                Link(if (party.hosting) "end the party" else "leave", accent = true) { Party.leave() }
            }
            !online -> Text("Not connected, so no parties right now.", color = Z.dim, fontSize = 13.sp)
            else -> {
                party.open.forEach { p ->
                    Link("join ${p.name}'s party", accent = true) { Party.join(p.id) }
                    if (p.title.isNotBlank())
                        Text("now: ${p.title}" + (if (p.artist.isNotBlank()) " · ${p.artist}" else ""), color = Z.dim, fontSize = 13.sp)
                }
                Link("start a listen party") { Party.start() }
            }
        }
        if (party.status.isNotEmpty()) Text(party.status, color = Z.dim, fontSize = 12.sp, modifier = Modifier.padding(top = 2.dp))
        Spacer(Modifier.height(10.dp))
    }
}

@Composable
fun PeoplePivot(open: (Screen) -> Unit) {
    val peers by Repo.peers.collectAsState()
    val people = peers.values.filter { !it.phone }.sortedWith(compareByDescending<Peer> { it.online }.thenBy { it.name.lowercase() })
    LazyColumn(Modifier.fillMaxSize()) {
        item { PartyBox() }
        if (people.isEmpty()) item { Empty("Nobody yet. Computers in your group show up here once they've been online.") }
        items(people, key = { it.id }) { p ->
            Line(p.name.ifBlank { "someone" }, (if (p.online) "online" else "offline") + " · ${p.songs.size} songs") {
                open(Screen.PersonPage(p.id))
            }
        }
    }
}

@Composable
fun SavedPivot(lib: MusicLibrary, open: (Screen) -> Unit) {
    val saved by Repo.saved.collectAsState()
    val a = avail(lib)
    val albums = remember(saved) { MusicLibrary.build(saved.values.filter { !it.key.startsWith("bk") }, emptyMap()).albums }
    if (albums.isEmpty()) {
        Empty("Nothing saved yet. Open an album and tap save to keep it on your phone for when there's no signal.")
        return
    }
    AlbumGrid(albums, a, open)
}

// ---- album, artist, person ----

@Composable
fun BackRow(caption: String, onBack: (() -> Unit)? = null) {
    Row(Modifier.fillMaxWidth().padding(start = 20.dp, top = 14.dp), verticalAlignment = Alignment.CenterVertically) {
        Caption(caption)
    }
}

@Composable
fun AlbumScreen(album: Album, player: PlayerConn, open: (Screen) -> Unit) {
    val lib by Repo.library.collectAsState()
    val a = avail(lib)
    val ctx = LocalContext.current
    val songs = album.songs
    val playable = songs.filter { a.playable(it) }
    val allSaved = songs.all { a.saved.containsKey(it.key) }
    LazyColumn(Modifier.fillMaxSize()) {
        item {
            BackRow(album.artist)
            BigTitle(album.title, 40.sp, modifier = Modifier.padding(start = 18.dp))
            Row(Modifier.padding(horizontal = 20.dp, vertical = 8.dp), verticalAlignment = Alignment.Bottom) {
                Cover(album, Modifier.size(150.dp), px = 450)
                Column(Modifier.padding(start = 16.dp)) {
                    if (album.year > 0) Text("${album.year}", color = Z.dim, fontSize = 14.sp)
                    Text("${songs.size} songs", color = Z.dim, fontSize = 14.sp)
                    Spacer(Modifier.height(8.dp))
                    Link("play", accent = true) { player.play(playable) }
                    Link("shuffle") { player.play(playable, shuffled = true) }
                    Link(if (allSaved) "remove from phone" else "save to phone") {
                        if (allSaved) Repo.unsave(songs) else {
                            Repo.save(songs)
                            if (playable.size < songs.size)
                                Toast.makeText(ctx, "Some songs will save when their owner's computer is on.", Toast.LENGTH_SHORT).show()
                        }
                    }
                }
            }
        }
        items(songs, key = { it.key }) { s ->
            val on = player.currentKey == s.key
            Line(
                (if (s.track > 0) "${s.track}  " else "") + s.title,
                listOfNotNull(mmss(s.ms), s.artist.takeIf { it.isNotBlank() && it != album.artist }).joinToString(" · "),
                dim = !a.playable(s),
                onLong = { if (a.saved.containsKey(s.key)) Repo.unsave(listOf(s)) else Repo.save(listOf(s)) },
                trailing = {
                    if (on) GlyphIcon(Glyph.Play, Modifier.size(18.dp), Z.pink)
                    SongState(s, a)
                },
            ) {
                if (a.playable(s)) player.play(playable, playable.indexOf(s).coerceAtLeast(0))
                else Toast.makeText(ctx, "Whoever has this song is offline.", Toast.LENGTH_SHORT).show()
            }
        }
        item { Spacer(Modifier.height(24.dp)) }
    }
}

@Composable
fun ArtistScreen(name: String, albums: List<Album>, open: (Screen) -> Unit) {
    val lib by Repo.library.collectAsState()
    val a = avail(lib)
    Column(Modifier.fillMaxSize()) {
        BackRow("artist")
        BigTitle(name, 44.sp, modifier = Modifier.padding(start = 18.dp, bottom = 8.dp))
        AlbumGrid(albums, a, open)
    }
}

@Composable
fun PersonScreen(id: String, open: (Screen) -> Unit) {
    val peers by Repo.peers.collectAsState()
    val lib by Repo.library.collectAsState()
    val a = avail(lib)
    val p = peers[id] ?: return
    val albums = remember(p.songs) { MusicLibrary.build(p.songs, emptyMap()).albums }
    Column(Modifier.fillMaxSize()) {
        BackRow(if (p.online) "online" else "offline · only saved songs play")
        BigTitle(p.name.ifBlank { "someone" }, 44.sp, modifier = Modifier.padding(start = 18.dp, bottom = 8.dp))
        AlbumGrid(albums, a, open)
    }
}

// ---- playing ----

@Composable
fun MiniPlayer(player: PlayerConn, onOpen: () -> Unit) {
    val lib by Repo.library.collectAsState()
    val album = remember(player.currentKey, lib) { lib.albums.firstOrNull { al -> al.songs.any { it.key == player.currentKey } } }
    Box(Modifier.fillMaxWidth().height(2.dp).background(Z.faint)) {
        val f = if (player.duration > 0) player.position.toFloat() / player.duration else 0f
        Box(Modifier.fillMaxWidth(f.coerceIn(0f, 1f)).height(2.dp).background(Z.accentH))
    }
    Row(
        Modifier.fillMaxWidth().clickable(onClick = onOpen).padding(horizontal = 12.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        val bookPart = Books.partInfo(player.currentKey)
        if (bookPart != null) {
            BookCover(bookPart.first, Modifier.size(44.dp), px = 132)
        } else if (player.currentKey?.startsWith("pod:") == true) {
            val shows by Pods.shows.collectAsState()
            val img = shows.firstNotNullOfOrNull { s -> s.episodes.firstOrNull { it.mediaId == player.currentKey } }?.image ?: ""
            NetImage(img, Modifier.size(44.dp), px = 132, fallback = player.title)
        } else Cover(album, Modifier.size(44.dp), px = 132)
        Column(Modifier.weight(1f).padding(horizontal = 12.dp)) {
            Text(player.title.lowercase(), color = Z.text, fontSize = 16.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(if (player.buffering) "getting it..." else player.artist.lowercase(), color = Z.dim, fontSize = 12.sp,
                maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        RoundButton(if (player.playing) Glyph.Pause else Glyph.Play, 40.dp) { player.toggle() }
    }
}

@Composable
fun NowPlayingScreen(player: PlayerConn) {
    val lib by Repo.library.collectAsState()
    val a = avail(lib)
    val song = remember(player.currentKey, lib) { lib.songs.firstOrNull { it.key == player.currentKey } }
    val album = remember(player.currentKey, lib) { lib.albums.firstOrNull { al -> al.songs.any { it.key == player.currentKey } } }
    var dragging by remember { mutableStateOf<Float?>(null) }
    Column(Modifier.fillMaxSize().padding(horizontal = 20.dp)) {
        val party by Party.ui.collectAsState()
        Caption(
            when {
                party.hosting -> "listen party: " + party.members.joinToString(", ")
                party.active -> "listening with " + party.members.ifEmpty { listOf(party.hostName) }.joinToString(", ")
                else -> "now playing"
            },
            Modifier.padding(top = 14.dp),
        )
        BigTitle(player.artist.ifBlank { " " }, 40.sp, Z.text, Modifier.padding(top = 2.dp))
        Spacer(Modifier.height(10.dp))
        Cover(album, Modifier.fillMaxWidth().aspectRatio(1f).widthIn(max = 420.dp), px = 900)
        Spacer(Modifier.height(14.dp))
        Text(player.title.lowercase(), color = Z.text, fontSize = 26.sp, fontWeight = FontWeight.Light, maxLines = 2,
            overflow = TextOverflow.Ellipsis)
        Text(player.album.lowercase(), color = Z.dim, fontSize = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        val dur = player.duration.coerceAtLeast(1)
        Slider(
            value = dragging ?: (player.position.toFloat() / dur).coerceIn(0f, 1f),
            onValueChange = { dragging = it },
            onValueChangeFinished = { dragging?.let { player.seek((it * dur).toLong()) }; dragging = null },
            colors = SliderDefaults.colors(thumbColor = Z.text, activeTrackColor = Z.pink, inactiveTrackColor = Z.faint),
        )
        Row(Modifier.fillMaxWidth()) {
            Text(mmss(player.position), color = Z.dim, fontSize = 12.sp, modifier = Modifier.weight(1f))
            val p = song?.let { a.progress[it.key] }
            if (p != null) Text("getting it ${(p * 100).toInt()}%", color = Z.pink, fontSize = 12.sp)
            else if (player.buffering) Text("getting it...", color = Z.pink, fontSize = 12.sp)
            Text(mmss(player.duration), color = Z.dim, fontSize = 12.sp, modifier = Modifier.weight(1f),
                style = TextStyle(textAlign = androidx.compose.ui.text.style.TextAlign.End))
        }
        Spacer(Modifier.height(12.dp))
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly, verticalAlignment = Alignment.CenterVertically) {
            RoundButton(Glyph.Prev, 52.dp) { player.prev() }
            RoundButton(if (player.playing) Glyph.Pause else Glyph.Play, 72.dp, filled = true) { player.toggle() }
            RoundButton(Glyph.Next, 52.dp) { player.next() }
        }
        Spacer(Modifier.height(16.dp))
        if (song != null) {
            val isSaved = a.saved.containsKey(song.key)
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.Center) {
                Link(if (isSaved) "saved on phone · remove" else "save to phone") {
                    if (isSaved) Repo.unsave(listOf(song)) else Repo.save(listOf(song))
                }
            }
        }
    }
}

// ---- setup and settings ----

@Composable
fun Field(label: String, value: String, password: Boolean = false, onChange: (String) -> Unit) {
    OutlinedTextField(
        value, onChange, Modifier.fillMaxWidth().padding(vertical = 4.dp),
        label = { Text(label) },
        singleLine = true,
        visualTransformation = if (password) PasswordVisualTransformation() else androidx.compose.ui.text.input.VisualTransformation.None,
        keyboardOptions = KeyboardOptions(keyboardType = if (password) KeyboardType.Password else KeyboardType.Text),
        colors = OutlinedTextFieldDefaults.colors(
            focusedTextColor = Z.text, unfocusedTextColor = Z.text,
            focusedBorderColor = Z.pink, unfocusedBorderColor = Z.faint,
            focusedLabelColor = Z.pink, unfocusedLabelColor = Z.dim, cursorColor = Z.pink,
        ),
    )
}

fun scanPairingCode(ctx: android.content.Context, done: (Boolean) -> Unit) {
    val options = GmsBarcodeScannerOptions.Builder().setBarcodeFormats(Barcode.FORMAT_QR_CODE).build()
    GmsBarcodeScanning.getClient(ctx, options).startScan()
        .addOnSuccessListener { code -> done(Repo.pairFrom(code.rawValue ?: "")) }
        .addOnFailureListener {
            Toast.makeText(ctx, "The code reader isn't available: ${it.message}", Toast.LENGTH_LONG).show()
        }
}

@Composable
fun SetupScreen(onDone: () -> Unit) {
    val ctx = LocalContext.current
    val cur = Repo.settings.value
    var manual by remember { mutableStateOf(false) }
    var server by remember { mutableStateOf(cur.server) }
    var group by remember { mutableStateOf(cur.group) }
    var password by remember { mutableStateOf(cur.password) }
    var name by remember { mutableStateOf(cur.name) }
    LazyColumn(Modifier.fillMaxSize().statusBarsPadding().navigationBarsPadding().padding(horizontal = 20.dp)) {
        item {
            Caption("botched sync", Modifier.padding(top = 20.dp))
            BigTitle("welcome", 56.sp)
            Text(
                "Stream the music on your computer, and your friends' music, from Botched Sync. " +
                    "On the computer, open settings > music > friend sync and choose \"show pairing code\".",
                color = Z.dim, fontSize = 16.sp, modifier = Modifier.padding(vertical = 12.dp),
            )
            Spacer(Modifier.height(12.dp))
            Box(
                Modifier.clip(CircleShape).background(Z.accent).clickable {
                    scanPairingCode(ctx) { ok ->
                        if (ok) onDone() else Toast.makeText(ctx, "That isn't a Botched Sync pairing code.", Toast.LENGTH_LONG).show()
                    }
                }.padding(horizontal = 28.dp, vertical = 14.dp),
            ) { Text("scan pairing code", color = Z.text, fontSize = 18.sp) }
            Spacer(Modifier.height(18.dp))
            Link(if (manual) "hide" else "type it in instead") { manual = !manual }
            if (manual) {
                Field("server", server) { server = it }
                Field("group code", group) { group = it }
                Field("server password (if it has one)", password, password = true) { password = it }
                Field("name for this phone", name) { name = it }
                Link("save and connect", accent = true) {
                    if (group.trim().length < 8) Toast.makeText(ctx, "The group code is too short.", Toast.LENGTH_SHORT).show()
                    else { Repo.configure(server, group, password, name); onDone() }
                }
            }
            Spacer(Modifier.height(40.dp))
        }
    }
}

@Composable
fun SettingsScreen() {
    val ctx = LocalContext.current
    val s by Repo.settings.collectAsState()
    val status by Repo.status.collectAsState()
    val saved by Repo.saved.collectAsState()
    val cached by Repo.cached.collectAsState()
    val savedMb = remember(saved) { Repo.savedBytes() / (1024 * 1024) }
    val cacheMb = remember(cached) { Repo.cacheBytes() / (1024 * 1024) }
    LazyColumn(Modifier.fillMaxSize().padding(horizontal = 20.dp)) {
        item {
            Caption("botched sync", Modifier.padding(top = 14.dp))
            BigTitle("settings", 50.sp)
            Caption("friend sync", Modifier.padding(top = 16.dp))
            Text(s.server, color = Z.text, fontSize = 18.sp)
            Text("as \"${s.name}\" · $status", color = Z.dim, fontSize = 13.sp)
            Link("scan a new pairing code") {
                scanPairingCode(ctx) { ok ->
                    Toast.makeText(ctx, if (ok) "Paired." else "That isn't a Botched Sync pairing code.", Toast.LENGTH_SHORT).show()
                }
            }
            Link("reconnect") { Repo.connect() }
            Caption("podcasts", Modifier.padding(top = 20.dp))
            val peers by Repo.peers.collectAsState()
            val streamSats by Pods.streamSats.collectAsState()
            val owner = remember(peers, s) { Pods.ownerId() }
            Text("your computer: " + (if (owner.isEmpty()) "not picked" else Repo.nameOf(owner)), color = Z.text, fontSize = 16.sp)
            Text("Podcasts sync with this computer: its shows, and played episodes both ways. Tap one to change it.",
                color = Z.dim, fontSize = 13.sp)
            peers.values.filter { !it.phone && it.id != owner }.forEach { p ->
                Link("use ${p.name.ifBlank { "someone" }}") { Repo.setOwner(p.id) }
            }
            Link(if (streamSats) "streaming sats while you listen: on" else "streaming sats while you listen: off") {
                Pods.setStreamSats(!streamSats)
            }
            Text("Uses the sats-a-minute and wallet set in Botched Sync on the computer (0 there means off).",
                color = Z.dim, fontSize = 13.sp)
            val podMb = remember(Pods.downloaded.collectAsState().value) { Pods.downloadedBytes() / (1024 * 1024) }
            Text("downloaded episodes: $podMb MB (deleted once played)", color = Z.dim, fontSize = 13.sp)
            Caption("on this phone", Modifier.padding(top = 20.dp))
            Text("${saved.size} saved songs · $savedMb MB", color = Z.text, fontSize = 16.sp)
            Text("recently streamed: ${cached.size} songs · $cacheMb MB (up to 3 GB, oldest cleared first)", color = Z.dim, fontSize = 13.sp)
            Link("clear recently streamed") { Repo.clearCache() }
            Caption("activity", Modifier.padding(top = 20.dp))
            val activity by Repo.activity.collectAsState()
            if (activity.isEmpty()) Text("Nothing yet.", color = Z.dim, fontSize = 13.sp)
            activity.forEach { Text(it, color = Z.dim, fontSize = 12.sp) }
            Caption("updates", Modifier.padding(top = 20.dp))
            val update by Updater.state.collectAsState()
            Text("this is build ${Updater.build}" + (if (Updater.enabled) " · updates from ${Updater.release}" else ""),
                color = Z.text, fontSize = 16.sp)
            if (update.status.isNotEmpty()) Text(update.status, color = Z.dim, fontSize = 13.sp)
            if (update.progress >= 0f) Text("${(update.progress * 100).toInt()}%", color = Z.pink, fontSize = 13.sp)
            if (update.available > Updater.build && update.progress < 0f)
                Link("update to build ${update.available}", accent = true) { Updater.update(ctx) }
            if (Updater.enabled) Link("check for updates") { Updater.check() }
            Caption("about", Modifier.padding(top = 20.dp))
            Text("Botched Sync for Android. Songs stream through your relay from whoever's computer has them.",
                color = Z.dim, fontSize = 13.sp)
            Spacer(Modifier.height(40.dp))
        }
    }
}
