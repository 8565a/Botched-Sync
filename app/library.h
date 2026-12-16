// zunesync — local media library: scans the music, video, podcast and
// audiobook folders, caches tags, and answers the queries the UI needs.
// License: GPL-3.0-or-later
#pragma once

#include <QFutureWatcher>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVector>

#include <atomic>
#include <memory>

struct Track {
    QString path, title, artist, albumArtist, album, genre, art;
    int trackNo = 0, disc = 0, year = 0, durationMs = 0;
    qint64 size = 0, mtime = 0;
};

struct MediaItem {
    QString path, title, group;
    int durationMs = 0;
    qint64 size = 0, mtime = 0;
    // videos only
    QString kind;          // "tv" | "movie" | "other"
    QString show;          // TV series name (TheTVDB/TMDB name once looked up)
    int season = 0, episode = 0;
    QString showKey;       // show name from the folder/file name (lookup key)
    // audiobooks only
    QString album, author; // from the file's tags
    QString bookDir;       // the book's folder (CD1/Disc 2 folders count as the book above them)
    QString bookTitle, bookAuthor, folderSeries;   // worked out per book after the scan
    double folderSeriesIndex = 0;
    bool seriesTagged = false;   // the series came from the files' own tags (wins over a lookup)
    QString fileTitle;     // title from the file itself, before any lookup
    QString thumb;         // frame grab (url)
};

struct LibraryFolders {
    QString music, videos, podcasts, audiobooks;
};

struct ScanResult {
    QVector<Track> tracks;
    QVector<MediaItem> videos, podcasts, audiobooks;
};

class Library : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(int songCount READ songCount NOTIFY changed)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(int scanDone READ scanDone NOTIFY progressChanged)
    Q_PROPERTY(int scanTotal READ scanTotal NOTIFY progressChanged)
    Q_PROPERTY(QString musicFolder READ musicFolder WRITE setMusicFolder NOTIFY foldersChanged)
    Q_PROPERTY(QString videoFolder READ videoFolder WRITE setVideoFolder NOTIFY foldersChanged)
    Q_PROPERTY(QString podcastFolder READ podcastFolder WRITE setPodcastFolder NOTIFY foldersChanged)
    Q_PROPERTY(QString audiobookFolder READ audiobookFolder WRITE setAudiobookFolder NOTIFY foldersChanged)
    Q_PROPERTY(bool darkTheme READ darkTheme WRITE setDarkTheme NOTIFY darkThemeChanged)
    Q_PROPERTY(int playlistRevision READ playlistRevision NOTIFY playlistsChanged)
    // Copy songs that are on the Zune but not on this computer whenever it connects.
    Q_PROPERTY(bool autoImport READ autoImport WRITE setAutoImport NOTIFY autoImportChanged)
    // Music sync to the Zune: "all" (every song), "picked" (only artists, albums
    // and songs you mark), "off". With "all" or "picked" it runs whenever the
    // Zune connects; "sync now" on the Zune page runs it by hand.
    Q_PROPERTY(QString musicSync READ musicSync WRITE setMusicSync NOTIFY syncChanged)
    Q_PROPERTY(int syncRevision READ syncRevision NOTIFY syncChanged)
    // Playback modes, remembered between sessions.
    Q_PROPERTY(QString tmdbKey READ tmdbKey WRITE setTmdbKey NOTIFY keysChanged)
    Q_PROPERTY(QString tvdbKey READ tvdbKey WRITE setTvdbKey NOTIFY keysChanged)
    Q_PROPERTY(bool shuffle READ shuffle WRITE setShuffle NOTIFY playModeChanged)
    Q_PROPERTY(bool repeat READ repeat WRITE setRepeat NOTIFY playModeChanged)

