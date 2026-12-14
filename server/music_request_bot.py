#!/usr/bin/env python3
# Botched Sync music request bot (@music) for Matrix.
#
# Lives in an invite-only "Music Requests" room. Ask it for an album from
# anywhere; it checks everyone's Botched Sync libraries (the album lists the
# relay keeps) and answers "collected" with who has it, or puts the album on
# the request list that shows in Botched Sync. When someone later adds a
# requested album, it posts here. It also invites everyone in the friend group
# who put their Matrix ID into Botched Sync.
#
# Plain Python 3, standard library only. Config: config.json next to this file.
#   python3 music_request_bot.py           run the bot
#   python3 music_request_bot.py --setup   make the room (and put it in a space)
#
# License: GPL-3.0-or-later
import json
import os
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
CONFIG = os.path.join(HERE, "config.json")
STATE = os.path.join(HERE, "state.json")

HELP = """🎵 Music requests: I check everyone's Botched Sync libraries.
• request <album>   (or "request <album> by <artist>", "request <artist> - <album>")
• artist <name>   ask for an artist (anything by them), with their picture
• have <album>   just check if someone has it
• list   albums people are looking for
• +1 <number>   you want it too (most +1s go to the top; -1 <number> takes it back)
• done <number>   take one off the list
• who   whose libraries I can see"""


def load(path, default):
    try:
        with open(path) as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


def save(path, data):
    with open(path + ".tmp", "w") as f:
        json.dump(data, f, indent=2)
    os.chmod(path + ".tmp", 0o600)
    os.replace(path + ".tmp", path)


def log(*a):
    print(time.strftime("%Y-%m-%d %H:%M:%S"), *a, flush=True)


class Matrix:
    def __init__(self, hs, token):
        self.hs = hs.rstrip("/")
        self.token = token
        self.txn = int(time.time() * 1000)

    def call(self, method, path, body=None, timeout=40, token=None):
        req = urllib.request.Request(self.hs + "/_matrix/client/v3" + path, method=method,
                                     data=json.dumps(body).encode() if body is not None else None)
        req.add_header("Authorization", "Bearer " + (token or self.token))
        req.add_header("Content-Type", "application/json")
        try:
            with urllib.request.urlopen(req, timeout=timeout) as r:
                return json.loads(r.read() or b"{}")
        except urllib.error.HTTPError as e:
            # Keep the server's own reason ({"errcode":..., "error":...}) in the message.
            try:
                detail = e.read().decode("utf-8", "replace")[:300]
            except OSError:
                detail = ""
            raise urllib.error.HTTPError(e.url, e.code, "%s %s" % (e.reason, detail), e.headers, None)

    def send(self, room, text, html=None):
        self.txn += 1
        body = {"msgtype": "m.notice", "body": text}
        if html:
            body.update({"format": "org.matrix.custom.html", "formatted_body": html})
        return self.call("PUT", "/rooms/%s/send/m.room.message/%d" % (urllib.parse.quote(room), self.txn), body)

    def send_image(self, room, url, caption):
        """Download a picture, put it on the Matrix server and post it."""
        req = urllib.request.Request(url, headers={"User-Agent": "BotchedSyncMusicBot/1.0 (self-hosted; https://github.com/8565a/Botched-Sync)"})
        with urllib.request.urlopen(req, timeout=20) as r:
            data = r.read(8 * 1024 * 1024 + 1)
            mime = r.headers.get_content_type() or "image/jpeg"
        if len(data) > 8 * 1024 * 1024 or not mime.startswith("image/"):
            raise ValueError("not a usable picture")
        name = "artist." + {"image/png": "png", "image/webp": "webp", "image/gif": "gif"}.get(mime, "jpg")
        up = urllib.request.Request(self.hs + "/_matrix/media/v3/upload?filename=" + name, data=data, method="POST")
        up.add_header("Authorization", "Bearer " + self.token)
        up.add_header("Content-Type", mime)
        with urllib.request.urlopen(up, timeout=60) as r:
            mxc = json.loads(r.read())["content_uri"]
        self.txn += 1
        return self.call("PUT", "/rooms/%s/send/m.room.message/%d" % (urllib.parse.quote(room), self.txn),
                         {"msgtype": "m.image", "body": caption, "url": mxc,
                          "info": {"mimetype": mime, "size": len(data)}})

    def invite(self, room, user):
        return self.call("POST", "/rooms/%s/invite" % urllib.parse.quote(room), {"user_id": user})


class Relay:
    def __init__(self, url, token, group):
        self.url = url.rstrip("/")
        self.token = token
        self.group = group

    def call(self, action, **body):
        body["group"] = self.group
        req = urllib.request.Request(self.url + "/api/" + action, data=json.dumps(body).encode(), method="POST")
        req.add_header("Authorization", "Bearer " + self.token)
        req.add_header("Content-Type", "application/json")
        with urllib.request.urlopen(req, timeout=45) as r:   # artist requests look up a picture
            return json.loads(r.read())


