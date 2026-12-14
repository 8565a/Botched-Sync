// Botched Sync for Android — what a song, a person and the music collection look like.
// License: GPL-3.0-or-later
package app.botchedsync

import org.json.JSONArray
import java.security.MessageDigest

/** One song as Botched Sync on a computer describes it (same fields as its "index" message). */
data class Song(
    val key: String,
    val artist: String,
    val albumArtist: String,
    val album: String,
    val title: String,
    val track: Int,
    val year: Int,
    val genre: String,
    val ms: Long,
    val size: Long,
    val ext: String,
) {
    val shownArtist: String get() = albumArtist.ifBlank { artist }.ifBlank { "Unknown Artist" }
    val shownAlbum: String get() = album.ifBlank { "Unknown Album" }
    val albumId: String get() = norm(shownArtist) + "\u001F" + norm(shownAlbum)
    val fileExt: String get() = ext.lowercase().filter { it.isLetterOrDigit() }.ifEmpty { "mp3" }

    fun toJson(): JSONArray = JSONArray().apply {
        put(key); put(artist); put(albumArtist); put(album); put(title)
        put(track); put(year); put(genre); put(ms); put(size); put(ext)
    }

    companion object {
        fun fromJson(a: JSONArray): Song? {
            val key = a.optString(0)
            if (key.isEmpty()) return null
            return Song(
                key = key,
                artist = a.optString(1),
                albumArtist = a.optString(2),
                album = a.optString(3),
                title = a.optString(4).ifBlank { "Unknown" },
                track = a.optInt(5),
                year = a.optInt(6),
                genre = a.optString(7),
                ms = a.optDouble(8, 0.0).toLong(),
                size = a.optDouble(9, 0.0).toLong(),
                ext = a.optString(10),
            )
        }
    }
}

/** Same rule as the computer app: lower case, anything but letters and digits becomes one space. */
fun norm(s: String): String =
    s.lowercase().replace(Regex("[^\\p{L}\\p{N}]+"), " ").trim()

fun sha1Hex(s: String): String =
    MessageDigest.getInstance("SHA-1").digest(s.toByteArray()).joinToString("") { "%02x".format(it) }

/** Someone in the group: a computer running Botched Sync. */
data class Peer(
    val id: String,
    val name: String,
    val online: Boolean,
    val phone: Boolean = false,
    val songs: List<Song> = emptyList(),
)

data class Album(
    val id: String,
    val title: String,
    val artist: String,
    val year: Int,
    val songs: List<Song>,
)

data class Artist(val name: String, val albums: List<Album>) {
    val songCount: Int get() = albums.sumOf { it.songs.size }
}

/** Everything that can be played: every friend's songs plus what's saved on the phone, once each. */
data class MusicLibrary(
    val songs: List<Song> = emptyList(),
    val albums: List<Album> = emptyList(),
    val artists: List<Artist> = emptyList(),
    val sources: Map<String, List<String>> = emptyMap(),   // song key -> ids of people who have it
) {
    companion object {
        fun build(songs: Iterable<Song>, sources: Map<String, List<String>>): MusicLibrary {
            val unique = LinkedHashMap<String, Song>()
            for (s in songs) if (!unique.containsKey(s.key)) unique[s.key] = s
            val byAlbum = unique.values.groupBy { it.albumId }
            val albums = byAlbum.values.map { list ->
                val first = list.first()
                Album(
                    id = first.albumId,
                    title = first.shownAlbum,
                    artist = first.shownArtist,
                    year = list.maxOf { it.year },
                    songs = list.sortedWith(compareBy<Song> { it.track == 0 }.thenBy { it.track }.thenBy { it.title.lowercase() }),
                )
            }.sortedWith(compareBy<Album> { sortName(it.title) }.thenBy { sortName(it.artist) })
            val artists = albums.groupBy { norm(it.artist) }.values.map { a ->
                Artist(a.first().artist, a.sortedWith(compareByDescending<Album> { it.year }.thenBy { sortName(it.title) }))
            }.sortedBy { sortName(it.name) }
            val sortedSongs = unique.values.sortedWith(compareBy<Song> { sortName(it.title) }.thenBy { sortName(it.shownArtist) })
            return MusicLibrary(sortedSongs, albums, artists, sources)
        }

        fun sortName(s: String): String {
            val l = s.lowercase().trim()
            return if (l.startsWith("the ") && l.length > 4) l.substring(4) else l
        }
    }
}