public:
    explicit Library(QObject *parent = nullptr);

    // Loads the cached library, then starts a background rescan.
    void start();

    int revision() const { return m_revision; }
    int songCount() const { return int(m_tracks.size()); }
    bool scanning() const { return m_scanning; }
    int scanDone() const { return m_done->load(); }
    int scanTotal() const { return m_total->load(); }

    QString musicFolder() const { return m_folders.music; }
    const QVector<Track> &tracks() const { return m_tracks; }   // for friend sync
    // Where you stopped in one of your own videos (ms, 0 = from the start).
    Q_INVOKABLE double resumeFor(const QString &path) const;
    Q_INVOKABLE void saveResume(const QString &path, double positionMs, double durationMs);
    QString videoFolder() const { return m_folders.videos; }
    QString podcastFolder() const { return m_folders.podcasts; }
    QString audiobookFolder() const { return m_folders.audiobooks; }
    void setMusicFolder(const QString &path);
    void setVideoFolder(const QString &path);
    void setPodcastFolder(const QString &path);
    void setAudiobookFolder(const QString &path);

    bool darkTheme() const { return m_dark; }
    void setDarkTheme(bool dark);
    bool autoImport() const { return m_autoImport; }
    void setAutoImport(bool on);
    QString musicSync() const { return m_musicSync; }
    void setMusicSync(const QString &mode);
    int syncRevision() const { return m_syncRevision; }
    // What's marked for "picked" sync. kind: "artist" (artist), "album"
    // (artist + album) or "song" (path). An artist or album marked takes in
    // songs added to it later too.
    Q_INVOKABLE bool isPicked(const QString &kind, const QString &artist, const QString &album, const QString &path) const;
    Q_INVOKABLE void setPicked(const QString &kind, const QString &artist, const QString &album, const QString &path, bool on);
    Q_INVOKABLE int pickedCount() const { return int(m_picks.size()); }
    // The songs the current mode puts on the Zune (all, or the picked ones).
    Q_INVOKABLE QVariantList syncSongs() const;
    bool shuffle() const { return m_shuffle; }
    void setShuffle(bool on);
    bool repeat() const { return m_repeat; }
    void setRepeat(bool on);

    Q_INVOKABLE void rescan();

    Q_INVOKABLE QStringList artists() const;
    Q_INVOKABLE QStringList genres() const;
    Q_INVOKABLE QVariantList albums(const QString &artist) const;   // "" = every album
    Q_INVOKABLE QVariantList recentAlbums(int count) const;
    Q_INVOKABLE QVariantList songs(const QString &artist, const QString &album) const;
    Q_INVOKABLE QVariantList songsInGenre(const QString &genre) const;
    Q_INVOKABLE QVariantList mediaItems(const QString &kind) const; // videos | podcasts | audiobooks
    Q_INVOKABLE QStringList mediaGroups(const QString &kind) const;

    // ---- videos by category ----
    Q_INVOKABLE QVariantList videosOfKind(const QString &kind) const;   // "movie" | "other"
    Q_INVOKABLE QStringList videoShows() const;
    Q_INVOKABLE QVariantList videoSeasons(const QString &show) const;  // [{ label, season }]
    Q_INVOKABLE QVariantList videoEpisodes(const QString &show, int season) const;  // season -1 = all
    // Posters for TV shows ("tv", show name) and movies ("movie", title).
    Q_INVOKABLE QString posterFor(const QString &kind, const QString &name) const;   // url, or ""
    QString posterPath(const QString &kind, const QString &name) const;               // cache file (.jpg)
    Q_INVOKABLE bool setPosterFromFile(const QString &kind, const QString &name, const QUrl &file);
    void posterSaved();   // refresh the views after a poster download
    QStringList showsWithoutPoster() const;
    QStringList moviesWithoutPoster() const;

    // ---- audiobooks: books, series, authors ----
    // Book: { key (folder), title, author, art, series, seriesIndex, seriesLabel, parts, length }
    Q_INVOKABLE QVariantList audiobooks() const;
    Q_INVOKABLE QVariantList bookParts(const QString &key) const;
    // Clean up an audiobook's tags in its files: { title, author, narrator, year, genre,
    // numberParts (bool: track numbers 1..n in the order shown) }. Returns "" or what failed.
    Q_INVOKABLE QVariantMap bookTags(const QString &key) const;

    // Where you are in each book (part number from 1, and the spot in it), shared with your
    // phone (phonebooks.cpp). Each spot carries when it was set; the newest one wins.
    Q_INVOKABLE QVariantMap bookPosition(const QString &infoKey) const;   // { part, ms } or empty
    // Your place in each book on the Zune: kept when it moved since the last time it was plugged in.
    Q_INVOKABLE int takeZuneBookSpots(const QVariantList &onZune);
    Q_INVOKABLE void saveBookPosition(const QString &infoKey, int part, double ms);
    void setBookPositionFrom(const QString &infoKey, int part, double ms, qint64 at);   // from the phone
    QJsonObject bookPositions() const;       // infoKey -> [part, ms, at]
    // Every book with its parts, for your phone; a part's key fetches its file (partPath).
    QVariantList booksForPhone() const;
    QString partPath(const QString &partKey) const;
    static QString partKeyFor(const QString &path);
    Q_INVOKABLE QString editBook(const QString &key, const QVariantMap &changes);
    Q_INVOKABLE QVariantList audiobookSeries() const;                       // [{ name, author, count, art }]
    Q_INVOKABLE QVariantList booksInSeries(const QString &series) const;    // in series order
    Q_INVOKABLE QStringList audiobookAuthors() const;
    Q_INVOKABLE QVariantList booksByAuthor(const QString &author) const;
    // Cover and series from Audible's catalog / Open Library, kept in book-info.json.
    QVariantList booksNeedingInfo(bool all) const;   // [{ infoKey, title, author }]
    QString bookCoverPath(const QString &infoKey) const;
    void setBookInfo(const QString &infoKey, const QVariantMap &info);  // { series, seq, asin, source }
    // The cover at bookCoverPath(infoKey) is one you picked: it wins over the book's own.
    void useChosenBookCover(const QString &infoKey);

    // Official names from TheTVDB / TMDB. Display only: files are never renamed.
    // key = the show's folder name or the movie's file title.
    QStringList showsNeedingNames() const;
    QStringList moviesNeedingNames() const;
    QList<int> seasonsOfShowKey(const QString &key) const;
    void setVideoNames(const QString &kind, const QString &key, const QString &name,
                       const QJsonObject &episodes);   // episodes: {"1:5": "Title"}

    // API keys the user enters in settings (stored only on this computer).
    QString tmdbKey() const { return m_tmdbKey; }
    void setTmdbKey(const QString &k);
    QString tvdbKey() const { return m_tvdbKey; }
    void setTvdbKey(const QString &k);

    Q_INVOKABLE QString formatSize(double bytes) const;
    Q_INVOKABLE QString pathFromUrl(const QUrl &url) const;
    Q_INVOKABLE QUrl urlFromPath(const QString &path) const;
    Q_INVOKABLE bool folderExists(const QString &path) const;
    Q_INVOKABLE QString folderOf(const QString &path) const;

    // ---- right-click actions ----
    // rating uses the Zune's encoding: 8 = I like it, 3 = I don't like it, 0 = unrated
    Q_INVOKABLE void setRating(const QStringList &paths, int rating);
    // Moves files to the trash and drops them from the collection.
    Q_INVOKABLE QVariantMap deleteFiles(const QStringList &paths);
    // Current tags for the edit dialog; fields that differ between files are listed in "mixed".
    Q_INVOKABLE QVariantMap tagsFor(const QStringList &paths) const;
    // Writes only the fields in `changes`. Returns "" or an error message.
    Q_INVOKABLE QString editTags(const QStringList &paths, const QVariantMap &changes);
    // Songs whose title has track numbers stuck on the front ("08 - 08 - Song",
    // or "08 - Song" on track 8), and fixing their title tags. Returns how many.
    Q_INVOKABLE int numberedTitles() const;
    // For songs on the Zune (device.songs): the album each belongs in, from your
    // collection — { id, artist, album, albumArtist, genre, art } — for device.fixAlbums.
    Q_INVOKABLE QVariantList albumRepairs(const QVariantList &deviceSongs) const;
    // The songs in `songs` the Zune doesn't have yet, judged the same way as the
    // Zune's duplicates (so a copy kept there counts, and removed duplicates don't come back).
    Q_INVOKABLE QVariantList notOnZune(const QVariantList &songs, const QVariantList &zuneSongs) const;

    // ---- genre cleanup ----
    // Genres that are the same thing spelled differently ("Hip-Hop", "Hip Hop", "hiphop"):
    // [{ name (the most used spelling), songs, variants: [{ name, songs }] }]
    Q_INVOKABLE QVariantList genreGroups() const;
    // Every song in one of `from` gets genre `to`, written into the files. Returns "" or an error.
    Q_INVOKABLE QString renameGenres(const QStringList &from, const QString &to);

    // ---- tag fixer ----
    // Albums with something missing or messy (no year, no track numbers, numbers stuck on
    // titles, no album artist, Unknown Artist): [{ artist, album, tracks: [{path, title,
    // artist, albumArtist, album, trackNo, disc, year, durationMs}] }]
    Q_INVOKABLE QVariantList messyAlbums() const;
    // One album the same way (to check it from its right-click menu).
    Q_INVOKABLE QVariantMap albumForTags(const QString &artist, const QString &album) const;
    // [{ path, changes: {title, artist, albumArtist, album, trackNo, disc, year} }], written into the files.
    Q_INVOKABLE QString applyTagFixes(const QVariantList &fixes);
    Q_INVOKABLE int fixNumberedTitles();
    Q_INVOKABLE QVariantMap fileInfo(const QString &path) const;
    // Songs like this one (same artist and genre), shuffled, seed first.
    Q_INVOKABLE QVariantList smartDj(const QString &path) const;
    // Zune songs (device page maps) that aren't in the collection, matched by title + artist.
    Q_INVOKABLE QVariantList missingFrom(const QVariantList &deviceSongs) const;
    // Duplicate songs in the collection: the same song (title + artist, any
    // spelling) within 3 seconds of the same length, on the same album unless
    // acrossAlbums (then a song on its album and on a greatest-hits counts too).
    // Each group: { title, artist, keep: song, extra: [songs] }; songs carry
    // size, kbps, format and file. The copy suggested to keep is the biggest
    // file (usually the best quality), preferring ones not in "From Friends"/
    // "From Zune" folders on a tie.
    Q_INVOKABLE QVariantList findDuplicates(bool acrossAlbums = false) const;
    // Live recordings in the collection, to review and remove: songs whose title
    // says (Live), [Live], "- Live", "live at/from/in/on", Unplugged or In Concert,
    // and songs on albums named like that ("Live", "Live at …", "… Live",
    // "MTV Unplugged"). Each song map gets "why" (what gave it away).
    Q_INVOKABLE QVariantList findLive() const;
    // The same for a list of songs on the Zune (keeps the first of each).
    Q_INVOKABLE QVariantList duplicatesIn(const QVariantList &songs) const;

    // ---- Zune mirror ----
    // The first time a Zune connects, everything on it is copied here. After
    // that, songs you delete in Botched Sync come off the Zune too: each delete
    // is remembered (zune-removals.json) until the Zune is connected.
    // First-time setup (FirstRunSetup.qml): shown until it's finished once.
    // Someone who already has settings from before it existed isn't asked.
    Q_INVOKABLE bool setupDone() const;
    // A program shipped next to Botched Sync (Windows: zadig.exe for the Zune driver),
    // as a file URL, or "" if it isn't there.
    Q_INVOKABLE QString bundledTool(const QString &fileName) const;
    // Small UI settings kept between runs (QSettings "ui/<key>").
    Q_INVOKABLE QVariant setting(const QString &key, const QVariant &fallback = QVariant()) const;
    Q_INVOKABLE void setSetting(const QString &key, const QVariant &value);
    // A desktop notification (notify-send), if the system has one.
    Q_INVOKABLE void notify(const QString &title, const QString &body) const;
    // The app launcher entry (~/.local/share/applications/botched-sync.desktop).
    // launcherState: "none", "this" (it opens this copy of the app) or "other".
    // runningAppImage: the AppImage this was started from, or "".
    Q_INVOKABLE QString runningAppImage() const;
    Q_INVOKABLE QString launcherState() const;
    // Adds (or points) the entry at this app. An AppImage is copied to
    // ~/Applications first, so moving or deleting the download doesn't break it.
    // Returns "" when it worked, otherwise what went wrong.
    Q_INVOKABLE QString addToLauncher();
    Q_INVOKABLE void removeFromLauncher();
    // Every audiobook file in the collection.
    QStringList audiobookFiles() const;
    // Linux: the USB rule that lets your account use the Zune. setup.sh and the
    // .deb install it; the AppImage can't, so first-time setup offers to (asks
    // for the password through the desktop's normal prompt, pkexec).
    Q_INVOKABLE bool zuneAccessReady() const;
    Q_INVOKABLE void setUpZuneAccess();
    Q_INVOKABLE void markSetupDone(bool done = true);
    Q_INVOKABLE bool zuneSeen(const QString &zuneName) const;
    Q_INVOKABLE void markZuneSeen(const QString &zuneName);
    // The songs on the Zune that you've deleted here (and not added back since).
    Q_INVOKABLE QVariantList zuneRemovalsOn(const QVariantList &deviceSongs) const;
    // After removing: forget deletes that are no longer on the Zune.
    Q_INVOKABLE void settleZuneRemovals(const QVariantList &deviceSongs);
    Q_INVOKABLE int pendingZuneRemovals() const { return int(m_zuneRemovals.size()); }
    // Songs you deleted here (kept for good, unless the song comes back): friend
    // sync doesn't fetch or suggest them again. forgetDeleted: you asked for it again.
    Q_INVOKABLE bool wasDeleted(const QString &title, const QString &artist) const;
    // Whether this song is in your collection on any album (same title and artist,
    // whatever the spelling): friend sync doesn't fetch a second copy of it.
    bool hasSong(const QString &title, const QString &artist) const;
    Q_INVOKABLE void forgetDeleted(const QString &title, const QString &artist);
    Q_INVOKABLE double freeSpace(const QString &folder) const;   // bytes free on that drive

    // ---- album art (found online or picked by hand) ----
    Q_INVOKABLE QVariantList albumsMissingArt() const;
    // Cache file path (without extension) for an album's cover; the scanner
    // looks here too, so saved covers survive rescans.
    QString artCacheBase(const QString &artist, const QString &album) const;
    void setAlbumArt(const QString &artist, const QString &album, const QString &file, bool notify = true);
    // Writes the cover into every song file of that album (in the background).
    void embedAlbumArt(const QString &artist, const QString &album, const QByteArray &jpeg);
    void commitArtChanges();

    // ---- for Smart DJ (analyzer) ----
    QVector<QPair<QString, qint64>> trackStamps() const;   // path, modified time
    bool trackInfo(const QString &path, QString &title, QString &artist, QString &genre) const;
    Q_INVOKABLE QVariantList songsForPaths(const QStringList &paths) const;

    // ---- playlists (.m3u8 files in <music folder>/Playlists) ----
    int playlistRevision() const { return m_playlistRevision; }
    Q_INVOKABLE QStringList playlists() const;
    Q_INVOKABLE QVariantList playlistSongs(const QString &name) const;
    Q_INVOKABLE QString createPlaylist(const QString &name);   // returns the saved name, or ""
    Q_INVOKABLE bool addToPlaylist(const QString &name, const QStringList &paths);
    Q_INVOKABLE bool removeFromPlaylist(const QString &name, const QVariantList &rows);
    Q_INVOKABLE bool deletePlaylist(const QString &name);

