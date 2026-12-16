// Botched Sync for Android — the books tab: your computer's audiobooks, series as one tile.
// License: GPL-3.0-or-later
package app.botchedsync.ui

import android.graphics.BitmapFactory
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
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
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.itemsIndexed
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
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.botchedsync.Book
import app.botchedsync.Books
import app.botchedsync.PlayerConn
import app.botchedsync.Repo
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

private fun clock(ms: Long): String {
    val s = (ms / 1000).coerceAtLeast(0)
    return if (s >= 3600) "%d:%02d:%02d".format(s / 3600, s / 60 % 60, s % 60) else "%d:%02d".format(s / 60, s % 60)
}

private fun hoursText(ms: Long): String {
    val m = ms / 60_000
    return if (m >= 60) "${m / 60} hr ${m % 60} min" else "$m min"
}

/** A book's cover, asked from your computer the first time it's shown. */
@Composable
fun BookCover(id: String, modifier: Modifier = Modifier, px: Int = 300, title: String = "") {
    val version by Books.covers.collectAsState()
    val bmp by produceState<ImageBitmap?>(null, id, version) {
        value = withContext(Dispatchers.IO) {
            val f = Books.coverFile(id)
            if (!f.exists()) null else {
                val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                BitmapFactory.decodeFile(f.path, o)
                var sample = 1
                while (o.outWidth / (sample * 2) >= px) sample *= 2
                BitmapFactory.decodeFile(f.path, BitmapFactory.Options().apply { inSampleSize = sample })?.asImageBitmap()
            }
        }
    }
    LaunchedEffect(id) { Books.wantCover(id) }
    Box(modifier.background(Brush.linearGradient(listOf(Color(0xFF2A2A2A), Color(0xFF151515)))), contentAlignment = Alignment.Center) {
        val b = bmp
        if (b != null) Image(b, null, Modifier.matchParentSize(), contentScale = ContentScale.Crop)
        else if (title.isNotEmpty()) Text(title.take(1).lowercase(), color = Z.faint, fontSize = 36.sp, fontWeight = FontWeight.Light)
    }
}

/** A tile in the books grid: a book, or a series standing for its books. */
private data class Tile(val book: Book?, val series: String, val count: Int, val coverId: String, val title: String, val sub: String)

private fun tiles(books: List<Book>): List<Tile> {
    val out = ArrayList<Tile>()
    val seen = HashSet<String>()
    for (b in books) {
        if (b.series.isBlank()) {
            out.add(Tile(b, "", 1, b.id, b.title, b.author)); continue
        }
        if (!seen.add(b.series)) continue
        val all = books.filter { it.series == b.series }.sortedBy { if (it.seriesIndex > 0) it.seriesIndex else 1e9 }
        out.add(
            if (all.size == 1) Tile(all[0], "", 1, all[0].id, all[0].title, all[0].author)
            else Tile(null, b.series, all.size, all.first().id, b.series, "${all.size} books · ${all.first().author}"),
        )
    }
    return out
}

