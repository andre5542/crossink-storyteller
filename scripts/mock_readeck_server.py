#!/usr/bin/env python3
"""Small standard-library Readeck server for simulator testing.

It covers what CrossInk and the Readeck plugin (TranquilMarmot/crosspoint-readeck)
ask of Readeck 0.23, with the same statuses and field names:

  GET   /api/info                         {"version": ..., "features": ["oauth"]}
  POST  /login                            the login page's form: 303 and a session cookie,
                                          401 for a wrong name or password, and with
                                          --two-step a redirect to /login/mfa
  POST  /api/oauth/client                 registers an app
  POST  /api/oauth/device                 a code to approve
  POST  /device                           approves a code, for a signed-in session only
  POST  /api/oauth/token                  the token of an approved code. With
                                          --approve-after N, somebody approves it on
                                          another device before poll N
  GET   /api/bookmarks                    articles, by is_archived, limit and offset
  GET   /api/bookmarks/labels             no labels
  GET   /api/bookmarks/<id>/article.epub  an article
  PATCH /api/bookmarks/<id>               is_archived and read_progress

Each request is printed without its body or cookie, so a password never reaches a log.

--articles N lists N unread articles instead of two (0: none). --revoked refuses the token of an
earlier sign-in, until the reader signs in again. --quiet-after N drops the connection without an
answer from request N+1 on, as when Wi-Fi goes away partway. --delay S answers after S seconds.

Usage:
  python3 scripts/mock_readeck_server.py [--port 8000] [--user reader] [--password secret]
      [--two-step] [--approve-after N] [--articles N] [--revoked] [--quiet-after N] [--delay S]
"""

import argparse
import html
import io
import json
import re
import sys
import time
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

ARGS = None
SESSION = "sxid=made-up-session"
TOKEN = "made-up-token"
NEW_TOKEN = "made-up-token-2"
VALID_TOKENS = {TOKEN, NEW_TOKEN}
REQUESTS = 0
CLIENTS = set()
CODES = {}  # device code -> {"user_code", "approved", "polls"}
BOOKMARKS = [
    {"id": "Ab3dEfGh1jkLmN", "title": "Why paper still wins", "site_name": "Example Weekly", "is_archived": False},
    {"id": "Bc4eFgHi2klMnO", "title": "A short history of the bicycle bell", "site_name": "Small Things",
     "is_archived": False},
    {"id": "Cd5fGhIj3lmNoP", "title": "Reading at sea", "site_name": "Harbour Notes", "is_archived": True},
]
PARAGRAPHS = [
    "It starts with a small habit. Somebody notices that the ordinary version of a thing does its job better than "
    "the clever one, and says so to a friend over coffee.",
    "The friend is not convinced. There are figures, after all, and a chart, and the chart goes up. But a week later "
    "the clever one is back in its drawer, and nobody can say quite when that happened.",
    "People who make things for a living know this feeling well. They spend a year removing what they added in the "
    "first month, and the result looks as if it had taken an afternoon.",
    "None of this is an argument against new things. It is an argument for keeping the old one within reach until the "
    "new one has been rained on, dropped, and lent to a cousin.",
]