signals:
    void bookPositionSaved(const QString &infoKey, int part, double ms, qint64 at);
    void changed();
    void zuneAccessResult(bool ok, const QString &message);
    void playlistsChanged();
    void scanningChanged();
    void progressChanged();
    void foldersChanged();
    void darkThemeChanged();
    void autoImportChanged();
    void syncChanged();
    void playModeChanged();
    void keysChanged();
    void artEmbedded(const QString &album, int written, int failed);

private:
    static ScanResult runScan(LibraryFolders folders, QHash<QString, Track> cache,
                              std::shared_ptr<std::atomic<int>> done,
                              std::shared_ptr<std::atomic<int>> total);
    void scanFinished();
    void loadCache();
    void saveCache() const;
    QString cachePath() const;
    const QVector<MediaItem> &mediaFor(const QString &kind) const;
    void saveFolder(const char *key, QString &field, const QString &path);
    void rebuildIndex();
    void loadRatings();
    void saveRatings() const;
    QVariantMap trackMap(const Track &t) const;
    QString playlistDir() const;
    QString playlistFile(const QString &name) const;
    QStringList readPlaylist(const QString &name) const;
    bool writePlaylist(const QString &name, const QStringList &paths);
    void loadVideoNames();
    void loadBookInfo();
    QVariantMap bookMap(const MediaItem &first, int parts, qint64 ms) const;
    void applyVideoNames();
    QString videoNamesPath() const;

    LibraryFolders m_folders;
    bool m_dark = false;
    bool m_autoImport = true;
    QString m_musicSync;
    int m_syncRevision = 0;
    QSet<QString> m_picks;         // "artist\x1f<name>", "album\x1f<artist>\x1f<album>", "song\x1f<path>"
    QString pickKey(const QString &kind, const QString &artist, const QString &album, const QString &path) const;
    void savePicks() const;
    mutable QSet<QString> m_identities;   // songIdentity of every song (hasSong), rebuilt when the collection changes
    mutable int m_identitiesRev = -1;
    QSet<QString> m_deleted;        // "title\x1fartist" of every song you deleted here (deleted-songs.json)
    void saveDeleted() const;
    QSet<QString> m_zuneRemovals;   // "title\x1fartist" of songs deleted here, still to come off the Zune
    void loadZuneRemovals();
    void saveZuneRemovals() const;
    bool m_shuffle = false;
    QString m_tmdbKey, m_tvdbKey;
    bool m_repeat = false;
    QVector<Track> m_tracks;
    QVector<MediaItem> m_videos, m_podcasts, m_audiobooks;
    QHash<QString, int> m_indexByPath;   // path -> m_tracks index
    QHash<QString, int> m_ratings;       // path -> 8 / 3
    QJsonObject m_bookInfo;              // infoKey -> { series, seq, asin, source, at }
    mutable QJsonObject m_bookPos;       // infoKey -> [part, ms, at]
    mutable bool m_bookPosLoaded = false;
    void loadBookPositions() const;
    QJsonObject m_videoNames;            // "tv:<key>" / "movie:<key>" -> { name, eps, at }
    QHash<QString, QString> m_posterAlias;   // "tv:<official name>" -> folder name (old posters)
    int m_revision = 0;
    int m_playlistRevision = 0;
    bool m_scanning = false;
    bool m_rescanPending = false;
    std::shared_ptr<std::atomic<int>> m_done;
    std::shared_ptr<std::atomic<int>> m_total;
    QFutureWatcher<ScanResult> m_watcher;
    QThreadPool m_embedPool;   // one thread: cover embedding, one album at a time
    QTimer m_progressTimer;
};
