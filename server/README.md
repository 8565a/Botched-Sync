# Botched Sync server

Two optional pieces run on a server:

- **The relay** (`botched_relay.py`). Copies of Botched Sync in the same friend
  group connect to it so they can share music, audiobooks and listen parties.
  You need it for anything social. Without it, Botched Sync still works as a
  Zune sync app on its own.
- **The music request bot** (`music_request_bot.py`). A Matrix bot that takes
  album and artist requests in a chat room. Optional, and only for groups
  that use Matrix.

## What the relay does and keeps

- It passes messages between the people in a group. **It never stores music**:
  a song goes straight from one person's computer to another's while both are
  online.
- If you give it a data folder (the installer uses `/var/lib/botched-relay`), it
  keeps each person's **album list** (album and artist names only) and the
  group's **request list**, so "does anyone have this album?" can be answered
  while everyone is offline.
- For artist requests it looks up a picture of the artist on MusicBrainz,
  Wikidata and Wikimedia Commons. No API keys are needed.
- It's plain Python 3.8 or newer, standard library only. Any small Linux VPS
  works (1 CPU, 512 MB to 1 GB of RAM is plenty).

## What you need

- A Linux server (Ubuntu or Debian for the installer) with ports 80 and 443 open.
- A domain or subdomain whose DNS **A record** points at the server, for
  example `sync.example.com`. The installer gets a free HTTPS certificate for it.

## Get the server files

The server pieces have their own release, **server-latest**, on the
[Releases](https://github.com/8565a/Botched-Sync/releases/tag/server-latest)
page. It's rebuilt every time something in `server/` changes, apart from the app
releases. Grab the installer straight onto the server:

```bash
wget https://github.com/8565a/Botched-Sync/releases/download/server-latest/install-relay.sh
wget https://github.com/8565a/Botched-Sync/releases/download/server-latest/matrix-music-bot.sh
```

`botched-sync-server.tar.gz` on the same release has all of it, with this README.

## Install the relay (one script)

`install-relay.sh` has the relay inside it. Copy it to the server (or download it
from server-latest as above) and run it with your domain:

```bash
scp server/install-relay.sh root@YOUR-SERVER:
ssh root@YOUR-SERVER
sudo bash install-relay.sh sync.example.com
```

It:

1. installs the relay to `/opt/botched-relay` and runs it as the
   `botched-relay` systemd service on `127.0.0.1:8765` (not open to the internet
   by itself);
2. puts it behind HTTPS (`wss://`) with whatever web server is already there.
   With Caddy it adds a site block. With nginx it adds a site and gets a Let's
   Encrypt certificate with certbot. If nothing is on port 443, it installs Caddy;
3. checks that everything answers.

To require a server password, add `BOTCHED_RELAY_PASSWORD=something` to
`/etc/botched-relay.env` and run `sudo systemctl restart botched-relay`.
Everyone joining then needs the password too.

It's safe to run again: that updates the relay and leaves your other sites
alone.

When it's done, everyone in the group uses:

- **server address:** `wss://sync.example.com`
- **group code:** one person makes it in Botched Sync (Settings → music →
  friend sync → "make a new code") and shares it with the others
- **password:** only if you set one

## Install the relay by hand

If you'd rather do it yourself:

```bash
sudo mkdir -p /opt/botched-relay /var/lib/botched-relay
sudo cp botched_relay.py /opt/botched-relay/
sudo cp botched-relay.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now botched-relay
systemctl status botched-relay          # should say "active (running)"
```

Settings go in `/etc/botched-relay.env` (read by the service):

| Setting | What it does |
| --- | --- |
| `BOTCHED_RELAY_PORT` | Port to listen on (default `8765`) |
| `BOTCHED_RELAY_HOST` | Address to listen on (default `127.0.0.1`; keep it local and put HTTPS in front) |
| `BOTCHED_RELAY_PASSWORD` | Optional: people must give this password to join |
| `BOTCHED_RELAY_MAX_GROUP` | Most people in one group (default `8`) |
| `BOTCHED_RELAY_DATA` | Folder for album lists and requests (leave it out to keep nothing) |
| `BOTCHED_RELAY_BOT_TOKEN` | Lets the Matrix request bot use the relay's local API |

Then put HTTPS in front. With Caddy (`sudo apt install caddy`), add this to
`/etc/caddy/Caddyfile` and run `sudo systemctl reload caddy`:

```
sync.example.com {
    reverse_proxy 127.0.0.1:8765
}
```

With nginx, add a server block for your domain with
`proxy_pass http://127.0.0.1:8765;`, `proxy_http_version 1.1;`,
`proxy_set_header Upgrade $http_upgrade;` and
`proxy_set_header Connection "upgrade";`, then get a certificate with
`certbot --nginx -d sync.example.com`.

**Check it:** opening `https://sync.example.com` in a browser should say the relay
is running. `journalctl -u botched-relay -f` shows who connects.

## The music request bot (optional)

The bot lives in an invite-only "Music Requests" room on your Matrix server.
People type:

- `request <album>`, `request <album> by <artist>`, or `request <artist> - <album>`
- `artist <name>` to ask for anything by an artist (the bot posts their picture)
- `+1 <number>` / `me too <number>` to back someone's request, `-1 <number>` to take it back

It checks everyone's album lists on the relay. It answers "collected" with who
has the album, or adds the album to the request list that shows on Botched
Sync's **requests** tab, and posts when someone adds it later. It also invites
everyone in the friend group who put their Matrix ID into Botched Sync.

**What you need:** the relay installed on the same machine (above), and a Synapse
Matrix server running with `docker compose` in `/opt/matrix`. For another folder,
run it with `MATRIX_DIR=/path/to/it`.

```bash
sudo bash server/matrix-music-bot.sh
```

It asks for your Matrix server address (`https://matrix.example.com`), your own
Matrix ID (`@you:example.com`, you become the room's admin) and the group code.
It then makes the `@music` account and the room, and runs the bot as the
`music-bot` service. It's safe to run again.