def owners_text(names):
    names = list(names)
    if not names:
        return "someone's library"
    if len(names) == 1:
        return names[0] + "'s library"
    return ", ".join(names[:-1]) + " and " + names[-1] + "'s libraries"


def plus_text(r):
    plus = r.get("plus", [])
    return "+%d: %s" % (len(plus), ", ".join(plus)) if plus else "no +1s yet"


def req_name(r):
    if r.get("kind") == "artist":
        return "anything by " + r["artist"]
    if r.get("either"):
        return r.get("text") or (r["artist"] + " - " + r["album"])
    return r["album"] + (" by " + r["artist"] if r["artist"] else "")


def match_line(m):
    songs = " (%d songs)" % m["songs"] if m.get("songs") else ""
    return "%s by %s%s, in %s" % (m["album"], m["artist"] or "?", songs, owners_text(m["owners"]))


class Bot:
    def __init__(self, cfg):
        self.cfg = cfg
        self.mx = Matrix(cfg["homeserver"], cfg["access_token"])
        self.relay = Relay(cfg["relay_url"], cfg["relay_token"], cfg["group"])
        self.room = cfg["room_id"]
        self.me = cfg["user_id"]
        self.state = load(STATE, {"since": None, "events": -1, "invited": []})
        self.picture = None   # (url, caption) to post after the reply

    def who(self, sender):
        # Display name in the room, else the user part of the ID
        try:
            m = self.mx.call("GET", "/rooms/%s/state/m.room.member/%s" % (
                urllib.parse.quote(self.room), urllib.parse.quote(sender)))
            if m.get("displayname"):
                return m["displayname"]
        except urllib.error.URLError:
            pass
        return sender.split(":")[0].lstrip("@")

    # ---- commands ----
    def handle(self, sender, text):
        t = text.strip()
        t = re.sub(r"^(@?music[^\s:]*:?|!)\s*", "", t, flags=re.I)   # "@music: request ..." or "!request ..."
        m = re.match(r"(?is)^(request|req|want|find me|add|get)\s+(.+)$", t)
        if m:
            return self.request(sender, m.group(2))
        m = re.match(r"(?is)^((?:artist|band|anything by|everything by)\s*:?\s+.+)$", t)
        if m:   # "artist Taylor Swift" on its own
            return self.request(sender, m.group(1))
        m = re.match(r"(?is)^(have|got|check|do we have|anyone have|does anyone have)\s+(.+?)\??$", t)
        if m:
            return self.check(m.group(2))
        if re.match(r"(?i)^(list|requests|wanted|wants|what'?s wanted)\??$", t):
            return self.listing()
        m = re.match(r"(?i)^(\+1|plus ?one|me too|same|want too)\s+#?(\d+)$", t)
        if m:
            return self.plus(sender, int(m.group(2)), True)
        m = re.match(r"(?i)^(-1|minus ?one|unplus)\s+#?(\d+)$", t)
        if m:
            return self.plus(sender, int(m.group(2)), False)
        m = re.match(r"(?i)^(done|close|remove|got it|cancel)\s+#?(\d+)$", t)
        if m:
            return self.done(sender, int(m.group(2)))
        if re.match(r"(?i)^(who|people|libraries)\??$", t):
            return self.people()
        if re.match(r"(?i)^(help|commands|\?)$", t) or re.match(r"(?i)^@?music", text.strip()):
            return HELP
        return None   # ordinary chat in the room: stay quiet

    def request(self, sender, text):
        res = self.relay.call("request", text=text, by=self.who(sender), matrix=sender)
        if res["result"] == "collected" and res.get("kind") == "artist":
            ms = res["matches"]
            return "✅ Collected: %d album%s by %s:\n" % (len(ms), "" if len(ms) == 1 else "s", ms[0]["artist"]) + \
                "\n".join("• %s, in %s" % (x["album"], owners_text(x["owners"])) for x in ms)
        if res["result"] == "collected":
            ms = res["matches"]
            if len(ms) == 1:
                return "✅ Collected: " + match_line(ms[0]) + "."
            return "✅ Collected, %d matches:\n" % len(ms) + "\n".join("• " + match_line(x) for x in ms)
        if res["result"] == "already":
            r = res["request"]
            if res.get("plussed"):
                return "📝 Already on the list as #%d (asked by %s). Added your +1 (%s)." % (
                    r["id"], r["by"], plus_text(r))
            return "📝 Already on the list as #%d (asked by %s)." % (r["id"], r["by"])
        if res["result"] == "requested":
            r = res["request"]
            what = req_name(r)
            if r.get("picture"):
                self.picture = (r["picture"], r["artist"])
            return "📝 Nobody has %s yet. Added to the request list as #%d; I'll post here when someone gets it." % (what, r["id"])
        return "Tell me the album, like: request Back in Black by AC/DC"

    def check(self, text):
        ms = self.relay.call("find", text=text)["matches"]
        if not ms:
            return "❌ Nobody has that yet. Say \"request %s\" to put it on the list." % text.strip()
        return "✅ " + ("\n".join("• " + match_line(x) for x in ms) if len(ms) > 1 else match_line(ms[0]) + ".")

    def listing(self):
        items = self.relay.call("requests")["items"]
        open_ = [r for r in items if r["status"] == "open"]
        found = [r for r in items if r["status"] == "found"]
        if not items:
            return "The request list is empty."
        lines = []
        if open_:
            lines.append("Looking for:")
            lines += ["#%d %s (asked by %s%s)" % (r["id"], req_name(r), r["by"],
                                                  ", " + plus_text(r) if r.get("plus") else "") for r in open_]
        if found:
            lines.append("Collected this week:")
            lines += ["#%d %s, in %s" % (r["id"], r.get("foundAs") or req_name(r), owners_text(r.get("foundIn", []))) for r in found]
        return "\n".join(lines)

    def done(self, sender, rid):
        r = self.relay.call("close", id=rid, by=self.who(sender), matrix=sender)["closed"]
        return ("👍 Took #%d %s off the list." % (rid, req_name(r))) if r else "There's no #%d on the list." % rid

    def plus(self, sender, rid, on):
        res = self.relay.call("plus", id=rid, by=self.who(sender), matrix=sender, remove=not on)
        r = res.get("request")
        if res["result"] == "none":
            return "There's no #%d on the list (or it's been collected)." % rid
        if res["result"] == "own":
            return "That's your own request, so it already counts."
        if res["result"] == "added":
            return "👍 +1 on #%d %s (%s)." % (rid, req_name(r), plus_text(r))
        if res["result"] == "removed":
            return "Took back your +1 on #%d %s." % (rid, req_name(r))
        return ("You already +1'd #%d." if on else "You hadn't +1'd #%d.") % rid

    def people(self):
        ps = self.relay.call("people")["people"]
        if not ps:
            return "Nobody's library has reached me yet. It does once Botched Sync connects with friend sync on."
        return "\n".join("• %s: %d albums%s" % (p["name"], p["albums"], " (" + p["matrix"] + ")" if p.get("matrix") else "")
                         for p in sorted(ps, key=lambda p: p["name"].lower()))

    # ---- background: found requests and invites ----
    def background(self):
        res = self.relay.call("events", since=self.state["events"])
        for e in res["events"]:
            r = e["request"]
            self.mx.send(self.room, "🎉 Collected: #%d %s is now in %s (asked by %s)." % (
                r["id"], req_name(r), owners_text(r.get("foundIn", [])), r["by"]))
        self.state["events"] = res["last"]
        for p in self.relay.call("people")["people"]:
            mxid = p.get("matrix")
            if mxid and mxid not in self.state["invited"] and mxid != self.me:
                try:
                    self.mx.invite(self.room, mxid)
                    log("invited", mxid)
                except urllib.error.HTTPError as e:
                    log("invite", mxid, "->", e.code)   # already in the room, or no such user
                self.state["invited"].append(mxid)
        save(STATE, self.state)

    def run(self):
        flt = json.dumps({"room": {"rooms": [self.room], "timeline": {"limit": 20},
                                   "state": {"lazy_load_members": True}, "ephemeral": {"not_types": ["*"]}},
                          "presence": {"not_types": ["*"]}, "account_data": {"not_types": ["*"]}})
        while not self.state.get("since"):   # start fresh: don't answer old messages
            try:
                r = self.mx.call("GET", "/sync?timeout=0&filter=" + urllib.parse.quote(flt))
                self.state["since"] = r["next_batch"]
            except (urllib.error.URLError, OSError, ValueError, KeyError) as e:
                log("can't reach Matrix yet:", e)
                time.sleep(15)
        log("listening in", self.room)
        last_bg, backoff = 0, 5
        while True:
            try:
                if time.time() - last_bg > 30:
                    last_bg = time.time()
                    self.background()
                r = self.mx.call("GET", "/sync?timeout=25000&since=%s&filter=%s" % (
                    urllib.parse.quote(self.state["since"]), urllib.parse.quote(flt)), timeout=40)
                self.state["since"] = r["next_batch"]
                for ev in r.get("rooms", {}).get("join", {}).get(self.room, {}).get("timeline", {}).get("events", []):
                    if ev.get("type") != "m.room.message" or ev.get("sender") == self.me:
                        continue
                    c = ev.get("content", {})
                    if c.get("msgtype") != "m.text" or "m.new_content" in c:
                        continue
                    try:
                        answer = self.handle(ev["sender"], c.get("body", ""))
                    except (urllib.error.URLError, OSError, ValueError, KeyError) as e:
                        log("relay problem:", e)
                        answer = "⚠️ I can't reach the Botched Sync relay right now. Try again in a bit."
                    if answer:
                        self.mx.send(self.room, answer)
                    if self.picture:   # an artist request: post their picture too
                        url, caption = self.picture
                        self.picture = None
                        try:
                            self.mx.send_image(self.room, url, caption)
                        except (urllib.error.URLError, OSError, ValueError, KeyError) as e:
                            log("couldn't post picture of", caption, ":", e)
                save(STATE, self.state)
                backoff = 5
            except (urllib.error.URLError, OSError, ValueError, KeyError) as e:
                log("error:", e, "- retrying in", backoff, "s")
                time.sleep(backoff)
                backoff = min(backoff * 2, 300)


