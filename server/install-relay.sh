#!/usr/bin/env bash
# Botched Sync relay installer: friend music sync server.
#
# Run on the server (Ubuntu/Debian) as root:
#   sudo bash install-relay.sh sync.example.com     # the name that points at this server
#
# What it does:
#   1. installs the relay (Python 3 only, nothing else) to /opt/botched-relay
#   2. runs it as a systemd service on 127.0.0.1:8765 (not open to the internet)
#   3. puts it behind HTTPS (wss://) with whatever web server is already there:
#      Caddy -> adds a site block; nginx -> adds a site + Let's Encrypt via certbot;
#      nothing on port 443 -> installs Caddy
#   4. checks it all works
# Safe to run again: it updates the relay and leaves existing web sites alone.
# License: GPL-3.0-or-later
set -euo pipefail

DOMAIN="${1:-}"
if [ -z "$DOMAIN" ]; then
    echo "Usage: sudo bash install-relay.sh sync.example.com" >&2
    echo "  (a domain name whose DNS A record points at this server)" >&2
    exit 1
fi
PORT=8765
APP_DIR=/opt/botched-relay
ENV_FILE=/etc/botched-relay.env

say()  { printf '\n\033[1;35m==> %s\033[0m\n' "$*"; }
warn() { printf '\033[1;33m!! %s\033[0m\n' "$*"; }
die()  { printf '\033[1;31mxx %s\033[0m\n' "$*" >&2; exit 1; }

[ "$(id -u)" -eq 0 ] || die "Run it with sudo: sudo bash $0 $DOMAIN"
command -v apt-get >/dev/null || die "This installer is for Ubuntu or Debian (apt)."

# ---- 1. DNS check ----------------------------------------------------------
say "Checking that $DOMAIN points at this server"
MY_IP="$(curl -4 -fsS --max-time 8 https://api.ipify.org 2>/dev/null || true)"
DNS_IP="$(getent ahostsv4 "$DOMAIN" 2>/dev/null | awk 'NR==1{print $1}' || true)"
if [ -z "$DNS_IP" ]; then
    SHOW_IP="${MY_IP:-the IP of this server}"
    warn "$DOMAIN doesn't resolve yet. Add an A record:  $DOMAIN -> $SHOW_IP"
    warn "HTTPS can't be set up until it does. The relay itself still gets installed."
elif [ -n "$MY_IP" ] && [ "$DNS_IP" != "$MY_IP" ]; then
    warn "$DOMAIN points at $DNS_IP, but this server is $MY_IP. Fix the A record first for HTTPS."
else
    echo "ok: $DOMAIN -> $DNS_IP"
fi

# ---- 2. the relay ----------------------------------------------------------
say "Installing the relay to $APP_DIR"
command -v python3 >/dev/null || { apt-get update -q; apt-get install -y -q python3; }
python3 -c 'import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)' || die "Python 3.8 or newer is needed."
mkdir -p "$APP_DIR"
cat > "$APP_DIR/botched_relay.py" <<'BOTCHED_RELAY_PY'
#!/usr/bin/env python3
# Botched Sync relay: lets copies of Botched Sync in the same friend group find
# each other and pass music back and forth, without anyone opening ports.
#
# It only passes messages through. Nothing is stored on the server: songs go
# from one person's computer to another's while both are online.
#
# Plain Python 3 (3.8+), standard library only. Run it behind Caddy or nginx
# for HTTPS (wss://). See server/README.md.
#
#   BOTCHED_RELAY_PORT      port to listen on (default 8765, localhost only)
#   BOTCHED_RELAY_HOST      address to listen on (default 127.0.0.1)
#   BOTCHED_RELAY_PASSWORD  optional: copies must send this to get in
#   BOTCHED_RELAY_MAX_GROUP optional: most people in one group (default 8)
#   BOTCHED_RELAY_DATA      folder for album lists + requests (default: none kept)
#   BOTCHED_RELAY_BOT_TOKEN lets the Matrix request bot use /api (local use)
#
# Album requests: each copy of the app sends the list of its albums (names
# only, no music). The relay keeps those lists and a request list per group,
# so "do we have this album?" can be answered even when everyone is offline,
# by the app or by the Matrix bot (server/music_request_bot.py).
# People can +1 a request ("plus": names); the most +1s go to the top.
# Artist requests ("artist Taylor Swift", kind "artist") are found when anyone
# has any album by them; the relay looks up a picture of the artist once
# (MusicBrainz -> Wikidata -> Wikimedia Commons, no keys) and keeps its link.
#
# License: GPL-3.0-or-later
import asyncio
import base64
import difflib
import hashlib
import json
import logging
import os
import re
import struct
import time
import urllib.parse
import urllib.request
from urllib.parse import urlsplit

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
MAX_FRAME = 4 * 1024 * 1024          # one message; song chunks are 256 KB
ID_LEN = 36                          # peer ids are UUID strings
PROTOCOL = 1

log = logging.getLogger("relay")


class Closed(Exception):
    pass


