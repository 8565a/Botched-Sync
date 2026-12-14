// What you listened to and watched, for "your year" (a yearly wrapped):
//  - songs: played in this app, and plays counted by the Zune itself (read
//    each time it's connected; new plays since last time count for that day)
//  - podcasts: episodes played here, and episodes you finished on the Zune
//  - audiobooks: time listened here, and parts played on the Zune (its play counts)
//  - TV and movies: your Jellyfin watch history (fetched again each time), and
//    local videos played to the end here
// A year runs December 1 to November 30 and is ready on November 30, so
// December counts toward the next one. AppData/plays.json, one row per thing per day.
// License: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

class PlayStats : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    explicit PlayStats(QObject *parent = nullptr);
    int revision() const { return m_revision; }

    // A song played here (counted once it has played 30 seconds, or half if shorter).
    Q_INVOKABLE void recordPlay(const QString &title, const QString &artist, const QString &album, double ms);
    // Something else played here: kind "podcast" (group = show), "tv" (group = show) or "movie".
    Q_INVOKABLE void recordListen(const QString &kind, const QString &title, const QString &group, double ms);
    // Time spent listening to an audiobook here (added up as you listen).
    Q_INVOKABLE void recordBookTime(const QString &book, const QString &author, double ms);
    // The Zune's play counts: [{ title, artist, album, ms, plays }] for songs, and
    // [{ kind: "audiobook", title (part), artist (book), ms, plays }] for audiobook parts. The first time a
    // Zune is read only remembers its counts (older plays have no date). Returns new plays.
    Q_INVOKABLE int zuneCounts(const QString &zuneName, const QVariantList &songs);
    // Podcast episodes the Zune says you finished: [{ title, artist (show), ms }].
    Q_INVOKABLE void zunePodcasts(const QVariantList &episodes);
    // Your Jellyfin watch history: [{ kind ("tv"|"movie"), title, show, ms, plays, day (yyyyMMdd) }].
    // Replaces what came from Jellyfin before.
    Q_INVOKABLE void setJellyfinHistory(const QVariantList &items);

    // Years with anything in them, newest first (the current one always).
    Q_INVOKABLE QVariantList years() const;
    Q_INVOKABLE int currentYear() const;
    // Everything for one year: see playstats.cpp.
    Q_INVOKABLE QVariantMap wrapped(int year) const;

signals:
    void changed();

private:
    // kind: s(ong) p(odcast) b(ook: title = book, artist = author, ms = total time) t(v) m(ovie);
    // src: z(une) c(omputer) j(ellyfin)
    struct Row { int day = 0; char kind = 's', src = 'c'; QString title, artist, album; double ms = 0; int plays = 0; };
    void load();
    void save() const;
    void add(const Row &row);
    void reindex();
    void touched();
    static QString identity(const QString &title, const QString &artist);
    static int yearOf(int day);   // December goes with the next year

    QVector<Row> m_rows;
    QHash<QString, int> m_index;                      // day|kind|src|identity -> row
    QHash<QString, QHash<QString, int>> m_zuneSeen;   // zune name -> identity -> last count
    int m_revision = 0;
};
