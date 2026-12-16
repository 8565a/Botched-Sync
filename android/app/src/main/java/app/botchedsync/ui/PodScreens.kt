// Botched Sync for Android — the podcasts tab: shows, episodes, and Podcasting 2.0 extras.
// License: GPL-3.0-or-later
package app.botchedsync.ui

import android.graphics.BitmapFactory
import android.text.Html
import android.util.LruCache
import android.widget.Toast
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.botchedsync.Chapter
import app.botchedsync.PlayerConn
import app.botchedsync.PodEpisode
import app.botchedsync.PodShow
import app.botchedsync.Pods
import app.botchedsync.TranscriptLine
import app.botchedsync.sha1Hex
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import okhttp3.Request
import java.io.File
import java.text.DateFormat
import java.util.Date

// ---- pictures from the internet (podcast art), kept on the phone ----

private val netBitmaps = object : LruCache<String, ImageBitmap>(24 * 1024 * 1024) {
    override fun sizeOf(key: String, value: ImageBitmap) = value.width * value.height * 4
}

private fun loadNet(ctx: android.content.Context, url: String, px: Int): ImageBitmap? {
    val ck = "$url@$px"
    netBitmaps.get(ck)?.let { return it }
    val dir = File(ctx.cacheDir, "podart").apply { mkdirs() }
    val f = File(dir, sha1Hex(url))
    if (!f.exists()) {
        try {
            Pods.http.newCall(Request.Builder().url(url).header("User-Agent", "BotchedSync").build()).execute().use { r ->
                if (!r.isSuccessful) return null
                val tmp = File(dir, f.name + ".tmp")
                r.body?.byteStream()?.use { input -> tmp.outputStream().use { input.copyTo(it) } } ?: return null
                tmp.renameTo(f)
            }
        } catch (e: Exception) {
            return null
        }
    }
    val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeFile(f.path, o)
    var sample = 1
    while (o.outWidth / (sample * 2) >= px) sample *= 2
    val bmp = BitmapFactory.decodeFile(f.path, BitmapFactory.Options().apply { inSampleSize = sample }) ?: return null
    return bmp.asImageBitmap().also { netBitmaps.put(ck, it) }
}

@Composable
fun NetImage(url: String, modifier: Modifier = Modifier, px: Int = 300, fallback: String = "") {
    val ctx = LocalContext.current
    val bmp by produceState<ImageBitmap?>(null, url, px) {
        value = if (url.startsWith("http")) withContext(Dispatchers.IO) { loadNet(ctx, url, px) } else null
    }
    Box(modifier.background(Brush.linearGradient(listOf(Color(0xFF2A2A2A), Color(0xFF151515)))), contentAlignment = Alignment.Center) {
        val b = bmp
        if (b != null) Image(b, null, Modifier.matchParentSize(), contentScale = ContentScale.Crop)
        else if (fallback.isNotEmpty()) Text(fallback.take(1).lowercase(), color = Z.faint, fontSize = 32.sp, fontWeight = FontWeight.Light)
    }
}

// ---- small helpers ----

private fun date(ms: Long): String = if (ms <= 0) "" else DateFormat.getDateInstance(DateFormat.MEDIUM).format(Date(ms))

private fun length(ms: Long): String {
    val m = ms / 60_000
    return if (m >= 60) "${m / 60} hr ${m % 60} min" else "$m min"
}

private fun hms(ms: Long): String {
    val s = (ms / 1000).coerceAtLeast(0)
    return if (s >= 3600) "%d:%02d:%02d".format(s / 3600, s / 60 % 60, s % 60) else "%d:%02d".format(s / 60, s % 60)
}

private fun episodeLine(ep: PodEpisode, pos: Long?): String = listOfNotNull(
    date(ep.date).ifEmpty { null },
    if (ep.season > 0 || ep.number > 0) (if (ep.season > 0) "S${ep.season} " else "") + (if (ep.number > 0) "E${ep.number}" else "") else null,
    when {
        ep.played -> "played"
        pos != null && pos > 0 && ep.ms > 0 -> "${length(ep.ms - pos)} left"
        ep.ms > 0 -> length(ep.ms)
        else -> null
    },
).joinToString(" · ")