class Peer:
    def __init__(self, reader, writer):
        self.reader = reader
        self.writer = writer
        self.id = ""
        self.name = ""
        self.group = ""
        self.lock = asyncio.Lock()
        self.sent = 0

    # ---- websocket framing (RFC 6455) ----
    async def read_message(self):
        """Returns (opcode, payload) for a whole message; handles ping/close."""
        parts, first_op = [], None
        while True:
            head = await self.reader.readexactly(2)
            fin, op = head[0] & 0x80, head[0] & 0x0F
            masked, ln = head[1] & 0x80, head[1] & 0x7F
            if ln == 126:
                ln = struct.unpack("!H", await self.reader.readexactly(2))[0]
            elif ln == 127:
                ln = struct.unpack("!Q", await self.reader.readexactly(8))[0]
            if ln > MAX_FRAME:
                raise Closed("frame too big")
            if not masked:
                raise Closed("client frames must be masked")
            mask = await self.reader.readexactly(4)
            raw = await self.reader.readexactly(ln)
            # unmask fast (one big XOR instead of a Python loop per byte)
            data = (int.from_bytes(raw, "big") ^ int.from_bytes((mask * (ln // 4 + 1))[:ln], "big")).to_bytes(ln, "big") if ln else b""
            if op == 0x8:
                raise Closed("closed by peer")
            if op == 0x9:                       # ping -> pong
                await self.send_frame(0xA, data)
                continue
            if op == 0xA:
                continue
            if op != 0x0:
                first_op = op
                parts = []
            parts.append(data)
            if sum(len(p) for p in parts) > MAX_FRAME:
                raise Closed("message too big")
            if fin:
                return first_op, b"".join(parts)

    async def send_frame(self, op, payload):
        n = len(payload)
        if n < 126:
            head = struct.pack("!BB", 0x80 | op, n)
        elif n < 65536:
            head = struct.pack("!BBH", 0x80 | op, 126, n)
        else:
            head = struct.pack("!BBQ", 0x80 | op, 127, n)
        async with self.lock:
            self.writer.write(head + payload)
            await self.writer.drain()           # backpressure: a slow receiver slows the sender
        self.sent += n

    async def send_json(self, obj):
        await self.send_frame(0x1, json.dumps(obj, separators=(",", ":")).encode())


# ---- album lists and requests -------------------------------------------

def norm(s):
    return " ".join(re.sub(r"[^\w]+", " ", str(s).lower()).split())


def compact(s):
    return norm(s).replace(" ", "")   # "AC/DC" and "ACDC" both -> "acdc"


def parse_query(text):
    """'Album by Artist', 'Artist - Album', 'Album - Artist' or just 'Album'
    -> (artist, album, either_way). either_way: a dash, so the two could be swapped."""
    t = str(text).strip().strip("\"'\u201c\u201d")
    m = re.match(r"(?i)^(.+?)\s+by\s+(.+)$", t)
    if m:
        return m.group(2).strip(), m.group(1).strip(), False
    for sep in (" - ", " \u2013 ", " \u2014 "):
        if sep in t:
            a, b = t.split(sep, 1)
            return a.strip(), b.strip(), True
    return "", t, False


def artist_query(text):
    """'artist Taylor Swift', 'anything by Taylor Swift', 'artist: X' -> the name; else None."""
    m = re.match(r"(?is)^\s*(?:the\s+)?(?:artist|band|group|singer|anything by|everything by|all of|stuff by|discography of)"
                 r"\s*:?\s+(.+?)\s*$", str(text).strip().strip("\"'\u201c\u201d"))
    return m.group(1).strip().strip("\"'\u201c\u201d") if m else None


def artist_key(s):
    c = compact(s)
    return c[3:] if c.startswith("the") and len(c) > 5 else c   # "The Beatles" = "Beatles"


def artist_picture(name):
    """A picture of the artist: MusicBrainz finds them, Wikidata names their photo,
    Wikimedia Commons serves it. Returns (url, mbid) or ("", "")."""
    ua = {"User-Agent": "BotchedSyncRelay/1.0 (self-hosted; https://github.com/8565a/Botched-Sync)", "Accept": "application/json"}

    def get(url):
        with urllib.request.urlopen(urllib.request.Request(url, headers=ua), timeout=10) as r:
            return json.loads(r.read().decode("utf-8"))
    try:
        q = urllib.parse.quote('artist:"%s"' % name.replace('"', ''))
        found = get("https://musicbrainz.org/ws/2/artist/?fmt=json&limit=3&query=" + q).get("artists", [])
        found = [a for a in found if int(a.get("score", 0)) >= 90]
        if not found:
            return "", ""
        mbid = found[0]["id"]
        time.sleep(1.1)   # MusicBrainz asks for one request a second
        rels = get("https://musicbrainz.org/ws/2/artist/%s?fmt=json&inc=url-rels" % mbid).get("relations", [])
        wd = [r["url"]["resource"] for r in rels if r.get("type") == "wikidata" and r.get("url")]
        if not wd:
            return "", mbid
        qid = wd[0].rstrip("/").rsplit("/", 1)[-1]
        ent = get("https://www.wikidata.org/wiki/Special:EntityData/%s.json" % qid)["entities"]
        claims = next(iter(ent.values())).get("claims", {})
        p18 = claims.get("P18") or []
        if not p18:
            return "", mbid
        fname = p18[0]["mainsnak"]["datavalue"]["value"].replace(" ", "_")
        return "https://commons.wikimedia.org/wiki/Special:FilePath/%s?width=400" % urllib.parse.quote(fname), mbid
    except Exception as e:   # no picture is fine
        log.info("no picture for %s: %s", name, e)
        return "", ""


def similar(a, b, cutoff):
    return a == b or difflib.SequenceMatcher(None, a, b).ratio() >= cutoff


class Store:
    """Per group: everyone's album lists and the request list, kept in JSON files."""

    def __init__(self, folder):
        self.folder = folder
        self.cache = {}
        if folder:
            os.makedirs(folder, exist_ok=True)

    def key(self, group):
        return hashlib.sha256(group.encode()).hexdigest()[:24]   # the code itself isn't stored

    def get(self, group):
        k = self.key(group)
        if k not in self.cache:
            data = {"catalog": {}, "requests": [], "next": 1, "events": [], "seq": 0}
            path = os.path.join(self.folder, k + ".json") if self.folder else ""
            if path and os.path.exists(path):
                try:
                    with open(path) as f:
                        data.update(json.load(f))
                except (OSError, ValueError):
                    log.warning("couldn't read %s, starting fresh", path)
            self.cache[k] = data
        return self.cache[k]

    def save(self, group):
        if not self.folder:
            return
        k = self.key(group)
        path = os.path.join(self.folder, k + ".json")
        with open(path + ".tmp", "w") as f:
            json.dump(self.cache[k], f, separators=(",", ":"))
        os.replace(path + ".tmp", path)

    # --- matching ---
    @classmethod
    def find_for(cls, data, r):
        if r.get("kind") == "artist":
            return cls.find_artist(data, r["artist"])
        return cls.find_any(data, r["artist"], r["album"], r.get("either"))

    @staticmethod
    def find_artist(data, artist):
        """Every album anyone has by this artist."""
        q = artist_key(artist)
        if not q:
            return []
        found = {}
        for c in data["catalog"].values():
            for entry in c.get("albums", []):
                a, al, n = (entry + ["", "", 0])[:3]
                k = artist_key(a)
                if not k or not (k == q or similar(k, q, 0.9)):
                    continue
                m = found.setdefault(k + "|" + compact(al), {"artist": a, "album": al, "songs": 0, "owners": [],
                                                             "exact": k == q})
                m["songs"] = max(m["songs"], int(n or 0))
                if c.get("name") and c["name"] not in m["owners"]:
                    m["owners"].append(c["name"])
        return sorted(found.values(), key=lambda m: (not m["exact"], m["album"].lower()))

    @classmethod
    def find_any(cls, data, artist, album, either):
        found = cls.find(data, artist, album)
        if not found and either:
            found = cls.find(data, album, artist)
        return found

    @staticmethod
    def find(data, artist, album):
        qa, qr = compact(album), compact(artist)
        if not qa:
            return []
        found = {}
        for c in data["catalog"].values():
            for entry in c.get("albums", []):
                a, al, n = (entry + ["", "", 0])[:3]
                na, nr = compact(al), compact(a)
                if not na:
                    continue
                album_ok = na == qa or (len(qa) >= 4 and (qa in na or na in qa)) or similar(na, qa, 0.88)
                artist_ok = not qr or nr == qr or (len(qr) >= 3 and (qr in nr or nr in qr)) or similar(nr, qr, 0.85)
                if album_ok and artist_ok:
                    m = found.setdefault(nr + "|" + na, {"artist": a, "album": al, "songs": 0, "owners": [],
                                                          "exact": na == qa})
                    m["songs"] = max(m["songs"], int(n or 0))
                    if c.get("name") and c["name"] not in m["owners"]:
                        m["owners"].append(c["name"])
        return sorted(found.values(), key=lambda m: (not m["exact"], m["artist"].lower(), m["album"].lower()))

    def active(self, data):
        week = time.time() - 7 * 86400   # found ones stay on the list for a week
        items = [r for r in data["requests"] if r["status"] == "open"
                 or (r["status"] == "found" and r.get("foundAt", 0) > week)]
        # Wanted ones first, most +1s at the top (oldest first on a tie);
        # then this week's collected ones, newest first.
        return sorted(items, key=lambda r: (0, -len(r.get("plus", [])), r["at"]) if r["status"] == "open"
                      else (1, -r.get("foundAt", 0), 0))

    @staticmethod
    def person(data, by, matrix=""):
        """The friend-sync name of a Matrix user (so the bot and the app agree), else what they're called."""
        matrix = str(matrix or "").strip().lower()
        if matrix:
            for c in data["catalog"].values():
                if c.get("matrix", "").lower() == matrix and c.get("name"):
                    return c["name"]
        return str(by or "someone").strip()[:80] or "someone"

    @staticmethod
    def same_person(a, b):
        return str(a).strip().casefold() == str(b).strip().casefold()

    def plus_one(self, group, rid, by, on=True):
        """+1 (or take back a +1) on an open request. Returns {result, request}."""
        data = self.get(group)
        for r in data["requests"]:
            if r["id"] != rid or r["status"] != "open":
                continue
            if self.same_person(by, r["by"]):
                return {"result": "own", "request": r}
            plus = r.setdefault("plus", [])
            had = any(self.same_person(by, p) for p in plus)
            if on and not had:
                plus.append(str(by)[:80])
            elif not on and had:
                r["plus"] = [p for p in plus if not self.same_person(by, p)]
            else:
                return {"result": "unchanged", "request": r}
            self.save(group)
            return {"result": "added" if on else "removed", "request": r}
        return {"result": "none"}

    # --- changes (each returns what to tell people) ---
    def add_request(self, group, text, by, picture=("", "")):
        data = self.get(group)
        who = artist_query(text)
        if who is not None:
            artist, album, either, kind = who, "", False, "artist"
        else:
            (artist, album, either), kind = parse_query(text), "album"
        if not norm(album) and not (kind == "artist" and norm(artist)):
            return {"result": "empty"}
        probe = {"kind": kind, "artist": artist, "album": album, "either": either}
        matches = self.find_for(data, probe)
        if matches:
            return {"result": "collected", "kind": kind, "artist": artist, "album": album, "matches": matches[:8]}
        mine = {compact(artist), compact(album)}
        for r in data["requests"]:
            if r["status"] != "open" or r.get("kind", "album") != kind:
                continue
            if kind == "artist":
                same = artist_key(r["artist"]) == artist_key(artist)
            elif either or r.get("either"):
                same = {compact(r["artist"]), compact(r["album"])} == mine
            else:
                same = compact(r["album"]) == compact(album) and compact(r["artist"]) == compact(artist)
            if same:
                # Asking for something already on the list counts as a +1.
                res = self.plus_one(group, r["id"], by, True)
                return {"result": "already", "request": r, "plussed": res["result"] == "added"}
        r = {"id": data["next"], "kind": kind, "artist": artist, "album": album, "by": str(by)[:80],
             "at": int(time.time()), "status": "open", "either": either,
             "text": str(text).strip()[:200]}
        if kind == "artist" and picture[0]:
            r["picture"], r["mbid"] = picture
        data["next"] += 1
        data["requests"].append(r)
        self.save(group)
        return {"result": "requested", "request": r}

    def close(self, group, rid, by):
        data = self.get(group)
        for r in data["requests"]:
            if r["id"] == rid and r["status"] != "closed":
                r["status"] = "closed"
                r["closedBy"] = str(by)[:80]
                self.save(group)
                return r
        return None

    def set_catalog(self, group, pid, name, albums, matrix=""):
        """Store someone's album list; returns requests this just found."""
        data = self.get(group)
        matrix = str(matrix or "").strip()
        if not re.match(r"^@[a-z0-9._=\-/+]+:[a-zA-Z0-9.\-]+(:\d+)?$", matrix):
            matrix = ""
        clean = []
        for e in albums[:100000]:
            if isinstance(e, list) and len(e) >= 2:
                clean.append([str(e[0])[:200], str(e[1])[:200], int(e[2]) if len(e) > 2 and str(e[2]).isdigit() else 0])
        data["catalog"][pid] = {"name": str(name)[:60], "albums": clean, "at": int(time.time()), "matrix": matrix}
        old = time.time() - 365 * 86400   # forget lists nobody has refreshed in a year
        data["catalog"] = {k: v for k, v in data["catalog"].items() if v.get("at", 0) > old}
        found = []
        for r in data["requests"]:
            if r["status"] != "open":
                continue
            m = self.find_for(data, r)
            if m:
                r["status"] = "found"
                r["foundIn"] = sorted({o for x in m for o in x["owners"]})
                r["foundAs"] = ("%s (%d album%s)" % (m[0]["artist"], len(m), "" if len(m) == 1 else "s")
                                if r.get("kind") == "artist" else "%s - %s" % (m[0]["artist"], m[0]["album"]))
                r["foundAt"] = int(time.time())
                data["seq"] += 1
                data["events"].append({"seq": data["seq"], "request": dict(r)})
                found.append(r)
        data["events"] = data["events"][-200:]
        self.save(group)
        return found


class Relay:
    def __init__(self, password, max_group, store=None, bot_token=""):
        self.password = password
        self.max_group = max_group
        self.groups = {}                         # group code -> {peer id: Peer}
        self.store = store or Store("")
        self.bot_token = bot_token
        self.checks = {}                         # live check id -> what's being asked + answers
        self.next_check = 1

    async def live_check(self, group, artist, album, either, wait=5.0, kind="album"):
        """Ask every copy of Botched Sync online in the group to search its own
        library right now (their saved album lists can be a little behind)."""
        members = self.groups.get(group, {})
        if not members:
            return []
        cid = self.next_check
        self.next_check += 1
        fut = asyncio.get_running_loop().create_future()
        self.checks[cid] = {"group": group, "artist": artist, "album": album, "either": either, "kind": kind,
                            "left": len(members), "found": [], "fut": fut}
        await self.broadcast(group, {"t": "check", "id": cid, "kind": kind, "artist": artist, "album": album,
                                     "either": either})
        try:
            await asyncio.wait_for(asyncio.shield(fut), wait)
        except asyncio.TimeoutError:
            pass   # older copies of the app don't answer: go with what came back
        return self.checks.pop(cid)["found"]

    def check_answer(self, peer, msg):
        c = self.checks.get(int(msg.get("id", 0) or 0))
        if not c or c["group"] != peer.group:
            return
        albums = [e for e in (msg.get("albums") or [])[:50] if isinstance(e, list) and len(e) >= 2]
        found = Store.find_for({"catalog": {peer.id: {"name": peer.name, "albums": albums}}}, c)
        c["found"].extend(found)
        c["left"] -= 1
        if (c["left"] <= 0 or found) and not c["fut"].done():
            c["fut"].set_result(True)   # someone has it: no need to wait for the rest

    async def request(self, group, text, by):
        """Check the saved album lists, then everyone online, before adding a request."""
        who = artist_query(text)
        if who is not None:
            artist, album, either, kind = who, "", False, "artist"
        else:
            (artist, album, either), kind = parse_query(text), "album"
        if not norm(album) and not (kind == "artist" and norm(artist)):
            return {"result": "empty"}
        probe = {"kind": kind, "artist": artist, "album": album, "either": either}
        if not self.store.find_for(self.store.get(group), probe):
            live = await self.live_check(group, artist, album, either, kind=kind)
            if live:
                return {"result": "collected", "kind": kind, "artist": artist, "album": album, "matches": live[:8]}
        picture = ("", "")
        if kind == "artist":   # look up a picture of them (takes a few seconds, off the main loop)
            picture = await asyncio.get_running_loop().run_in_executor(None, artist_picture, artist)
        res = self.store.add_request(group, text, by, picture)
        if res["result"] == "requested" or res.get("plussed"):
            await self.tell_requests(group)
        return res

    async def plus(self, group, rid, by, on=True):
        res = self.store.plus_one(group, rid, by, on)
        if res["result"] in ("added", "removed"):
            await self.tell_requests(group)
        return res

    async def tell_requests(self, group):
        items = self.store.active(self.store.get(group))
        await self.broadcast(group, {"t": "requests", "items": items})

    # ---- private API for the Matrix bot: POST /api/<action>, JSON in and out ----
    async def api(self, writer, method, path, headers, body):
        def reply(code, obj):
            data = json.dumps(obj).encode()
            writer.write(("HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %d\r\n"
                          "Connection: close\r\n\r\n" % (code, "OK" if code == 200 else "Error", len(data))).encode() + data)
        if not self.bot_token or headers.get("authorization", "") != "Bearer " + self.bot_token:
            reply(403, {"error": "not allowed"})
            return
        try:
            req = json.loads(body or b"{}")
        except ValueError:
            reply(400, {"error": "bad json"})
            return
        group = str(req.get("group", ""))
        if len(group) < 8 or method != "POST":
            reply(400, {"error": "group missing"})
            return
        action = path.rstrip("/").rsplit("/", 1)[-1]
        # The bot sends the Matrix ID too, so people get the same name as in the app.
        by = self.store.person(self.store.get(group), req.get("by", "someone"), req.get("matrix", ""))
        if action == "request":
            reply(200, await self.request(group, req.get("text", ""), by))
        elif action == "plus":
            reply(200, await self.plus(group, int(req.get("id", 0)), by, not req.get("remove")))
        elif action == "find":
            artist, album, either = parse_query(req.get("text", ""))
            reply(200, {"matches": self.store.find_any(self.store.get(group), artist, album, either)[:8]})
        elif action == "requests":
            reply(200, {"items": self.store.active(self.store.get(group))})
        elif action == "close":
            r = self.store.close(group, int(req.get("id", 0)), by)
            if r:
                await self.tell_requests(group)
            reply(200, {"closed": r})
        elif action == "events":
            data = self.store.get(group)
            since = int(req.get("since", -1))
            if since < 0:   # first call: just learn where we are
                reply(200, {"events": [], "last": data["seq"]})
            else:
                reply(200, {"events": [e for e in data["events"] if e["seq"] > since], "last": data["seq"]})
        elif action == "people":
            data = self.store.get(group)
            reply(200, {"people": [{"name": c["name"], "albums": len(c["albums"]), "at": c["at"],
                                    "matrix": c.get("matrix", "")}
                                   for c in data["catalog"].values()]})
        else:
            reply(404, {"error": "unknown action"})

    async def handshake(self, reader, writer):
        request = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), 15)
        lines = request.decode("latin-1").split("\r\n")
        headers = {}
        for line in lines[1:]:
            if ":" in line:
                k, v = line.split(":", 1)
                headers[k.strip().lower()] = v.strip()
        key = headers.get("sec-websocket-key")
        parts = lines[0].split(" ")
        path = urlsplit(parts[1]).path if len(parts) > 1 else "/"
        if path.startswith("/api/"):
            n = min(int(headers.get("content-length", "0") or 0), 65536)
            body = await asyncio.wait_for(reader.readexactly(n), 15) if n else b""
            await self.api(writer, parts[0], path, headers, body)
            await writer.drain()
            return False
        if not lines[0].startswith("GET ") or not key or "websocket" not in headers.get("upgrade", "").lower():
            writer.write(b"HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 27\r\n\r\nBotched Sync relay running\n")
            await writer.drain()
            return False
        accept = base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()
        writer.write(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                      "Sec-WebSocket-Accept: %s\r\n\r\n" % accept).encode())
        await writer.drain()
        return True

    async def broadcast(self, group, obj, skip=None):
        for p in list(self.groups.get(group, {}).values()):
            if p is not skip:
                try:
                    await p.send_json(obj)
                except Exception:
                    pass

    async def for_relay(self, peer, msg):
        """Messages for the relay itself: album lists and requests from the app."""
        t, group = msg.get("t"), peer.group
        if t == "catalog":
            found = self.store.set_catalog(group, peer.id, peer.name, msg.get("albums") or [], msg.get("matrix", ""))
            if found:
                await self.tell_requests(group)
        elif t == "get-requests":
            await peer.send_json({"t": "requests", "items": self.store.active(self.store.get(group))})
        elif t == "add-request":
            # Runs alongside: this person's own copy has to answer the live check meanwhile.
            async def ask():
                try:
                    res = await self.request(group, msg.get("text", ""), peer.name)
                    await peer.send_json(dict(res, t="request-result"))
                except Exception as e:   # they may have gone offline
                    log.debug("request from %s ended: %s", peer.name, e)
            asyncio.get_running_loop().create_task(ask())
        elif t == "check-result":
            self.check_answer(peer, msg)
        elif t == "plus-one":
            res = await self.plus(group, int(msg.get("id", 0)), peer.name, not msg.get("remove"))
            await peer.send_json(dict(res, t="plus-result"))
        elif t == "close-request":
            if self.store.close(group, int(msg.get("id", 0)), peer.name):
                await self.tell_requests(group)

    async def handle(self, reader, writer):
        peer = Peer(reader, writer)
        addr = writer.get_extra_info("peername")
        try:
            if not await self.handshake(reader, writer):
                return
            # First message: {"t":"hello", "group", "id", "name", "password", "v"}
            op, data = await asyncio.wait_for(peer.read_message(), 30)
            hello = json.loads(data) if op == 0x1 else {}
            if hello.get("t") != "hello":
                raise Closed("no hello")
            if self.password and hello.get("password") != self.password:
                await peer.send_json({"t": "error", "code": "password", "message": "wrong server password"})
                return
            group = str(hello.get("group", ""))
            pid = str(hello.get("id", ""))
            if len(group) < 8 or len(pid) != ID_LEN:
                await peer.send_json({"t": "error", "code": "hello", "message": "group code too short"})
                return
            members = self.groups.setdefault(group, {})
            if pid in members:                    # same copy reconnecting: drop the old link
                old = members.pop(pid)
                old.writer.close()
            if len(members) >= self.max_group:
                await peer.send_json({"t": "error", "code": "full", "message": "this group is full"})
                return
            peer.id, peer.group = pid, group
            peer.name = str(hello.get("name", ""))[:60] or "friend"
            await peer.send_json({"t": "welcome", "v": PROTOCOL,
                                  "peers": [{"id": p.id, "name": p.name} for p in members.values()]})
            members[pid] = peer
            await self.broadcast(group, {"t": "join", "id": pid, "name": peer.name}, skip=peer)
            await peer.send_json({"t": "requests", "items": self.store.active(self.store.get(group))})
            log.info("%s joined a group (%d online) from %s", peer.name, len(members), addr)

            while True:
                op, data = await peer.read_message()
                if op == 0x1:
                    # {"to": id or "*", ...}: passed on with "from" added
                    msg = json.loads(data)
                    to = msg.pop("to", "*")
                    msg["from"] = pid
                    if to == "relay":
                        await self.for_relay(peer, msg)
                    elif to == "*":
                        await self.broadcast(group, msg, skip=peer)
                    elif to in members:
                        await members[to].send_json(msg)
                elif op == 0x2:
                    # binary: first 36 bytes = who it's for; passed on with the sender's id instead
                    to = data[:ID_LEN].decode("ascii", "replace")
                    target = members.get(to)
                    if target is not None:
                        await target.send_frame(0x2, pid.encode() + data[ID_LEN:])
        except (Closed, asyncio.IncompleteReadError, ConnectionError, asyncio.TimeoutError, json.JSONDecodeError) as e:
            log.debug("connection ended: %s", e)
        finally:
            members = self.groups.get(peer.group)
            if members is not None and members.get(peer.id) is peer:
                del members[peer.id]
                if not members:
                    del self.groups[peer.group]
                else:
                    await self.broadcast(peer.group, {"t": "leave", "id": peer.id})
                log.info("%s left (%.1f MB passed on)", peer.name, peer.sent / 1e6)
            try:
                writer.close()
            except Exception:
                pass


async def main():
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
    host = os.environ.get("BOTCHED_RELAY_HOST", "127.0.0.1")
    port = int(os.environ.get("BOTCHED_RELAY_PORT", "8765"))
    relay = Relay(os.environ.get("BOTCHED_RELAY_PASSWORD", ""), int(os.environ.get("BOTCHED_RELAY_MAX_GROUP", "8")),
                  Store(os.environ.get("BOTCHED_RELAY_DATA", "")), os.environ.get("BOTCHED_RELAY_BOT_TOKEN", ""))
    server = await asyncio.start_server(relay.handle, host, port, limit=MAX_FRAME + 64)
    log.info("Botched Sync relay listening on %s:%d", host, port)
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    asyncio.run(main())
BOTCHED_RELAY_PY
chmod 644 "$APP_DIR/botched_relay.py"
python3 -m py_compile "$APP_DIR/botched_relay.py" || die "The relay file didn't come through right."
rm -rf "$APP_DIR/__pycache__"

# Optional password, kept between runs.
if [ ! -f "$ENV_FILE" ]; then
    PASS=""
    if [ -t 0 ]; then
        read -r -p "Server password (everyone types it into Botched Sync; Enter for none): " PASS || true
    fi
    umask 077
    {
        echo "BOTCHED_RELAY_HOST=127.0.0.1"
        echo "BOTCHED_RELAY_PORT=$PORT"
        echo "BOTCHED_RELAY_PASSWORD=$PASS"
        echo "BOTCHED_RELAY_MAX_GROUP=8"
    } > "$ENV_FILE"
    umask 022
fi
PORT="$(grep -E '^BOTCHED_RELAY_PORT=' "$ENV_FILE" | cut -d= -f2)"
PORT="${PORT:-8765}"
RHOST="$(grep -E '^BOTCHED_RELAY_HOST=' "$ENV_FILE" | cut -d= -f2)"
RHOST="${RHOST:-127.0.0.1}"

cat > /etc/systemd/system/botched-relay.service <<UNIT
[Unit]
Description=Botched Sync relay (friend music sync)
After=network-online.target docker.service
Wants=network-online.target

[Service]
ExecStart=/usr/bin/env python3 $APP_DIR/botched_relay.py
Environment=BOTCHED_RELAY_DATA=/var/lib/botched-relay
EnvironmentFile=$ENV_FILE
StateDirectory=botched-relay
DynamicUser=yes
Restart=always
RestartSec=5
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes

[Install]
WantedBy=multi-user.target
UNIT
systemctl daemon-reload
systemctl enable botched-relay >/dev/null 2>&1
systemctl restart botched-relay
sleep 2
systemctl is-active --quiet botched-relay || { journalctl -u botched-relay -n 30 --no-pager; die "The relay didn't start (log above)."; }
curl -fsS --max-time 5 "http://$RHOST:$PORT/" | grep -q "relay running" \
    || die "The relay is running but doesn't answer on $RHOST:$PORT."
echo "ok: relay running on $RHOST:$PORT"

# ---- 3. HTTPS --------------------------------------------------------------
if [ -z "$DNS_IP" ] || { [ -n "$MY_IP" ] && [ "$DNS_IP" != "$MY_IP" ]; }; then
    warn "Skipping HTTPS until $DOMAIN points here. Fix DNS, then run this again."
    exit 0
fi

# Caddy running in Docker (common with Matrix setups): its container name, or nothing.
docker_caddy() {
    command -v docker >/dev/null 2>&1 || return 0
    docker ps --format '{{.Names}}\t{{.Image}}' 2>/dev/null | awk -F'\t' 'tolower($2) ~ /caddy/ {print $1; exit}'
}
# Add the site to a Caddyfile (unless it's there). $1 = file on this server, $2 = where Caddy finds the relay.
# Appends in place (keeps the file's inode, which a Docker file mount needs) after a backup.
add_caddy_site() {
    local file="$1" upstream="$2"
    local domain_re="${DOMAIN//./\\.}"
    if grep -Eq "^[[:space:]]*${domain_re}([[:space:],{]|\$)" "$file"; then
        echo "ok: $DOMAIN is already in $file (left as it is)"
        BACKUP=""
        return 0
    fi
    BACKUP="$file.before-botched-relay.$(date +%Y%m%d%H%M%S)"
    cp -p "$file" "$BACKUP"
    printf '\n# Botched Sync relay (friend music sync)\n%s {\n\treverse_proxy %s\n}\n' "$DOMAIN" "$upstream" >> "$file"
    echo "ok: added $DOMAIN to $file (backup: $BACKUP)"
}
put_back() { [ -n "${BACKUP:-}" ] && cat "$BACKUP" > "$1"; }   # cat keeps the inode

listening_443() { ss -ltnH 2>/dev/null | awk '{print $4}' | grep -Eq '(:|\])443$'; }
open_firewall() {
    if command -v ufw >/dev/null && ufw status 2>/dev/null | grep -q "Status: active"; then
        ufw allow 80/tcp >/dev/null; ufw allow 443/tcp >/dev/null
    fi
}

if systemctl is-active --quiet caddy; then
    say "Caddy is already running: adding $DOMAIN to it"
    CADDYFILE=/etc/caddy/Caddyfile
    [ -f "$CADDYFILE" ] || die "Caddy is running but $CADDYFILE isn't there. Add this site by hand:  $DOMAIN { reverse_proxy 127.0.0.1:$PORT }"
    DOMAIN_RE="${DOMAIN//./\\.}"
    if grep -Eq "^[[:space:]]*${DOMAIN_RE}([[:space:],{]|\$)" "$CADDYFILE"; then
        echo "ok: $DOMAIN is already in $CADDYFILE (left as it is)"
    else
        cp "$CADDYFILE" "$CADDYFILE.before-botched-relay.$(date +%Y%m%d%H%M%S)"
        printf '\n# Botched Sync relay (friend music sync)\n%s {\n\treverse_proxy 127.0.0.1:%s\n}\n' "$DOMAIN" "$PORT" >> "$CADDYFILE"
        if ! caddy validate --config "$CADDYFILE" --adapter caddyfile >/dev/null 2>&1; then
            mv "$(ls -t "$CADDYFILE".before-botched-relay.* | head -1)" "$CADDYFILE"
            die "Caddy didn't accept the change, so the Caddyfile was put back as it was."
        fi
    fi
    open_firewall
    systemctl reload caddy

elif systemctl is-active --quiet nginx; then
    say "nginx is already running: adding a site for $DOMAIN"
    SITE=/etc/nginx/sites-available/botched-relay
    if [ ! -f "$SITE" ]; then
        cat > "$SITE" <<NGINX
# Botched Sync relay (friend music sync)
server {
    listen 80;
    listen [::]:80;
    server_name $DOMAIN;

    location / {
        proxy_pass http://127.0.0.1:$PORT;
        proxy_http_version 1.1;
        proxy_set_header Upgrade \$http_upgrade;
        proxy_set_header Connection "upgrade";
        proxy_set_header Host \$host;
        proxy_read_timeout 1h;
        proxy_send_timeout 1h;
        proxy_buffering off;
    }
}
NGINX
        ln -sf "$SITE" /etc/nginx/sites-enabled/botched-relay
    fi
    nginx -t >/dev/null 2>&1 || { rm -f /etc/nginx/sites-enabled/botched-relay; die "nginx didn't accept the new site, so it was taken back out."; }
    systemctl reload nginx
    open_firewall
    command -v certbot >/dev/null || { apt-get update -q; apt-get install -y -q certbot python3-certbot-nginx; }
    dpkg -s python3-certbot-nginx >/dev/null 2>&1 || apt-get install -y -q python3-certbot-nginx
    certbot --nginx -d "$DOMAIN" --non-interactive --agree-tos --register-unsafely-without-email --redirect --keep-until-expiring \
        || die "Let's Encrypt didn't issue the certificate (see above). The relay works; HTTPS needs another try."

elif [ -n "$(docker_caddy)" ]; then
    C="$(docker_caddy)"
    say "Caddy is running in Docker (container \"$C\"): adding $DOMAIN to it"
    # Where its Caddyfile is on this server.
    HOST_FILE=""; INNER=/etc/caddy/Caddyfile
    while IFS='|' read -r src dst; do
        if [ "$dst" = /etc/caddy/Caddyfile ]; then HOST_FILE="$src"
        elif [ "$dst" = /etc/caddy ] && [ -z "$HOST_FILE" ]; then HOST_FILE="$src/Caddyfile"; fi
    done < <(docker inspect -f '{{range .Mounts}}{{.Source}}|{{.Destination}}{{"\n"}}{{end}}' "$C")
    [ -n "$HOST_FILE" ] && [ -f "$HOST_FILE" ] || die "Couldn't find the Caddyfile of container $C on this server. Add the site to it by hand (see server/README.md); docker inspect $C shows where it is"
    echo "ok: its Caddyfile is $HOST_FILE"

    # Where the relay listens so that container (and only things on this server) can reach it.
    NETMODE="$(docker inspect -f '{{.HostConfig.NetworkMode}}' "$C")"
    if [ "$NETMODE" = host ]; then
        NEW_HOST=127.0.0.1
    else
        NEW_HOST="$(docker inspect -f '{{range .NetworkSettings.Networks}}{{.Gateway}} {{end}}' "$C" | awk '{print $1}')"
        NET="$(docker inspect -f '{{range $k, $v := .NetworkSettings.Networks}}{{$k}} {{end}}' "$C" | awk '{print $1}')"
        SUBNET="$(docker network inspect -f '{{range .IPAM.Config}}{{.Subnet}} {{end}}' "$NET" 2>/dev/null | awk '{print $1}')"
        [ -n "$NEW_HOST" ] || die "Couldn't work out the Docker network of container $C."
    fi
    if [ "$NEW_HOST" != "$RHOST" ]; then
        sed -i "s/^BOTCHED_RELAY_HOST=.*/BOTCHED_RELAY_HOST=$NEW_HOST/" "$ENV_FILE"
        RHOST="$NEW_HOST"
        systemctl restart botched-relay
        sleep 2
    fi
    curl -fsS --max-time 5 "http://$RHOST:$PORT/" | grep -q "relay running" \
        || die "The relay doesn't answer on $RHOST:$PORT (the Docker network address)."
    echo "ok: relay listening on $RHOST:$PORT, reachable from Docker, not from the internet"
    if [ -n "${SUBNET:-}" ] && command -v ufw >/dev/null && ufw status 2>/dev/null | grep -q "Status: active"; then
        ufw allow from "$SUBNET" to "$RHOST" port "$PORT" proto tcp >/dev/null
        echo "ok: firewall lets Docker ($SUBNET) reach the relay"
    fi

    add_caddy_site "$HOST_FILE" "$RHOST:$PORT"
    if ! docker exec "$C" caddy validate --config "$INNER" --adapter caddyfile >/dev/null 2>&1; then
        docker exec "$C" caddy validate --config "$INNER" --adapter caddyfile 2>&1 | tail -5 || true
        put_back "$HOST_FILE"
        die "Caddy didn't accept the change (above), so the Caddyfile was put back exactly as it was."
    fi
    if ! docker exec -w /etc/caddy "$C" caddy reload --config "$INNER" --adapter caddyfile >/dev/null 2>&1; then
        warn "Caddy wouldn't reload in place; restarting the container (a few seconds' blip for Matrix)."
        docker restart "$C" >/dev/null
    fi

elif listening_443; then
    ss -ltnpH 2>/dev/null | grep -E '(:|\])443 ' || true
    die "Something else is using port 443 (above), so the installer won't touch it.
   Point $DOMAIN at http://127.0.0.1:$PORT in that web server, with websockets allowed."

else
    say "No web server here yet: installing Caddy for HTTPS"
    apt-get update -q
    apt-get install -y -q caddy
    # Keep any sites already in a Caddyfile (Caddy installed but stopped).
    if [ -s /etc/caddy/Caddyfile ] && ! grep -q "^# Caddy's configuration file\|^:80" /etc/caddy/Caddyfile; then
        cp /etc/caddy/Caddyfile "/etc/caddy/Caddyfile.before-botched-relay.$(date +%Y%m%d%H%M%S)"
        printf '\n# Botched Sync relay (friend music sync)\n%s {\n\treverse_proxy 127.0.0.1:%s\n}\n' "$DOMAIN" "$PORT" >> /etc/caddy/Caddyfile
    else
        cat > /etc/caddy/Caddyfile <<CADDY
# Botched Sync relay (friend music sync)
$DOMAIN {
	reverse_proxy 127.0.0.1:$PORT
}
CADDY
    fi
    open_firewall
    systemctl enable caddy >/dev/null 2>&1
    systemctl restart caddy
fi

# ---- 4. check from the outside ---------------------------------------------
say "Checking https://$DOMAIN (the certificate can take a minute the first time)"
ok=""
for _ in $(seq 1 20); do
    if curl -fsS --max-time 8 "https://$DOMAIN/" 2>/dev/null | grep -q "relay running"; then ok=1; break; fi
    sleep 4
done
[ -n "$ok" ] || die "https://$DOMAIN isn't answering yet. Check: journalctl -u caddy -n 50  (or nginx's error log)"

PASS_SET="$(grep -E '^BOTCHED_RELAY_PASSWORD=.+' "$ENV_FILE" >/dev/null && echo yes || echo no)"
cat <<DONE

  Botched Sync relay is up.

  In Botched Sync: settings > music > friend sync
     server address:   wss://$DOMAIN
     server password:  $( [ "$PASS_SET" = yes ] && echo "the one you set (in $ENV_FILE)" || echo "leave empty" )
     group code:       one person clicks "make a new code" and shares it

  Logs:     journalctl -u botched-relay -f
  Restart:  sudo systemctl restart botched-relay
  Update:   run this installer again

DONE