def setup(cfg):
    """Make the room (invite-only, not encrypted), make the admin a room admin,
    and put it in the space if an admin token is given in MATRIX_ADMIN_TOKEN."""
    mx = Matrix(cfg["homeserver"], cfg["access_token"])
    admin = cfg["admin"]
    server = cfg["user_id"].split(":", 1)[1]
    if not cfg.get("room_id"):
        # Plain invite-only room first. (Room version 12 refuses rooms that list
        # their creator in the power levels, so admins are set in a second step.)
        r = mx.call("POST", "/createRoom", {
            "name": "Music Requests",
            "topic": "Ask for an album: request <album> by <artist>. Say help for more.",
            "preset": "private_chat",
            "invite": [admin],
        })
        cfg["room_id"] = r["room_id"]
        save(CONFIG, cfg)
        print("room:", cfg["room_id"])
        room_q = urllib.parse.quote(cfg["room_id"])
        try:   # make the admin a room admin; only moderators and up may invite
            pl = mx.call("GET", "/rooms/%s/state/m.room.power_levels/" % room_q)
            pl.setdefault("users", {})[admin] = 100
            pl["invite"] = 50
            mx.call("PUT", "/rooms/%s/state/m.room.power_levels/" % room_q, pl)
            print("made", admin, "a room admin")
        except urllib.error.HTTPError as e:
            print("couldn't make", admin, "a room admin:", e)
        try:   # a friendly name in the member list, like the other bots
            mx.call("PUT", "/profile/%s/displayname" % urllib.parse.quote(cfg["user_id"]), {"displayname": "Music Requests"})
        except urllib.error.URLError:
            pass
    admin_token = os.environ.get("MATRIX_ADMIN_TOKEN", "").strip()
    if not admin_token:
        return
    # Find the admin's spaces; use the one named like cfg["space_name"] (default "Jellyfin").
    want = cfg.get("space_name", "Jellyfin").lower()
    spaces = []
    rooms = mx.call("GET", "/joined_rooms", token=admin_token)["joined_rooms"]
    print("looking for your Jellyfin space among %d rooms..." % len(rooms))
    for rid in rooms:
        try:
            create = mx.call("GET", "/rooms/%s/state/m.room.create/" % urllib.parse.quote(rid), token=admin_token)
            if create.get("type") != "m.space":
                continue
            name = mx.call("GET", "/rooms/%s/state/m.room.name/" % urllib.parse.quote(rid), token=admin_token).get("name", "")
            spaces.append((rid, name))
        except urllib.error.HTTPError:
            continue
    pick = [s for s in spaces if want in s[1].lower()]
    if len(pick) != 1:
        print("spaces you're in:", ", ".join(n or r for r, n in spaces) or "none")
        print("couldn't pick one space with \"%s\" in its name; add the room in Element instead." % want)
        return
    space_id, space_name = pick[0]
    mx.call("PUT", "/rooms/%s/state/m.space.child/%s" % (urllib.parse.quote(space_id), urllib.parse.quote(cfg["room_id"])),
            {"via": [server], "suggested": True}, token=admin_token)
    mx.call("PUT", "/rooms/%s/state/m.space.parent/%s" % (urllib.parse.quote(cfg["room_id"]), urllib.parse.quote(space_id)),
            {"via": [server], "canonical": True})
    cfg["space_id"] = space_id
    save(CONFIG, cfg)
    print("added to space:", space_name)


if __name__ == "__main__":
    cfg = load(CONFIG, None)
    if not cfg:
        sys.exit("config.json is missing; run the installer.")
    if "--setup" in sys.argv:
        setup(cfg)
    else:
        if not cfg.get("room_id"):
            sys.exit("No room yet: run with --setup first.")
        Bot(cfg).run()