// ---- the tab ----

@Composable
fun PodcastsPivot(open: (Screen) -> Unit) {
    val shows by Pods.shows.collectAsState()
    val status by Pods.status.collectAsState()
    LazyColumn(Modifier.fillMaxSize()) {
        item {
            Column(Modifier.padding(horizontal = 20.dp)) {
                Text(status, color = Z.dim, fontSize = 13.sp)
                val busy by Pods.refreshingNow.collectAsState()
                Row {
                    Link("add a podcast", accent = true) { open(Screen.PodSearch) }
                    Spacer(Modifier.width(24.dp))
                    Link(if (busy) "checking for new episodes..." else "check for new episodes") { if (!busy) Pods.refreshAll(force = true) }
                }
            }
        }
        if (shows.isEmpty()) item { Empty("No podcasts yet. Shows you follow in Botched Sync on your computer show up here, and so do ones you add here.") }
        items(shows, key = { it.feed }) { s ->
            Row(
                Modifier.fillMaxWidth().clickable { open(Screen.PodShowPage(s.feed)) }.padding(horizontal = 20.dp, vertical = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                NetImage(s.image, Modifier.size(64.dp), px = 192, fallback = s.title)
                Column(Modifier.weight(1f).padding(start = 14.dp)) {
                    Text(s.title.lowercase(), color = Z.text, fontSize = 20.sp, fontWeight = FontWeight.Light, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text(
                        listOfNotNull(s.author.ifBlank { null }, if (s.unplayed > 0) "${s.unplayed} unplayed" else "all played").joinToString(" · "),
                        color = if (s.unplayed > 0) Z.pink else Z.dim, fontSize = 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis,
                    )
                }
            }
        }
        item { Spacer(Modifier.height(24.dp)) }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun PodShowScreen(feed: String, open: (Screen) -> Unit, close: () -> Unit) {
    val shows by Pods.shows.collectAsState()
    val positions by Pods.positions.collectAsState()
    val downloaded by Pods.downloaded.collectAsState()
    val progress by Pods.progress.collectAsState()
    val uri = LocalUriHandler.current
    val show = shows.firstOrNull { it.feed == feed } ?: run {
        Empty("This show isn't in your computer's list any more.")
        return
    }
    var confirm by remember { mutableStateOf(false) }
    val hosts = show.episodes.firstOrNull()?.persons?.filter { it.role.equals("host", true) }.orEmpty()
    LazyColumn(Modifier.fillMaxSize()) {
        item {
            Column(Modifier.padding(horizontal = 20.dp)) {
                Caption(show.author.ifBlank { "podcast" }, Modifier.padding(top = 14.dp))
                BigTitle(show.title, 38.sp)
                Row(Modifier.padding(vertical = 8.dp), verticalAlignment = Alignment.Top) {
                    NetImage(show.image, Modifier.size(140.dp), px = 420, fallback = show.title)
                    Column(Modifier.padding(start = 16.dp)) {
                        Text("${show.episodes.size} episodes · ${show.unplayed} unplayed", color = Z.dim, fontSize = 13.sp)
                        if (hosts.isNotEmpty()) Text("hosted by " + hosts.joinToString(", ") { it.name }, color = Z.dim, fontSize = 13.sp)
                        if (show.episodes.any { it.hasValue }) Text("⚡ takes boosts", color = Z.orange, fontSize = 13.sp)
                        show.funding.forEach { f -> Link(f.text.lowercase()) { uri.openUri(f.url) } }
                        Link(if (confirm) "tap again to unfollow" else "unfollow", accent = confirm) {
                            if (confirm) { Pods.unsubscribe(feed); close() } else confirm = true
                        }
                    }
                }
                Caption("episodes", Modifier.padding(top = 6.dp))
                Text("Tap to open. Press and hold to mark played or unplayed.", color = Z.faint, fontSize = 12.sp)
            }
        }
        if (show.episodes.isEmpty()) item { Empty("Reading this show's feed...") }
        items(show.episodes, key = { it.guid }) { ep ->
            val p = progress[ep.guid]
            Row(
                Modifier.fillMaxWidth()
                    .combinedClickable(onClick = { open(Screen.PodEpisodePage(ep.guid)) }, onLongClick = { Pods.setPlayed(ep, !ep.played) })
                    .padding(horizontal = 20.dp, vertical = 9.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Column(Modifier.weight(1f)) {
                    Text(ep.title.lowercase(), color = if (ep.played) Z.faint else Z.text, fontSize = 19.sp, fontWeight = FontWeight.Light,
                        maxLines = 2, overflow = TextOverflow.Ellipsis)
                    Text(episodeLine(ep, positions[ep.guid]), color = if (ep.played) Z.faint else Z.dim, fontSize = 12.sp)
                }
                when {
                    p != null -> Text("${(p * 100).toInt()}%", color = Z.pink, fontSize = 13.sp)
                    Pods.isDownloaded(ep.guid) && downloaded.isNotEmpty() -> GlyphIcon(Glyph.Saved, Modifier.size(20.dp), Z.dim)
                }
            }
        }
        item { Spacer(Modifier.height(24.dp)) }
    }
}

@Composable
fun PodEpisodeScreen(guid: String, player: PlayerConn, open: (Screen) -> Unit) {
    val shows by Pods.shows.collectAsState()
    val positions by Pods.positions.collectAsState()
    val progress by Pods.progress.collectAsState()
    val downloaded by Pods.downloaded.collectAsState()
    val ep = shows.firstNotNullOfOrNull { s -> s.episodes.firstOrNull { it.guid == guid } } ?: run {
        Empty("This episode isn't in your computer's list any more.")
        return
    }
    val show = shows.firstOrNull { it.feed == ep.feed }
    val isDown = Pods.isDownloaded(guid) && downloaded.isNotEmpty()
    val pos = positions[guid]
    val playingThis = player.currentKey == ep.mediaId
    val chapters by produceState(emptyList<Chapter>(), ep.chaptersUrl) { value = Pods.chapters(ep) }
    val transcript by produceState(emptyList<TranscriptLine>(), ep.transcriptUrl) { value = Pods.transcript(ep) }
    val tabs = listOfNotNull("notes", if (chapters.isNotEmpty()) "chapters" else null, if (transcript.isNotEmpty()) "transcript" else null)
    var tab by remember { mutableStateOf("notes") }
    var boosting by remember { mutableStateOf(false) }
    val notes = remember(ep.notes) { Html.fromHtml(ep.notes, Html.FROM_HTML_MODE_COMPACT).toString().trim() }
    val listState = rememberLazyListState()
    LazyColumn(Modifier.fillMaxSize(), state = listState) {
        item {
            Column(Modifier.padding(horizontal = 20.dp)) {
                Caption(show?.title ?: "podcast", Modifier.padding(top = 14.dp).clickable { open(Screen.PodShowPage(ep.feed)) })
                Text(ep.title.lowercase(), color = Z.text, fontSize = 30.sp, fontWeight = FontWeight.Light, lineHeight = 34.sp)
                Text(episodeLine(ep, pos), color = Z.dim, fontSize = 13.sp, modifier = Modifier.padding(vertical = 4.dp))
                Row(Modifier.padding(vertical = 6.dp), verticalAlignment = Alignment.Top) {
                    NetImage(ep.image, Modifier.size(130.dp), px = 390, fallback = ep.title)
                    Column(Modifier.padding(start = 16.dp)) {
                        Link(
                            when {
                                playingThis -> "playing"
                                pos != null && pos > 0 -> "resume at ${hms(pos)}"
                                else -> "play"
                            }, accent = true,
                        ) { if (!playingThis) player.playPodcast(ep, show) }
                        val p = progress[guid]
                        Link(
                            when {
                                p != null -> "downloading ${(p * 100).toInt()}% · stop"
                                isDown -> "remove download"
                                else -> "download"
                            },
                        ) { if (p != null || isDown) Pods.deleteDownload(guid) else Pods.download(ep) }
                        Link(if (ep.played) "mark unplayed" else "mark played") { Pods.setPlayed(ep, !ep.played) }
                        if (ep.hasValue) Link("⚡ boost") { boosting = !boosting }
                    }
                }
                if (boosting) BoostBox(ep, player) { boosting = false }
                if (ep.persons.isNotEmpty()) {
                    Caption("people", Modifier.padding(top = 10.dp))
                    PeopleRow(ep)
                }
                Row(Modifier.padding(top = 14.dp)) {
                    tabs.forEach {
                        Text(it, Modifier.clickable { tab = it }.padding(end = 20.dp, top = 4.dp, bottom = 6.dp),
                            color = if (it == tab) Z.text else Z.dim, fontSize = 18.sp)
                    }
                }
            }
        }
        when (tab) {
            "chapters" -> items(chapters) { c ->
                val current = playingThis && chapters.lastOrNull { it.startMs <= player.position } == c
                Row(
                    Modifier.fillMaxWidth().clickable {
                        if (playingThis) player.seek(c.startMs) else {
                            Pods.setPosition(ep.guid, c.startMs.coerceAtLeast(1)); player.playPodcast(ep, show)
                        }
                    }.padding(horizontal = 20.dp, vertical = 7.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    if (c.img.startsWith("http")) NetImage(c.img, Modifier.size(40.dp), px = 120)
                    Text(hms(c.startMs), color = Z.dim, fontSize = 13.sp, modifier = Modifier.padding(horizontal = 10.dp).width(56.dp))
                    Text(c.title.ifBlank { "chapter" }, color = if (current) Z.pink else Z.text, fontSize = 16.sp, modifier = Modifier.weight(1f))
                }
            }
            "transcript" -> {
                val timed = transcript.firstOrNull()?.startMs?.let { it >= 0 } == true
                itemsIndexed(transcript) { _, l ->
                    val current = playingThis && timed && player.position in l.startMs..l.endMs.coerceAtLeast(l.startMs + 1)
                    Column(
                        Modifier.fillMaxWidth().clickable(enabled = timed) {
                            if (playingThis) player.seek(l.startMs) else {
                                Pods.setPosition(ep.guid, l.startMs.coerceAtLeast(1)); player.playPodcast(ep, show)
                            }
                        }.padding(horizontal = 20.dp, vertical = 5.dp),
                    ) {
                        if (l.speaker.isNotBlank() || timed)
                            Text(listOfNotNull(l.speaker.ifBlank { null }, if (timed) hms(l.startMs) else null).joinToString(" · "),
                                color = Z.faint, fontSize = 11.sp)
                        Text(l.text, color = if (current) Z.pink else Z.text, fontSize = 15.sp)
                    }
                }
            }
            else -> item {
                Text(notes.ifEmpty { "No show notes." }, color = Z.text, fontSize = 15.sp, lineHeight = 21.sp,
                    modifier = Modifier.padding(horizontal = 20.dp))
            }
        }
        item { Spacer(Modifier.height(32.dp)) }
    }
}

@Composable
private fun PeopleRow(ep: PodEpisode) {
    val uri = LocalUriHandler.current
    Row(Modifier.horizontalScroll(rememberScrollState()).padding(vertical = 4.dp)) {
        ep.persons.forEach { p ->
            Column(
                Modifier.width(84.dp).clickable(enabled = p.href.startsWith("http")) { uri.openUri(p.href) }.padding(end = 10.dp),
                horizontalAlignment = Alignment.CenterHorizontally,
            ) {
                NetImage(p.img, Modifier.size(56.dp).clip(CircleShape), px = 168, fallback = p.name)
                Text(p.name, color = Z.text, fontSize = 12.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
                Text(p.role.lowercase(), color = Z.dim, fontSize = 11.sp, maxLines = 1)
            }
        }
    }
}

@Composable
private fun BoostBox(ep: PodEpisode, player: PlayerConn, done: () -> Unit) {
    var sats by remember { mutableStateOf(1000) }
    var message by remember { mutableStateOf("") }
    val result by Pods.boostResult.collectAsState()
    Column(Modifier.fillMaxWidth().padding(vertical = 8.dp)) {
        Caption("boost (paid by your computer's wallet)")
        Row(Modifier.horizontalScroll(rememberScrollState())) {
            listOf(100, 500, 1000, 2100, 5000, 10000).forEach { n ->
                Text("$n", Modifier.clickable { sats = n }.padding(end = 16.dp, top = 6.dp, bottom = 6.dp),
                    color = if (n == sats) Z.orange else Z.dim, fontSize = 18.sp)
            }
            Text("sats", color = Z.dim, fontSize = 14.sp, modifier = Modifier.padding(top = 9.dp))
        }
        Field("message (optional)", message) { message = it.take(200) }
        Link("send $sats sats", accent = true) {
            val at = if (player.currentKey == ep.mediaId) player.position else (Pods.positions.value[ep.guid] ?: 0L)
            Pods.boost(ep, sats, message, at)
        }
        if (result.isNotEmpty()) Text(result, color = Z.dim, fontSize = 13.sp)
    }
}

@Composable
fun PodSearchScreen(open: (Screen) -> Unit) {
    val ctx = LocalContext.current
    val scope = rememberCoroutineScope()
    val shows by Pods.shows.collectAsState()
    var term by remember { mutableStateOf("") }
    var found by remember { mutableStateOf(emptyList<Pods.Found>()) }
    var searching by remember { mutableStateOf(false) }
    var asked by remember { mutableStateOf(setOf<String>()) }
    LazyColumn(Modifier.fillMaxSize()) {
        item {
            Column(Modifier.padding(horizontal = 20.dp)) {
                Caption("podcasts", Modifier.padding(top = 14.dp))
                BigTitle("add a podcast", 40.sp)
                Field("search, or paste a feed address", term) { term = it }
                Link(if (searching) "searching..." else "search", accent = true) {
                    if (term.isBlank() || searching) return@Link
                    searching = true
                    scope.launch {
                        found = Pods.search(term)
                        searching = false
                        if (found.isEmpty()) Toast.makeText(ctx, "Nothing found.", Toast.LENGTH_SHORT).show()
                    }
                }
                Text("Following a show here adds it to Botched Sync on your computer too (now, or when it's next on).", color = Z.faint, fontSize = 12.sp)
            }
        }
        items(found, key = { it.feed }) { f ->
            val following = shows.any { it.feed == f.feed }
            Row(
                Modifier.fillMaxWidth().clickable(enabled = !following && f.feed !in asked) {
                    Pods.subscribe(f.feed)
                    asked = asked + f.feed
                    Toast.makeText(ctx, "Asked your computer to follow ${f.title}.", Toast.LENGTH_SHORT).show()
                }.padding(horizontal = 20.dp, vertical = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                NetImage(f.image, Modifier.size(56.dp), px = 168, fallback = f.title)
                Column(Modifier.weight(1f).padding(start = 12.dp)) {
                    Text(f.title.lowercase(), color = Z.text, fontSize = 18.sp, fontWeight = FontWeight.Light, maxLines = 2, overflow = TextOverflow.Ellipsis)
                    Text(f.author, color = Z.dim, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                Text(
                    when {
                        following -> "following"
                        f.feed in asked -> "adding..."
                        else -> "follow"
                    },
                    color = if (following || f.feed in asked) Z.dim else Z.pink, fontSize = 14.sp,
                )
            }
        }
        item { Spacer(Modifier.height(24.dp)) }
    }
}

// ---- now playing, for an episode ----

@Composable
fun PodNowPlaying(player: PlayerConn, open: (Screen) -> Unit) {
    val shows by Pods.shows.collectAsState()
    val guid = player.currentKey?.removePrefix("pod:") ?: return
    val ep = shows.firstNotNullOfOrNull { s -> s.episodes.firstOrNull { it.guid == guid } }
    val show = shows.firstOrNull { it.feed == ep?.feed }
    val chapters by produceState(emptyList<Chapter>(), ep?.chaptersUrl) { value = ep?.let { Pods.chapters(it) } ?: emptyList() }
    val chapter = chapters.lastOrNull { it.startMs <= player.position }
    var dragging by remember { mutableStateOf<Float?>(null) }
    Column(Modifier.fillMaxSize().padding(horizontal = 20.dp)) {
        Caption(show?.title ?: "podcast", Modifier.padding(top = 14.dp).clickable { ep?.let { open(Screen.PodShowPage(it.feed)) } })
        Spacer(Modifier.height(10.dp))
        // the chapter's picture when it has one, else the episode's
        NetImage(chapter?.img?.takeIf { it.startsWith("http") } ?: ep?.image ?: "",
            Modifier.fillMaxWidth().aspectRatio(1f).widthIn(max = 420.dp), px = 900, fallback = player.title)
        Spacer(Modifier.height(12.dp))
        Text(player.title.lowercase(), color = Z.text, fontSize = 24.sp, fontWeight = FontWeight.Light, maxLines = 2,
            overflow = TextOverflow.Ellipsis, modifier = Modifier.clickable { ep?.let { open(Screen.PodEpisodePage(it.guid)) } })
        if (chapter != null && chapter.title.isNotBlank()) Text(chapter.title, color = Z.pink, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        val dur = player.duration.coerceAtLeast(1)
        Slider(
            value = dragging ?: (player.position.toFloat() / dur).coerceIn(0f, 1f),
            onValueChange = { dragging = it },
            onValueChangeFinished = { dragging?.let { player.seek((it * dur).toLong()) }; dragging = null },
            colors = SliderDefaults.colors(thumbColor = Z.text, activeTrackColor = Z.pink, inactiveTrackColor = Z.faint),
        )
        Row(Modifier.fillMaxWidth()) {
            Text(hms(player.position), color = Z.dim, fontSize = 12.sp, modifier = Modifier.weight(1f))
            if (player.buffering) Text("getting it...", color = Z.pink, fontSize = 12.sp)
            Text("-" + hms(player.duration - player.position), color = Z.dim, fontSize = 12.sp, modifier = Modifier.weight(1f),
                textAlign = androidx.compose.ui.text.style.TextAlign.End)
        }
        Spacer(Modifier.height(10.dp))
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly, verticalAlignment = Alignment.CenterVertically) {
            Text("-15", Modifier.clickable { player.seekBy(-15_000) }.padding(10.dp), color = Z.text, fontSize = 20.sp)
            RoundButton(if (player.playing) Glyph.Pause else Glyph.Play, 72.dp, filled = true) { player.toggle() }
            Text("+30", Modifier.clickable { player.seekBy(30_000) }.padding(10.dp), color = Z.text, fontSize = 20.sp)
        }
        Spacer(Modifier.height(10.dp))
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.Center) {
            listOf(0.8f, 1f, 1.25f, 1.5f, 1.75f, 2f).forEach { s ->
                Text(if (s == 1f) "1×" else "$s×".replace(".0×", "×"), Modifier.clickable { player.setPlaybackSpeed(s) }.padding(horizontal = 8.dp, vertical = 6.dp),
                    color = if (player.speed == s) Z.orange else Z.dim, fontSize = 15.sp)
            }
        }
        if (chapters.size > 1) Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.Center) {
            Text("previous chapter", Modifier.clickable {
                val i = chapters.indexOf(chapter)
                val target = if (chapter != null && player.position - chapter.startMs > 3000) chapter else chapters.getOrNull(i - 1)
                target?.let { player.seek(it.startMs) }
            }.padding(10.dp), color = Z.dim, fontSize = 14.sp)
            Text("next chapter", Modifier.clickable {
                chapters.getOrNull(chapters.indexOf(chapter) + 1)?.let { player.seek(it.startMs) }
            }.padding(10.dp), color = Z.dim, fontSize = 14.sp)
        }
        if (ep != null) Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.Center) {
            Link("details, chapters, transcript") { open(Screen.PodEpisodePage(ep.guid)) }
        }
    }
}