def article_epub(title: str, site: str, paragraphs: int = 24) -> bytes:
    """A one-chapter EPUB with the shape of a saved article."""
    name, author = html.escape(title), html.escape(site)
    body = "".join(f"<p>{PARAGRAPHS[i % len(PARAGRAPHS)]}</p>" for i in range(paragraphs))
    files = {
        "META-INF/container.xml": '<?xml version="1.0"?><container version="1.0" '
        'xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="content.opf" '
        'media-type="application/oebps-package+xml"/></rootfiles></container>',
        "content.opf": '<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" version="3.0" '
        'unique-identifier="id"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/">'
        f'<dc:identifier id="id">{name}</dc:identifier><dc:title>{name}</dc:title><dc:creator>{author}</dc:creator>'
        '<dc:language>en</dc:language></metadata><manifest><item id="page" href="page.html" '
        'media-type="application/xhtml+xml"/><item id="toc" href="toc.ncx" media-type="application/x-dtbncx+xml"/>'
        '</manifest><spine toc="toc"><itemref idref="page"/></spine></package>',
        "toc.ncx": '<?xml version="1.0"?><ncx xmlns="http://www.daisy.org/z3986/2005/ncx/" version="2005-1"><navMap>'
        f'<navPoint id="n" playOrder="1"><navLabel><text>{name}</text></navLabel><content src="page.html"/></navPoint>'
        "</navMap></ncx>",
        "page.html": '<?xml version="1.0"?><html xmlns="http://www.w3.org/1999/xhtml"><head>'
        f"<title>{name}</title></head><body><h1>{name}</h1><p><i>{author}</i></p>{body}</body></html>",
    }
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as book:
        book.writestr("mimetype", "application/epub+zip", zipfile.ZIP_STORED)
        for path, text in files.items():
            book.writestr(path, text)
    return out.getvalue()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def parse_request(self):
        global REQUESTS
        if not super().parse_request():
            return False
        REQUESTS += 1
        if ARGS.quiet_after and REQUESTS > ARGS.quiet_after:
            print("dropped", self.command, urlparse(self.path).path, flush=True)
            self.close_connection = True
            return False
        return True

    def answer(self, status, body=b"", kind="application/json", headers=()):
        time.sleep(ARGS.delay)
        print(self.command, urlparse(self.path).path, status, flush=True)
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def answer_json(self, status, value):
        self.answer(status, json.dumps(value).encode())

    def redirect(self, path, headers=()):
        self.answer(303, headers=[("Location", f"http://{self.headers['Host']}{path}"), *headers])

    def body(self):
        return self.rfile.read(int(self.headers.get("Content-Length") or 0))

    def form(self):
        return {key: values[0] for key, values in parse_qs(self.body().decode()).items()}

    def allowed(self):
        if self.headers.get("Authorization", "").removeprefix("Bearer ") in VALID_TOKENS:
            return True
        self.answer_json(401, {"status": 401, "message": "Unauthorized"})
        return False

    def bookmark(self, path):
        found = re.match(r"/api/bookmarks/(\w+)(/article\.epub)?$", path)
        return next((b for b in BOOKMARKS if found and b["id"] == found[1]), None)

    def do_GET(self):
        url = urlparse(self.path)
        query = {key: values[0] for key, values in parse_qs(url.query).items()}
        if url.path == "/api/info":
            return self.answer_json(200, {"version": {"canonical": "0.23.6"}, "features": ["oauth"]})
        if not self.allowed():
            return None
        if url.path == "/api/bookmarks/labels":
            return self.answer_json(200, [])
        if url.path == "/api/bookmarks":
            wanted = [b for b in BOOKMARKS if str(b["is_archived"]).lower() == query.get("is_archived",
                                                                                         str(b["is_archived"]).lower())]
            start = int(query.get("offset") or 0)
            return self.answer_json(200, wanted[start:start + int(query.get("limit") or 50)])
        bookmark = self.bookmark(url.path)
        if url.path.endswith("/article.epub") and bookmark:
            return self.answer(200, article_epub(bookmark["title"], bookmark["site_name"]), "application/epub+zip")
        return self.answer_json(404, {"status": 404, "message": "Not Found"})

    def do_PATCH(self):
        changes = json.loads(self.body() or b"{}")
        if not self.allowed():
            return None
        bookmark = self.bookmark(urlparse(self.path).path)
        if not bookmark:
            return self.answer_json(404, {"status": 404, "message": "Not Found"})
        bookmark.update(changes)
        print("bookmark", bookmark["id"], json.dumps(changes), flush=True)
        return self.answer_json(200, {"id": bookmark["id"], **changes})

    def do_POST(self):
        path = urlparse(self.path).path
        if path == "/login":
            form = self.form()
            if (form.get("username"), form.get("password")) != (ARGS.user, ARGS.password):
                return self.answer(401, b"<html>" + b" " * 6000 + b"</html>", "text/html; charset=utf-8")
            if ARGS.two_step:
                return self.redirect("/login/mfa?r=%2F", [("Set-Cookie", "mfa=made-up; Path=/")])
            return self.redirect("/", [("Set-Cookie", SESSION + "; Path=/; HttpOnly; SameSite=Lax")])
        if path == "/device":
            form = self.form()
            if self.headers.get("Cookie") != SESSION:
                return self.redirect("/login?r=%2Fdevice")
            for code in CODES.values():
                if code["user_code"] == form.get("user_code"):
                    code["approved"] = form.get("granted") == "true"
            return self.redirect("/device?user_code=" + form.get("user_code", ""))
        ask = json.loads(self.body() or b"{}")
        if path == "/api/oauth/client":
            CLIENTS.add("made-up-client")
            return self.answer_json(201, {"client_id": "made-up-client", "client_name": ask["client_name"]})
        if path == "/api/oauth/device" and ask.get("client_id") in CLIENTS:
            CODES["made-up-device-code"] = {"user_code": "WXYZ-2345", "approved": False, "polls": 0}
            page = f"http://{self.headers['Host']}/device"
            return self.answer_json(200, {
                "device_code": "made-up-device-code", "user_code": "WXYZ-2345", "verification_uri": page,
                "verification_uri_complete": page + "?user_code=WXYZ-2345", "expires_in": 300, "interval": 1})
        if path == "/api/oauth/token" and ask.get("device_code") in CODES:
            code = CODES[ask["device_code"]]
            code["polls"] += 1
            if ARGS.approve_after and code["polls"] >= ARGS.approve_after:
                code["approved"] = True
            if not code["approved"]:
                return self.answer_json(400, {"error": "authorization_pending"})
            return self.answer_json(201, {"id": "x", "access_token": NEW_TOKEN, "token_type": "Bearer",
                                          "scope": "bookmarks:read bookmarks:write profile:read"})
        return self.answer_json(400, {"error": "invalid_request"})


def main() -> int:
    global ARGS
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", type=int, default=8000)
    parser.add_argument("--user", default="reader")
    parser.add_argument("--password", default="secret")
    parser.add_argument("--two-step", action="store_true")
    parser.add_argument("--approve-after", type=int, default=0)
    parser.add_argument("--articles", type=int, default=2)
    parser.add_argument("--revoked", action="store_true")
    parser.add_argument("--quiet-after", type=int, default=0)
    parser.add_argument("--delay", type=float, default=0)
    ARGS = parser.parse_args()
    if ARGS.revoked:
        VALID_TOKENS.remove(TOKEN)
    if ARGS.articles != 2:
        BOOKMARKS[:] = [{"id": f"Many{i:010d}", "title": f"Saved article number {i + 1}", "site_name": "Example Weekly",
                         "is_archived": False} for i in range(ARGS.articles)]
    server = ThreadingHTTPServer(("127.0.0.1", ARGS.port), Handler)
    print(f"mock Readeck on http://127.0.0.1:{ARGS.port}", flush=True)
    server.serve_forever()
    return 0


if __name__ == "__main__":
    sys.exit(main())
