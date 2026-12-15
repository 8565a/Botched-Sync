/* Botched Sync (Android testing build) — Zune syncing over the phone's USB port.
 *
 * The Kotlin side (ZuneNative.kt) gets permission for the Zune from Android's
 * UsbManager, opens it and hands the file descriptor here. libusb wraps that
 * descriptor (Android apps can't search the USB bus themselves) and libzune does
 * the rest, exactly as on the computer. Answers go back as JSON text.
 *
 * Calls block: Kotlin runs them on a background thread, one at a time.
 * License: GPL-3.0-or-later */
#include <jni.h>
#include <libusb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "zune.h"

#ifndef ZUNE_JNI_CLASS
#define ZUNE_JNI_CLASS "app/botchedsync/ZuneNative"
#endif

/* The Zune's descriptor from Android (usb_android.c opens it). */
int botched_android_usb_fd = -1;

static ZuneDeviceHandle g_dev;

/* ---- tiny JSON writer ---- */

typedef struct { char *s; size_t len, cap; } buf_t;

static void put(buf_t *b, const char *t, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (b->len + n + 1 > cap) cap *= 2;
        char *s = realloc(b->s, cap);
        if (!s) return;
        b->s = s;
        b->cap = cap;
    }
    memcpy(b->s + b->len, t, n);
    b->len += n;
    b->s[b->len] = 0;
}
static void puts_(buf_t *b, const char *t) { put(b, t, strlen(t)); }
static void putf(buf_t *b, const char *fmt, long long v)
{
    char tmp[48];
    snprintf(tmp, sizeof tmp, fmt, v);
    puts_(b, tmp);
}
static void putstr(buf_t *b, const char *t)   /* a JSON string (UTF-8 passes through) */
{
    puts_(b, "\"");
    for (const unsigned char *p = (const unsigned char *)(t ? t : ""); *p; p++) {
        char e[8];
        if (*p == '"' || *p == '\\') { e[0] = '\\'; e[1] = (char)*p; put(b, e, 2); }
        else if (*p < 0x20) { snprintf(e, sizeof e, "\\u%04x", *p); puts_(b, e); }
        else put(b, (const char *)p, 1);
    }
    puts_(b, "\"");
}
static jstring done(JNIEnv *env, buf_t *b)
{
    jstring r = (*env)->NewStringUTF(env, b->s ? b->s : "");
    free(b->s);
    return r;
}
static const char *err(void)
{
    const char *e = zune_get_error();
    return e && *e ? e : "unknown problem";
}

/* ---- calls ---- */

static void j_init(JNIEnv *env, jclass cls, jstring home)
{
    (void)cls;
    const char *h = (*env)->GetStringUTFChars(env, home, NULL);
    setenv("HOME", h, 1);   /* libzune reads the Zune login keys from $HOME/.mtpz-data */
    (*env)->ReleaseStringUTFChars(env, home, h);
    /* Android apps can't scan the USB bus: libusb only uses descriptors it's given. */
    libusb_set_option(NULL, LIBUSB_OPTION_NO_DEVICE_DISCOVERY);
}

static jstring j_connect(JNIEnv *env, jclass cls, jint fd)
{
    (void)cls;
    buf_t b = {0};
    if (g_dev) { zune_sever(g_dev); g_dev = NULL; }
    botched_android_usb_fd = fd;
    g_dev = zune_breach();
    if (!g_dev) {
        puts_(&b, "{\"ok\":false,\"error\":");
        putstr(&b, err());
        puts_(&b, "}");
        return done(env, &b);
    }
    zune_refresh_storage(g_dev);
    puts_(&b, "{\"ok\":true,\"name\":");
    putstr(&b, zune_get_name(g_dev));
    puts_(&b, ",\"model\":");
    putstr(&b, zune_get_model(g_dev));
    puts_(&b, ",\"capacity\":");
    putf(&b, "%lld", (long long)zune_get_capacity(g_dev));
    puts_(&b, ",\"free\":");
    putf(&b, "%lld", (long long)zune_get_headroom(g_dev));
    puts_(&b, ",\"battery\":");
    putf(&b, "%lld", (long long)zune_get_battery(g_dev));
    puts_(&b, "}");
    return done(env, &b);
}

static void j_disconnect(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    if (g_dev) { zune_sever(g_dev); g_dev = NULL; }
    botched_android_usb_fd = -1;
}

static jstring j_tracks(JNIEnv *env, jclass cls)
{
    (void)cls;
    buf_t b = {0};
    int count = 0;
    ZuneTrack *t = g_dev ? zune_get_tracks(g_dev, &count) : NULL;
    puts_(&b, "[");
    for (int i = 0; i < count; i++) {
        if (i) puts_(&b, ",");
        puts_(&b, "{\"id\":"); putf(&b, "%lld", (long long)t[i].item_id);
        puts_(&b, ",\"title\":"); putstr(&b, t[i].title);
        puts_(&b, ",\"artist\":"); putstr(&b, t[i].artist);
        puts_(&b, ",\"album\":"); putstr(&b, t[i].album);
        puts_(&b, ",\"genre\":"); putstr(&b, t[i].genre);
        puts_(&b, ",\"trackNo\":"); putf(&b, "%lld", (long long)t[i].tracknumber);
        puts_(&b, ",\"durationMs\":"); putf(&b, "%lld", (long long)t[i].duration_ms);
        puts_(&b, ",\"size\":"); putf(&b, "%lld", (long long)t[i].filesize);
        puts_(&b, "}");
    }
    puts_(&b, "]");
    if (t) zune_free_tracks(t, count);
    return done(env, &b);
}

