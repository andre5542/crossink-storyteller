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

Usage:
  python3 scripts/mock_readeck_server.py --epub test/epubs/test_mixed_images.epub \\
      [--port 8000] [--user reader] [--password secret] [--two-step] [--approve-after N]
"""

import argparse
import json
import re
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

ARGS = None
SESSION = "sxid=made-up-session"
TOKEN = "made-up-token"
CLIENTS = set()
CODES = {}  # device code -> {"user_code", "approved", "polls"}
BOOKMARKS = [
    {"id": "Ab3dEfGh1jkLmN", "title": "Why paper still wins", "site_name": "Example Weekly", "is_archived": False},
    {"id": "Bc4eFgHi2klMnO", "title": "A short history of the bicycle bell", "site_name": "Small Things",
     "is_archived": False},
    {"id": "Cd5fGhIj3lmNoP", "title": "Reading at sea", "site_name": "Harbour Notes", "is_archived": True},
]


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def answer(self, status, body=b"", kind="application/json", headers=()):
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
        if self.headers.get("Authorization") == f"Bearer {TOKEN}":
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
        if url.path.endswith("/article.epub") and self.bookmark(url.path):
            return self.answer(200, Path(ARGS.epub).read_bytes(), "application/epub+zip")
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
            return self.answer_json(201, {"id": "x", "access_token": TOKEN, "token_type": "Bearer",
                                          "scope": "bookmarks:read bookmarks:write profile:read"})
        return self.answer_json(400, {"error": "invalid_request"})


def main() -> int:
    global ARGS
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--epub", required=True)
    parser.add_argument("--port", type=int, default=8000)
    parser.add_argument("--user", default="reader")
    parser.add_argument("--password", default="secret")
    parser.add_argument("--two-step", action="store_true")
    parser.add_argument("--approve-after", type=int, default=0)
    ARGS = parser.parse_args()
    server = ThreadingHTTPServer(("127.0.0.1", ARGS.port), Handler)
    print(f"mock Readeck on http://127.0.0.1:{ARGS.port}", flush=True)
    server.serve_forever()
    return 0


if __name__ == "__main__":
    sys.exit(main())