@Composable
fun BooksPivot(open: (Screen) -> Unit) {
    val books by Books.books.collectAsState()
    val status by Books.status.collectAsState()
    val spots by Books.spots.collectAsState()
    val list = remember(books) { tiles(books.sortedBy { (it.series.ifBlank { it.title }).lowercase().removePrefix("the ") }) }
    // carry on: the books you've started, most recent first
    val started = remember(books, spots) {
        books.filter { b -> spots[b.id]?.let { it.ms > 0 || it.part > 1 } == true }.sortedByDescending { spots[it.id]?.at ?: 0 }.take(3)
    }
    LazyVerticalGrid(
        GridCells.Adaptive(150.dp),
        Modifier.fillMaxSize(),
        contentPadding = PaddingValues(start = 16.dp, end = 16.dp, bottom = 16.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        verticalArrangement = Arrangement.spacedBy(14.dp),
    ) {
        item(span = { GridItemSpan(maxLineSpan) }) {
            Column {
                Text(status, color = Z.dim, fontSize = 13.sp, modifier = Modifier.padding(start = 4.dp))
                if (started.isNotEmpty()) {
                    Caption("carry on", Modifier.padding(start = 4.dp, top = 10.dp))
                    started.forEach { b ->
                        val sp = spots[b.id]
                        Row(Modifier.fillMaxWidth().clickable { open(Screen.BookPage(b.id)) }.padding(vertical = 6.dp, horizontal = 4.dp),
                            verticalAlignment = Alignment.CenterVertically) {
                            BookCover(b.id, Modifier.size(44.dp), px = 132, title = b.title)
                            Column(Modifier.padding(start = 12.dp)) {
                                Text(b.title.lowercase(), color = Z.text, fontSize = 17.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                Text((if (b.parts.size > 1) "part ${sp?.part} · " else "") + clock(sp?.ms ?: 0), color = Z.pink, fontSize = 12.sp)
                            }
                        }
                    }
                }
                if (books.isEmpty()) Empty("No audiobooks yet. Books in Botched Sync on your computer show up here.")
            }
        }
        items(list, key = { (it.book?.id ?: "s:" + it.series) }) { t ->
            Column(Modifier.clickable { if (t.book != null) open(Screen.BookPage(t.book.id)) else open(Screen.BookSeriesPage(t.series)) }) {
                Box {
                    BookCover(t.coverId, Modifier.fillMaxWidth().aspectRatio(1f), title = t.title)
                    if (t.book == null) Text("${t.count}", Modifier.align(Alignment.BottomEnd).background(Z.pink).padding(horizontal = 8.dp, vertical = 2.dp),
                        color = Z.text, fontSize = 13.sp)
                }
                Text(t.title.lowercase(), color = Z.text, fontSize = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.padding(top = 4.dp))
                Text(t.sub.lowercase(), color = Z.dim, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
        }
    }
}

@Composable
fun BookSeriesScreen(series: String, open: (Screen) -> Unit) {
    val books by Books.books.collectAsState()
    val list = remember(books, series) { books.filter { it.series == series }.sortedBy { if (it.seriesIndex > 0) it.seriesIndex else 1e9 } }
    LazyVerticalGrid(
        GridCells.Adaptive(150.dp),
        Modifier.fillMaxSize(),
        contentPadding = PaddingValues(start = 16.dp, end = 16.dp, bottom = 16.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
        verticalArrangement = Arrangement.spacedBy(14.dp),
    ) {
        item(span = { GridItemSpan(maxLineSpan) }) {
            Column {
                Caption("series · in order", Modifier.padding(top = 14.dp, start = 4.dp))
                BigTitle(series, 40.sp)
            }
        }
        items(list, key = { it.id }) { b ->
            Column(Modifier.clickable { open(Screen.BookPage(b.id)) }) {
                BookCover(b.id, Modifier.fillMaxWidth().aspectRatio(1f), title = b.title)
                Text(b.title.lowercase(), color = Z.text, fontSize = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.padding(top = 4.dp))
                Text((if (b.seriesIndex > 0) "book ${"%.4g".format(b.seriesIndex).trimEnd('0').trimEnd('.')} · " else "") + b.author.lowercase(),
                    color = Z.dim, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
        }
    }
}

@Composable
fun BookScreen(id: String, player: PlayerConn) {
    val books by Books.books.collectAsState()
    val spots by Books.spots.collectAsState()
    val lib by Repo.library.collectAsState()
    val a = avail(lib)
    val book = books.firstOrNull { it.id == id } ?: run {
        Empty("This book isn't in your computer's list any more.")
        return
    }
    val spot = spots[id]
    val playingPart = Books.partInfo(player.currentKey)?.takeIf { it.first == id }?.second
    val allSaved = book.parts.all { a.saved.containsKey(it.key) }
    LazyColumn(Modifier.fillMaxSize()) {
        item {
            Column(Modifier.padding(horizontal = 20.dp)) {
                Caption(book.author.ifBlank { "audiobook" }, Modifier.padding(top = 14.dp))
                Text(book.title.lowercase(), color = Z.text, fontSize = 32.sp, fontWeight = FontWeight.Light, lineHeight = 36.sp)
                Row(Modifier.padding(vertical = 10.dp), verticalAlignment = Alignment.Top) {
                    BookCover(id, Modifier.size(150.dp), px = 450, title = book.title)
                    Column(Modifier.padding(start = 16.dp)) {
                        if (book.series.isNotBlank()) Text(book.series + if (book.seriesIndex > 0) " · book ${"%.4g".format(book.seriesIndex).trimEnd('0').trimEnd('.')}" else "",
                            color = Z.dim, fontSize = 13.sp)
                        Text("${book.parts.size} ${if (book.parts.size == 1) "part" else "parts"} · ${hoursText(book.ms)}", color = Z.dim, fontSize = 13.sp)
                        Spacer(Modifier.height(6.dp))
                        Link(
                            when {
                                playingPart != null -> "playing"
                                spot != null && (spot.ms > 5000 || spot.part > 1) ->
                                    "resume" + (if (book.parts.size > 1) " part ${spot.part}" else "") + " at ${clock(spot.ms)}"
                                else -> "play"
                            }, accent = true,
                        ) { if (playingPart == null) player.playBook(book) }
                        if (spot != null && (spot.ms > 5000 || spot.part > 1)) Link("start over") { player.playBook(book, 1, 0) }
                        Link(if (allSaved) "remove from phone" else "save to phone") {
                            if (allSaved) Repo.unsave(book.parts) else Repo.save(book.parts)
                        }
                    }
                }
                Caption("parts", Modifier.padding(top = 6.dp))
            }
        }
        itemsIndexed(book.parts, key = { _, p -> p.key }) { i, p ->
            val n = i + 1
            Line(
                p.title,
                clock(p.ms) + (if (spot?.part == n && spot.ms > 0) " · you're at ${clock(spot.ms)}" else ""),
                dim = !a.playable(p),
                trailing = {
                    if (playingPart == n) GlyphIcon(Glyph.Play, Modifier.size(18.dp), Z.pink)
                    SongState(p, a)
                },
            ) { player.playBook(book, n, if (spot?.part == n) spot.ms else 0) }
        }
        item { Spacer(Modifier.height(24.dp)) }
    }
}

@Composable
fun BookNowPlaying(player: PlayerConn, open: (Screen) -> Unit) {
    val books by Books.books.collectAsState()
    val (id, part) = Books.partInfo(player.currentKey) ?: return
    val book = books.firstOrNull { it.id == id }
    var dragging by remember { mutableStateOf<Float?>(null) }
    Column(Modifier.fillMaxSize().padding(horizontal = 20.dp)) {
        Caption(book?.author ?: "audiobook", Modifier.padding(top = 14.dp))
        Text((book?.title ?: player.album).lowercase(), color = Z.text, fontSize = 26.sp, fontWeight = FontWeight.Light, maxLines = 2,
            overflow = TextOverflow.Ellipsis, modifier = Modifier.clickable { open(Screen.BookPage(id)) })
        Spacer(Modifier.height(10.dp))
        BookCover(id, Modifier.fillMaxWidth().aspectRatio(1f).widthIn(max = 420.dp), px = 900, title = book?.title ?: "")
        Spacer(Modifier.height(12.dp))
        Text(player.title.lowercase() + if ((book?.parts?.size ?: 1) > 1) "  ·  part $part of ${book?.parts?.size}" else "",
            color = Z.pink, fontSize = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        val dur = player.duration.coerceAtLeast(1)
        Slider(
            value = dragging ?: (player.position.toFloat() / dur).coerceIn(0f, 1f),
            onValueChange = { dragging = it },
            onValueChangeFinished = { dragging?.let { player.seek((it * dur).toLong()) }; dragging = null },
            colors = SliderDefaults.colors(thumbColor = Z.text, activeTrackColor = Z.pink, inactiveTrackColor = Z.faint),
        )
        Row(Modifier.fillMaxWidth()) {
            Text(clock(player.position), color = Z.dim, fontSize = 12.sp, modifier = Modifier.weight(1f))
            if (player.buffering) Text("getting it...", color = Z.pink, fontSize = 12.sp)
            Text("-" + clock(player.duration - player.position), color = Z.dim, fontSize = 12.sp, modifier = Modifier.weight(1f), textAlign = TextAlign.End)
        }
        Spacer(Modifier.height(10.dp))
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly, verticalAlignment = Alignment.CenterVertically) {
            RoundButton(Glyph.Prev, 44.dp) { player.prev() }
            Text("-30", Modifier.clickable { player.seekBy(-30_000) }.padding(8.dp), color = Z.text, fontSize = 20.sp)
            RoundButton(if (player.playing) Glyph.Pause else Glyph.Play, 72.dp, filled = true) { player.toggle() }
            Text("+30", Modifier.clickable { player.seekBy(30_000) }.padding(8.dp), color = Z.text, fontSize = 20.sp)
            RoundButton(Glyph.Next, 44.dp) { player.next() }
        }
        Spacer(Modifier.height(10.dp))
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.Center) {
            listOf(0.8f, 1f, 1.2f, 1.5f, 1.75f, 2f).forEach { s ->
                Text(if (s == 1f) "1×" else "$s×".replace(".0×", "×"), Modifier.clickable { player.setPlaybackSpeed(s) }.padding(horizontal = 8.dp, vertical = 6.dp),
                    color = if (player.speed == s) Z.orange else Z.dim, fontSize = 15.sp)
            }
        }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.Center) {
            Link("all parts") { open(Screen.BookPage(id)) }
        }
    }
}
