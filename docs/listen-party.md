# Listen party: how the host says what's playing (and the Dec 13, 2026 fix)

This is for whoever works on the Android app (`android/.../Party.kt`). The
computer app (`app/listenparty.cpp`) and the phone app must speak exactly the same
messages, so phones and computers can share a party.

## The problem that was reported

A computer hosted a party and another computer joined. The guest didn't know
which song to play: the song info it got from the host was blank. With no
title/artist/album, there's no song key, so the guest can't find the song in
its own library or ask anyone for it, and the party fails.

## How the fix works (computer app, commit "Listen party: the host always sends what's playing")

1. **The host never sends a blank song while something is playing.**
   `ListenParty::setNowPlaying(item)` is called by the UI whenever the playing
   item changes. If the item it gets has no title (or is empty), the host now
   works the song out from the **file that's actually playing**: it looks up the
   player's current source path in the library (`FriendSync::songAt(path)`),
   which gives back `{ key, title, artist, album, path }`.
2. **Same check right before every `party-state` goes out.** In `sendState()`:
   if the key is still empty but the player has a source, it does the same
   lookup, once per source file (`m_filledFor` guards against repeating it), and
   fills in `m_now` and `m_nowKey` before sending.
3. **A song change is announced from the file that's really playing.** The UI's
   song details can arrive a moment before the player switches files, so the file
   fallback above found the song that had just ended, and guests stayed on it. The
   host now also watches the player's source (`Player::sourceChanged`): when the
   new file is a song in the collection that isn't the one being announced, it
   announces that song (`party-state` + `party-open`). On Android the same rule is
   met by sending from `onMediaItemTransition`, where the new item is already current.
4. **Starting a party sends the current song immediately.** The "host a
   listen party" button now calls `party.start()` and then
   `party.setNowPlaying(root.nowPlaying)` right away. A song that was already
   playing before the party started gets announced straight away, instead of
   after the next song change.
5. **Logging, so we can see where it breaks.** The host logs
   `listen party: sent "<title>" (playing|nothing playing) to <id|*>` on every
   `party-state`. The guest logs `listen party: host is on "<title>" by <artist>`
   for every `party-state` it accepts.

**What to do the same way on Android:**

- When hosting, **never send `party-state` or `party-open` with an empty title or
  key while a song is playing**. If the player's `MediaItem` has no metadata
  (it happens with some media sources), fill title/artist/album from the
  library entry for that file before sending.
- **The `key` must be the song key described below**, worked out from
  artist + album + title. It must **not** be a file path, a content:// URI, or
  some other ID. Right now `Party.kt` sends `item?.mediaId` as the key. That's
  only right if every `MediaItem`'s mediaId is set to the song key. Check
  where MediaItems are built (`Repo.kt` / `PlaybackService.kt`). If any are built
  with a path, URI or stream URL as the mediaId, computers can't match them.
- In `start()`, send `party-state` to `"*"` right away (Party.kt already does)
  **and** make sure the current item's metadata is filled first.
- Add the same two log lines (Logcat tag `BotchedParty` is fine).

## The song key (must match exactly on both sides)

```
norm(s)  = lowercase(s), every run of characters that aren't letters or digits
           (Unicode \p{L} \p{N}) replaced by ONE space, then trimmed, and inner
           whitespace collapsed to single spaces
key      = first 20 hex characters (lowercase) of
           SHA-1( UTF-8( norm(artist) + "\u001F" + norm(album) + "\u001F" + norm(title) ) )
```

- `artist` is the **song artist** (not the album artist).
- Examples of what `norm` does: `"AC/DC"` → `"ac dc"`; `"  The  Beatles "` → `"the beatles"`.
- C++ reference: `songKey()` in `app/friendsync.cpp`. The friend-sync song index
  uses the same key, so a guest finds the song with `localPath(key)`.

## All listen party messages

They go through the relay as JSON text messages. The sender adds `"to"`: a peer
id or `"*"` for everyone in the group. The relay removes `to` and adds `"from"`:
the sender's id.

| Message | From → to | Fields | When |
| --- | --- | --- | --- |
| `party-open` | host → `*` | `name`, `title`, `artist` | on start, every 20 s, and on every song change (it fills the "parties" list) |
| `party-close` | host → `*` | none | host ends the party |
| `party-join` | guest → host | none | guest joins |
| `party-leave` | guest → host | none | guest leaves |
| `party-members` | host → `*` | `host`, `names` [strings] | someone joins or leaves |
| `party-state` | host → guest or `*` | `host`, `seq` (counts up), `key`, `title`, `artist`, `album`, `durMs`, `posMs`, `playing` (bool) | to a guest when it joins; to `*` on song change, play/pause, a jump, and every 4 s while anyone is listening |
| `party-want` | guest → host or anyone | `k` (song key) | guest doesn't have the song |
| `party-file` | sender → guest | `k`, `size` (bytes), `ext` (like `mp3`), `img` (base64 JPEG cover, optional, under 400 KB) | starts a transfer |
| `party-chunk` | sender → guest | `k`, `d` (base64 of 96 KB raw) | the file, in order |
| `party-end` | sender → guest | `k`, `sha256` (hex of the whole file) | transfer done; guest checks size and hash |
| `party-nope` | sender → guest | `k` | sender doesn't have it |

### Guest rules (what the computer app does)

- Ignore a `party-state` whose `seq` is lower than the last one **for the same key**,
  because it arrived late.
- Expected position = `posMs` + time since the message arrived + about 100 ms if
  `playing`. Re-seek when more than 2000 ms off.
- Empty `key` means "nothing playing yet". Pause and show that.
- To find the song, try in this order: (1) own library by key, (2) the party
  cache, (3) send `party-want` to friends whose song list has the key (they reply
  with the file or `party-nope`), with a 15-second wait per source before trying
  the next, (4) finally the host.
- The host answers `party-want` from its guests even for songs that aren't in
  its friend-sync index, for example a podcast episode. It keeps recent
  key → path pairs (`m_pathByKey`) for exactly that.

## How to check it works

Run the computer app from a terminal (`~/zune/zunesync/build/zunesync`). The host
should print `listen party: sent "Song" (playing) to *` about every 4 seconds,
and the guest should print `listen party: host is on "Song" by Artist`. If the
host prints `sent "" (nothing playing)` while music plays, the song info still
isn't reaching the party code.
