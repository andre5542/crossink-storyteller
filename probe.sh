docker run -d --name readeck -p 8000:8000 codeberg.org/readeck/readeck:latest >/dev/null
for i in $(seq 40); do curl -sf http://127.0.0.1:8000/api/info && break; sleep 1; done; echo
docker exec readeck readeck user -config /readeck/config.toml -user reader -password secret -email reader@example.com -group admin
cp prove.py /tmp/prove.py
cat > /tmp/p.py <<'PY'
import sys, json, time, http.client
sys.argv = ["x", "reader", "secret"]
exec(open("/tmp/prove.py").read().split('A = {"Authorization"')[0])
A = {"Authorization": "Bearer " + t["access_token"], "Accept": "application/json", "Content-Type": "application/json"}
open("/tmp/token","w").write(t["access_token"])
for u in ["https://arxiv.org/html/2603.18161v2", "https://arxiv.org/html/2603.18161v1"]:
    s,h,d = req("POST", "/api/bookmarks", json.dumps({"url":u,"labels":["x3"]}).encode(), A); print("add", u, s, h.get("bookmark-id"), d[:200])
for i in range(120):
    s,h,d = req("GET", "/api/bookmarks?limit=5", None, A); l=json.loads(d)
    if len(l)==2 and all(b["state"]!=2 for b in l): break
    time.sleep(1)
print("loaded after", i)
for b in l:
    print(json.dumps({k:b.get(k) for k in ("id","title","state","type","document_type","has_article","site_name","authors","lang","word_count","labels","errors")}, ensure_ascii=False)[:900])
s,h,d = req("GET", "/api/bookmarks/"+l[0]["id"], None, A); j=json.loads(d); j.pop("description",None); print("DETAIL", json.dumps(j)[:3000])
print("HEAD", [ (s,{k:v for k,v in h.items()}) for s,h,d in [req("HEAD", "/api/bookmarks/"+l[0]["id"]+"/article.epub", None, A)]])
json.dump([b["id"] for b in l], open("/tmp/ids","w"))
PY
python3 /tmp/p.py
T=$(cat /tmp/token)
for id in $(python3 -c 'import json;print(*json.load(open("/tmp/ids")))'); do
  curl -sS -o /tmp/$id.epub -D - -H "Authorization: Bearer $T" -w 'code %{http_code} first %{time_starttransfer} total %{time_total} size %{size_download}\n' http://127.0.0.1:8000/api/bookmarks/$id/article.epub
  unzip -lv /tmp/$id.epub | awk '{print $1,$2,$3,$NF}' | tail -60; unzip -tq /tmp/$id.epub
  unzip -p /tmp/$id.epub 'OEBPS/Text/*' > /tmp/$id.html; ls -l /tmp/$id.html; grep -o '<[a-zA-Z:]*' /tmp/$id.html | sort | uniq -c | sort -rn | head -40
  python3 - <<PY
import socket
s=socket.create_connection(("127.0.0.1",8000)); s.sendall(b"GET /api/bookmarks/$id/article.epub HTTP/1.1\r\nHost: x\r\nAuthorization: Bearer $T\r\nConnection: close\r\n\r\n")
b=b""
while True:
    c=s.recv(65536)
    if not c: break
    b+=c
h,_,r=b.partition(b"\r\n\r\n"); print(h.decode()); n=[]
while r:
    l,_,r=r.partition(b"\r\n"); k=int(l,16); n.append(k)
    if not k: break
    r=r[k+2:]
print("chunks",len(n),"max",max(n),"first",n[:12],"last",n[-6:])
PY
done
docker logs readeck 2>&1 | tail -40 | cut -c1-400
