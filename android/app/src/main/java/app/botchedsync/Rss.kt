// Botched Sync for Android — reads a podcast's RSS feed, Podcasting 2.0 tags included.
// Episodes are identified the way the computer app does it (the item's <guid>, or its
// enclosure address when there's none), so played episodes and positions match up.
// License: GPL-3.0-or-later
package app.botchedsync

import android.util.Xml
import org.xmlpull.v1.XmlPullParser
import java.io.StringReader
import java.text.SimpleDateFormat
import java.util.Locale

object Rss {
    private const val ITUNES = "http://www.itunes.com/dtds/podcast-1.0.dtd"
    private const val CONTENT = "http://purl.org/rss/1.0/modules/content/"
    // podcast: namespace (two spellings are in use)
    private fun isPod(ns: String?) = ns != null && (ns.contains("podcastindex.org/namespace") || ns.contains("podcastindex-org/podcast-namespace"))

    private val dateFormats = listOf(
        "EEE, dd MMM yyyy HH:mm:ss Z", "EEE, d MMM yyyy HH:mm:ss Z", "EEE, dd MMM yyyy HH:mm:ss zzz",
        "EEE, d MMM yyyy HH:mm:ss zzz", "dd MMM yyyy HH:mm:ss Z", "EEE, dd MMM yyyy HH:mm Z", "yyyy-MM-dd'T'HH:mm:ssXXX",
    )

    private fun date(s: String): Long {
        val t = s.trim()
        for (f in dateFormats) {
            try {
                return SimpleDateFormat(f, Locale.US).parse(t)?.time ?: continue
            } catch (_: Exception) {
            }
        }
        return 0
    }

    /** itunes:duration: seconds, mm:ss or hh:mm:ss. */
    private fun duration(s: String): Long {
        val parts = s.trim().split(":").mapNotNull { it.trim().toDoubleOrNull() }
        if (parts.isEmpty()) return 0
        var sec = 0.0
        for (p in parts) sec = sec * 60 + p
        return (sec * 1000).toLong()
    }

    /** Best transcript first: JSON (timed, with speakers), then WebVTT, SRT, HTML, text. */
    private fun transcriptRank(type: String, url: String): Int {
        val t = type.lowercase()
        val u = url.lowercase().substringBefore('?')
        return when {
            "json" in t || u.endsWith(".json") -> 5
            "vtt" in t || u.endsWith(".vtt") -> 4
            "srt" in t || "subrip" in t || u.endsWith(".srt") -> 3
            "html" in t || u.endsWith(".html") -> 2
            else -> 1
        }
    }

    private class Item {
        var guid = ""; var title = ""; var url = ""; var date = 0L; var ms = 0L; var image = ""
        var notes = ""; var summary = ""; var chapters = ""; var transcript = ""; var transcriptType = ""; var rank = 0
        var season = 0; var number = 0; val persons = ArrayList<Person>(); var value = false
    }

