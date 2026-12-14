/*
 * zunecheck — step one of zunesync.
 *
 * Read-only connection test: connects to a Zune through libzune, reports
 * the device details, and lists what is on it. It never writes to the
 * device, so it is safe to run on a Zune that holds your only copy of
 * something.
 *
 * Usage:
 *   ./zunecheck          summary plus the first 25 songs
 *   ./zunecheck --all    summary plus every song
 *
 * License: GPL-3.0-or-later (links libzune, which is GPL-3.0-or-later).
 */

#include "zune.h"

#include <stdio.h>
#include <string.h>

#define PREVIEW_SONGS 25

static const char *family_name(ZuneDeviceFamily family)
{
    switch (family) {
    case ZUNE_FAMILY_KEEL:     return "1st gen (Zune 30)";
    case ZUNE_FAMILY_SCORPIUS: return "2nd gen flash (Zune 4/8/16)";
    case ZUNE_FAMILY_DRACO:    return "2nd gen hard drive (Zune 80/120)";
    case ZUNE_FAMILY_PAVO:     return "Zune HD";
    default:                   return "unknown";
    }
}

static double to_gb(uint64_t bytes)
{
    return (double)bytes / (1000.0 * 1000.0 * 1000.0);
}

static const char *or_blank(const char *s, const char *fallback)
{
    return (s && *s) ? s : fallback;
}

static void list_songs(const ZuneDBLibrary *lib, int show_all)
{
    int shown = lib->track_count;
    if (!show_all && shown > PREVIEW_SONGS)
        shown = PREVIEW_SONGS;

    printf("\nsongs (%d of %d)\n", shown, lib->track_count);
    for (int i = 0; i < shown; i++) {
        const ZuneTrack *t = &lib->tracks[i];
        unsigned secs = t->duration_ms / 1000;
        printf("  %-40.40s  %-25.25s  %-25.25s  %u:%02u\n",
               or_blank(t->title, "(no title)"),
               or_blank(t->artist, "Unknown Artist"),
               or_blank(t->album, "Unknown Album"),
               secs / 60, secs % 60);
    }
    if (shown < lib->track_count)
        printf("  ... run with --all to see every song\n");
}

static void report_spoken_media(ZuneDeviceHandle dev)
{
    ZunePodcastSeries *series = NULL;
    int series_count = 0;
    if (zune_get_podcast_series(dev, &series, &series_count) == 0) {
        printf("  podcast shows:   %d\n", series_count);
        for (int i = 0; i < series_count; i++)
            printf("    %s\n", or_blank(series[i].name, "(untitled show)"));
        zune_free_podcast_series(series, series_count);
    } else {
        printf("  podcast shows:   could not read (%s)\n",
               or_blank(zune_get_error(), "no details"));
    }

    ZuneAudiobookPart *parts = NULL;
    int part_count = 0;
    if (zune_get_audiobook_parts(dev, &parts, &part_count) == 0) {
        printf("  audiobook parts: %d\n", part_count);
        zune_free_audiobook_parts(parts, part_count);
    } else {
        printf("  audiobook parts: could not read (%s)\n",
               or_blank(zune_get_error(), "no details"));
    }
}

int main(int argc, char **argv)
{
    int show_all = (argc > 1 && strcmp(argv[1], "--all") == 0);

    printf("zunecheck - libzune %s\n", zune_dossier());
    printf("looking for a Zune...\n");

    ZuneDeviceHandle dev = zune_breach();
    if (!dev) {
        fprintf(stderr,
                "\nno Zune found: %s\n"
                "check that it is plugged in, that the udev rules are installed\n"
                "(see README), and that nothing else is using it.\n",
                or_blank(zune_get_error(), "unknown error"));
        return 1;
    }

    printf("\nconnected\n");
    printf("  name:     %s\n", or_blank(zune_get_name(dev), "Zune"));
    printf("  model:    %s\n", or_blank(zune_get_model(dev), "unknown"));
    printf("  family:   %s\n", family_name(zune_get_family(dev)));
    printf("  battery:  %u%%\n", (unsigned)zune_get_battery(dev));
    zune_refresh_storage(dev); /* falls back to the connect-time snapshot */
    printf("  storage:  %.1f GB free of %.1f GB\n",
           to_gb(zune_get_headroom(dev)), to_gb(zune_get_capacity(dev)));

    /* Reading the media database needs a working MTPZ sign-in, so a
     * successful read here is also the authentication test. */
    ZuneDBLibrary *lib = NULL;
    if (zune_infiltrate(dev, &lib) != 0 || !lib) {
        uint16_t code = zune_autopsy(dev);
        fprintf(stderr,
                "\nconnected, but could not read the library: %s (%s)\n"
                "this usually means the MTPZ sign-in failed. check that\n"
                "~/.mtpz-data exists and has its five lines (see README).\n",
                or_blank(zune_get_error(), "no details"),
                zune_autopsy_name(code));
        zune_sever(dev);
        zune_go_dark();
        return 2;
    }

    printf("\nsigned in and read the library in %u ms\n", (unsigned)lib->scan_ms);
    printf("  songs:           %d\n", lib->track_count);
    printf("  albums:          %d\n", lib->album_count);
    printf("  artists:         %d\n", lib->artist_count);
    printf("  playlists:       %d\n", lib->playlist_count);
    printf("  videos:          %d\n", lib->video_count);
    printf("  photos:          %d\n", lib->photo_count);
    report_spoken_media(dev);

    list_songs(lib, show_all);

    zune_free_scan(lib);
    zune_sever(dev);
    zune_go_dark();
    printf("\nall good. disconnected.\n");
    return 0;
}