/* Returns the new song's id, or -1 (lastError says why). */
static jlong j_send(JNIEnv *env, jclass cls, jstring jpath, jstring jtitle, jstring jartist,
                    jstring jalbum, jstring jgenre, jint trackNo, jint durationMs)
{
    (void)cls;
    if (!g_dev) return -1;
    const char *path = (*env)->GetStringUTFChars(env, jpath, NULL);
    const char *title = (*env)->GetStringUTFChars(env, jtitle, NULL);
    const char *artist = (*env)->GetStringUTFChars(env, jartist, NULL);
    const char *album = (*env)->GetStringUTFChars(env, jalbum, NULL);
    const char *genre = (*env)->GetStringUTFChars(env, jgenre, NULL);
    uint32_t id = 0;
    int rc = zune_smuggle_track_ex(g_dev, path, title, artist, album, genre,
                                   (uint16_t)trackNo, (uint32_t)durationMs, NULL, NULL, &id);
    (*env)->ReleaseStringUTFChars(env, jpath, path);
    (*env)->ReleaseStringUTFChars(env, jtitle, title);
    (*env)->ReleaseStringUTFChars(env, jartist, artist);
    (*env)->ReleaseStringUTFChars(env, jalbum, album);
    (*env)->ReleaseStringUTFChars(env, jgenre, genre);
    return rc == 0 && id ? (jlong)id : -1;
}

/* Put songs into their albums (the Zune shows "Unknown Album" otherwise): an album the
 * Zune already has gets the new songs added, otherwise it's made. */
static jint j_link_album(JNIEnv *env, jclass cls, jstring jname, jstring jartist, jstring jgenre, jintArray jids)
{
    (void)cls;
    if (!g_dev) return -1;
    const char *name = (*env)->GetStringUTFChars(env, jname, NULL);
    const char *artist = (*env)->GetStringUTFChars(env, jartist, NULL);
    const char *genre = (*env)->GetStringUTFChars(env, jgenre, NULL);
    jsize n = (*env)->GetArrayLength(env, jids);
    jint *ids = (*env)->GetIntArrayElements(env, jids, NULL);
    int result = -1;

    ZuneAlbumObject *have = NULL;
    int count = 0;
    if (zune_get_albums_checked(g_dev, &have, &count) == 0) {
        for (int i = 0; i < count && result < 0; i++) {
            if (!have[i].name || strcasecmp(have[i].name, name) != 0) continue;
            if (have[i].artist && *have[i].artist && strcasecmp(have[i].artist, artist) != 0) continue;
            uint32_t *all = malloc(sizeof(uint32_t) * (have[i].track_count + (size_t)n));
            if (!all) break;
            int total = 0;
            for (uint32_t k = 0; k < have[i].track_count; k++) all[total++] = have[i].track_ids[k];
            for (jsize k = 0; k < n; k++) {
                int dup = 0;
                for (int q = 0; q < total; q++) if (all[q] == (uint32_t)ids[k]) { dup = 1; break; }
                if (!dup) all[total++] = (uint32_t)ids[k];
            }
            if (zune_rewire_album(g_dev, have[i].album_id, have[i].name, artist, all, total) == 0)
                result = (int)have[i].album_id;
            free(all);
        }
        zune_free_albums(have, count);
    }
    if (result < 0 && n > 0) {
        uint32_t *list = malloc(sizeof(uint32_t) * (size_t)n);
        if (list) {
            for (jsize k = 0; k < n; k++) list[k] = (uint32_t)ids[k];
            uint32_t made = zune_forge_album(g_dev, name, artist, genre, list, (int)n);
            if (made) result = (int)made;
            free(list);
        }
    }
    (*env)->ReleaseIntArrayElements(env, jids, ids, JNI_ABORT);
    (*env)->ReleaseStringUTFChars(env, jname, name);
    (*env)->ReleaseStringUTFChars(env, jartist, artist);
    (*env)->ReleaseStringUTFChars(env, jgenre, genre);
    return result;
}

static jint j_remove(JNIEnv *env, jclass cls, jlong id)
{
    (void)env; (void)cls;
    return g_dev ? zune_purge_track(g_dev, (uint32_t)id) : -1;
}

static jint j_finish(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return g_dev ? zune_finalize(g_dev) : -1;
}

static void j_abort(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    if (g_dev) zune_abort(g_dev);
}

static jstring j_last_error(JNIEnv *env, jclass cls)
{
    (void)cls;
    return (*env)->NewStringUTF(env, err());
}

static const JNINativeMethod kMethods[] = {
    {"init", "(Ljava/lang/String;)V", (void *)j_init},
    {"connect", "(I)Ljava/lang/String;", (void *)j_connect},
    {"disconnect", "()V", (void *)j_disconnect},
    {"tracks", "()Ljava/lang/String;", (void *)j_tracks},
    {"send", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;II)J", (void *)j_send},
    {"linkAlbum", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;[I)I", (void *)j_link_album},
    {"remove", "(J)I", (void *)j_remove},
    {"finish", "()I", (void *)j_finish},
    {"abort", "()V", (void *)j_abort},
    {"lastError", "()Ljava/lang/String;", (void *)j_last_error},
};

JNIEXPORT jint JNI_OnLoad(JavaVM *vm, void *reserved)
{
    (void)reserved;
    JNIEnv *env;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) return -1;
    jclass cls = (*env)->FindClass(env, ZUNE_JNI_CLASS);
    if (!cls) return -1;
    if ((*env)->RegisterNatives(env, cls, kMethods, sizeof kMethods / sizeof kMethods[0]) != 0) return -1;
    return JNI_VERSION_1_6;
}