    fun parse(feed: String, xml: String): PodShow {
        val p = Xml.newPullParser()
        p.setFeature(XmlPullParser.FEATURE_PROCESS_NAMESPACES, true)
        p.setInput(StringReader(xml))
        var title = ""; var author = ""; var image = ""; var showValue = false
        val funding = ArrayList<Funding>()
        val showPersons = ArrayList<Person>()
        val items = ArrayList<Item>()
        var cur: Item? = null
        var inImage = false
        var depth = 0
        var itemDepth = -1

        fun text(): String = try { p.nextText().trim() } catch (_: Exception) { "" }

        while (true) {
            val ev = p.next()
            if (ev == XmlPullParser.END_DOCUMENT) break
            if (ev == XmlPullParser.END_TAG) {
                if (p.name == "item" && depth == itemDepth) {
                    cur?.let { if (it.url.isNotEmpty()) items.add(it) }
                    cur = null
                    itemDepth = -1
                } else if (p.name == "image" && p.namespace.isNullOrEmpty()) inImage = false
                depth--
                continue
            }
            if (ev != XmlPullParser.START_TAG) continue
            depth++
            val name = p.name
            val ns = p.namespace
            val it = cur
            fun attr(a: String): String = p.getAttributeValue(null, a) ?: ""
            if (name == "item" && ns.isNullOrEmpty()) {
                cur = Item(); itemDepth = depth
                continue
            }
            // nextText() moves to the end tag: count it as closed here
            fun textAndClose(): String { val t = text(); depth--; return t }
            if (it == null) {
                when {
                    ns.isNullOrEmpty() && name == "image" -> inImage = true
                    ns.isNullOrEmpty() && name == "url" && inImage -> { if (image.isEmpty()) image = textAndClose() }
                    ns.isNullOrEmpty() && name == "title" && !inImage -> { val t = textAndClose(); if (title.isEmpty()) title = t }
                    ns == ITUNES && name == "author" -> { val t = textAndClose(); if (author.isEmpty()) author = t }
                    ns == ITUNES && name == "image" -> { val h = attr("href"); if (h.isNotEmpty()) image = h }
                    isPod(ns) && name == "funding" -> { val u = attr("url"); val t = textAndClose(); if (u.startsWith("http")) funding.add(Funding(u, t.ifBlank { "Support the show" })) }
                    isPod(ns) && name == "person" -> { val r = attr("role"); val im = attr("img"); val h = attr("href"); val n = textAndClose(); if (n.isNotBlank()) showPersons.add(Person(n, r.ifBlank { "host" }, im, h)) }
                    isPod(ns) && name == "value" -> showValue = true
                }
            } else {
                when {
                    ns.isNullOrEmpty() && name == "title" -> it.title = textAndClose()
                    ns.isNullOrEmpty() && name == "guid" -> it.guid = textAndClose()
                    ns.isNullOrEmpty() && name == "enclosure" -> if (it.url.isEmpty()) it.url = attr("url").trim()
                    ns.isNullOrEmpty() && name == "pubDate" -> it.date = date(textAndClose())
                    ns.isNullOrEmpty() && name == "description" -> { val t = textAndClose(); if (it.notes.isEmpty()) it.notes = t }
                    ns == CONTENT && name == "encoded" -> { val t = textAndClose(); if (t.isNotBlank()) it.notes = t }
                    ns == ITUNES && name == "summary" -> it.summary = textAndClose()
                    ns == ITUNES && name == "duration" -> it.ms = duration(textAndClose())
                    ns == ITUNES && name == "image" -> attr("href").let { h -> if (h.isNotEmpty()) it.image = h }
                    ns == ITUNES && name == "season" -> { val n = textAndClose().toIntOrNull() ?: 0; if (it.season == 0) it.season = n }
                    ns == ITUNES && name == "episode" -> { val n = textAndClose().toIntOrNull() ?: 0; if (it.number == 0) it.number = n }
                    isPod(ns) && name == "season" -> it.season = textAndClose().toIntOrNull() ?: it.season
                    isPod(ns) && name == "episode" -> it.number = textAndClose().toDoubleOrNull()?.toInt() ?: it.number
                    isPod(ns) && name == "chapters" -> it.chapters = attr("url")
                    isPod(ns) && name == "transcript" -> {
                        val u = attr("url"); val t = attr("type"); val r = transcriptRank(t, u)
                        if (u.startsWith("http") && r > it.rank) { it.transcript = u; it.transcriptType = t; it.rank = r }
                    }
                    isPod(ns) && name == "person" -> { val r = attr("role"); val im = attr("img"); val h = attr("href"); val n = textAndClose(); if (n.isNotBlank()) it.persons.add(Person(n, r.ifBlank { "host" }, im, h)) }
                    isPod(ns) && name == "value" -> it.value = true
                }
            }
        }
        val eps = items.map { i ->
            PodEpisode(
                feed = feed,
                guid = i.guid.ifEmpty { i.url },
                title = i.title.ifBlank { "untitled episode" },
                url = i.url,
                date = i.date,
                ms = i.ms,
                played = false,
                image = i.image.ifEmpty { image },
                notes = i.notes.ifEmpty { i.summary },
                chaptersUrl = i.chapters,
                transcriptUrl = i.transcript,
                transcriptType = i.transcriptType,
                season = i.season,
                number = i.number,
                persons = i.persons.ifEmpty { showPersons },
                hasValue = i.value || showValue,
            )
        }.sortedByDescending { it.date }
        return PodShow(feed, title.ifBlank { "Podcast" }, author, image, funding, eps)
    }
}
