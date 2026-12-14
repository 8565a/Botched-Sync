// Botched Sync for Android — the Zune look: black, big lowercase type, the Botched pink-to-orange.
// License: GPL-3.0-or-later
package app.botchedsync.ui

import android.graphics.BitmapFactory
import android.util.LruCache
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import app.botchedsync.Album
import app.botchedsync.Repo
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

object Z {
    val bg = Color(0xFF000000)
    val text = Color(0xFFFFFFFF)
    val dim = Color(0xFF8A8A8A)
    val faint = Color(0xFF3A3A3A)
    val pink = Color(0xFFFF2E88)
    val coral = Color(0xFFFF5A4E)
    val orange = Color(0xFFFF9A1F)
    val accent = Brush.linearGradient(listOf(pink, coral, orange))
    val accentH = Brush.horizontalGradient(listOf(pink, coral, orange))
}

enum class Glyph { Play, Pause, Next, Prev, Back, Save, Saved, Shuffle }

@Composable
fun GlyphIcon(glyph: Glyph, modifier: Modifier = Modifier, color: Color = Z.text) {
    Canvas(modifier) {
        val w = size.width
        val h = size.height
        val stroke = Stroke(width = w * 0.09f, cap = StrokeCap.Round)
        when (glyph) {
            Glyph.Play -> drawPath(Path().apply {
                moveTo(w * 0.3f, h * 0.2f); lineTo(w * 0.8f, h * 0.5f); lineTo(w * 0.3f, h * 0.8f); close()
            }, color)
            Glyph.Pause -> {
                drawRect(color, Offset(w * 0.27f, h * 0.2f), Size(w * 0.16f, h * 0.6f))
                drawRect(color, Offset(w * 0.57f, h * 0.2f), Size(w * 0.16f, h * 0.6f))
            }
            Glyph.Next, Glyph.Prev -> {
                val flip = glyph == Glyph.Prev
                fun x(v: Float) = if (flip) w - v * w else v * w
                drawPath(Path().apply {
                    moveTo(x(0.22f), h * 0.25f); lineTo(x(0.62f), h * 0.5f); lineTo(x(0.22f), h * 0.75f); close()
                }, color)
                drawRect(color, Offset(minOf(x(0.66f), x(0.76f)), h * 0.25f), Size(w * 0.1f, h * 0.5f))
            }
            Glyph.Back -> {
                drawLine(color, Offset(w * 0.25f, h * 0.5f), Offset(w * 0.78f, h * 0.5f), stroke.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.25f, h * 0.5f), Offset(w * 0.47f, h * 0.28f), stroke.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.25f, h * 0.5f), Offset(w * 0.47f, h * 0.72f), stroke.width, StrokeCap.Round)
            }
            Glyph.Save -> {
                drawLine(color, Offset(w * 0.5f, h * 0.2f), Offset(w * 0.5f, h * 0.65f), stroke.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.3f, h * 0.47f), Offset(w * 0.5f, h * 0.67f), stroke.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.7f, h * 0.47f), Offset(w * 0.5f, h * 0.67f), stroke.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.25f, h * 0.82f), Offset(w * 0.75f, h * 0.82f), stroke.width, StrokeCap.Round)
            }
            Glyph.Saved -> {
                drawLine(color, Offset(w * 0.22f, h * 0.52f), Offset(w * 0.42f, h * 0.72f), stroke.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.42f, h * 0.72f), Offset(w * 0.8f, h * 0.3f), stroke.width, StrokeCap.Round)
            }
            Glyph.Shuffle -> {
                drawLine(color, Offset(w * 0.2f, h * 0.3f), Offset(w * 0.8f, h * 0.7f), stroke.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.2f, h * 0.7f), Offset(w * 0.8f, h * 0.3f), stroke.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.8f, h * 0.3f), Offset(w * 0.62f, h * 0.3f), stroke.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.8f, h * 0.7f), Offset(w * 0.62f, h * 0.7f), stroke.width, StrokeCap.Round)
            }
        }
    }
}

/** The Zune's round outlined button. */
@Composable
fun RoundButton(glyph: Glyph, size: Dp = 48.dp, filled: Boolean = false, onClick: () -> Unit) {
    Box(
        Modifier
            .size(size)
            .clip(CircleShape)
            .then(if (filled) Modifier.background(Z.accent) else Modifier.border(2.dp, Z.text, CircleShape))
            .clickable(onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        GlyphIcon(glyph, Modifier.size(size * 0.55f))
    }
}

private val bitmaps = object : LruCache<String, ImageBitmap>(16 * 1024 * 1024) {
    override fun sizeOf(key: String, value: ImageBitmap) = value.width * value.height * 4
}

private fun loadCover(albumId: String, px: Int): ImageBitmap? {
    val ck = "$albumId@$px"
    bitmaps.get(ck)?.let { return it }
    val f = Repo.coverFile(albumId)
    if (!f.exists()) return null
    val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeFile(f.path, o)
    var sample = 1
    while (o.outWidth / (sample * 2) >= px) sample *= 2
    val bmp = BitmapFactory.decodeFile(f.path, BitmapFactory.Options().apply { inSampleSize = sample }) ?: return null
    return bmp.asImageBitmap().also { bitmaps.put(ck, it) }
}

/** An album's cover, asked from whoever has it the first time it's shown. */
@Composable
fun Cover(album: Album?, modifier: Modifier = Modifier, px: Int = 300) {
    val version by Repo.covers.collectAsState()
    val bmp by produceState<ImageBitmap?>(null, album?.id, version) {
        value = album?.let { a -> withContext(Dispatchers.IO) { loadCover(a.id, px) } }
    }
    LaunchedEffect(album?.id) { album?.let { Repo.wantCover(it) } }
    Box(modifier.background(Brush.linearGradient(listOf(Color(0xFF2A2A2A), Color(0xFF151515)))), contentAlignment = Alignment.Center) {
        val b = bmp
        if (b != null) {
            Image(b, null, Modifier.matchParentSize(), contentScale = ContentScale.Crop)
        } else if (album != null) {
            Text(
                album.title.take(1).lowercase(),
                color = Z.faint,
                fontSize = 40.sp,
                fontWeight = FontWeight.Light,
            )
        }
    }
}
