import http.client, json, sys, urllib.parse, time
HOST, PORT = "127.0.0.1", 8000
def req(m, p, body=None, headers=None):
    c = http.client.HTTPConnection(HOST, PORT, timeout=20)
    h = {"User-Agent": "CrossInk/test", "Host": f"{HOST}:{PORT}"}; h.update(headers or {})
    c.request(m, p, body, h); r = c.getresponse(); d = r.read()
    return r.status, {k.lower(): v for k, v in r.getheaders()}, d
def js(m, p, o, h=None):
    H = {"Content-Type": "application/json", "Accept": "application/json"}; H.update(h or {})
    s, hd, d = req(m, p, json.dumps(o), H); 
    try: d = json.loads(d)
    except Exception: d = d[:200]
    return s, hd, d
def login(u, p):
    s, h, d = req("POST", "/login", urllib.parse.urlencode({"username": u, "password": p}), {"Content-Type": "application/x-www-form-urlencoded"})
    ck = h.get("set-cookie", ""); print("login", u, s, "loc", h.get("location"), "ctype", h.get("content-type"), "cookie", ck.split("=")[0] if ck else None, "cookie bytes", len(ck.split(";")[0]))
    return s, h, ck.split(";")[0]
user, pw = sys.argv[1], sys.argv[2]
print("info", req("GET", "/api/info")[2][:300])
login(user, "wrong-one")
s, h, ck = login(user, pw)
G = "urn:ietf:params:oauth:grant-type:device_code"
s, _, c = js("POST", "/api/oauth/client", {"client_name": "CrossInk", "client_uri": "https://github.com/andre5542/crossInk-storyteller", "software_id": "crossink-articles", "software_version": "1", "grant_types": [G]}); print("client", s, sorted(c))
s, _, dv = js("POST", "/api/oauth/device", {"client_id": c["client_id"], "scope": "bookmarks:read bookmarks:write profile:read"}); print("device", s, sorted(dv), dv.get("interval"), dv.get("verification_uri"))
s, h, d = req("POST", "/device", urllib.parse.urlencode({"user_code": dv["user_code"], "granted": "true"}), {"Content-Type": "application/x-www-form-urlencoded", "Cookie": ck}); print("approve", s, h.get("location", "")[:40])
s, _, t = js("POST", "/api/oauth/token", {"grant_type": G, "client_id": c["client_id"], "device_code": dv["device_code"]}); print("token", s, sorted(t) if isinstance(t, dict) else t)
A = {"Authorization": "Bearer " + t["access_token"], "Accept": "application/json"}
s, _, d = req("GET", "/api/profile", None, A); print("profile", s, json.loads(d)["user"]["username"], json.loads(d)["provider"].get("permissions", [])[:4])
s, h, d = req("GET", "/api/bookmarks?limit=5", None, A); print("bookmarks", s, d[:200])
print("no cookie approve", req("POST", "/device", "user_code=X&granted=true", {"Content-Type": "application/x-www-form-urlencoded"})[0])
