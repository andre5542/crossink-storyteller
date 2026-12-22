#!/usr/bin/env python3
"""Save a few real responses from a public OPDS catalog as test fixtures.

The requests copy what the X3 sends (src/network/OpdsCatalogClient.h and
src/util/BuildInfo.cpp): the same Accept, Accept-Encoding and User-Agent
headers, redirects followed one hop at a time, and no login. Each response is
written as <name>.body next to <name>.json, which records the address asked
for, every redirect hop, the status, the content type and the time. Cookies
and every other response header are left out, so nothing tied to a visit is
kept.

It is a short browse, not a crawl: the root feed, two of its sections, one
next page, any feed named with --extra, the search description and one
search, one book entry, and the first bytes of one book download. A refused
or failed request is saved as it came and never retried. Requests are spaced out, as the catalogs'
own rules for OPDS clients ask.

    python3 scripts/capture_opds_fixtures.py gutenberg https://www.gutenberg.org/ebooks.opds/ \
        --search dickens --out test/opds_recorded/fixtures

Run by .github/workflows/capture-catalogs.yml; it uses only the standard
library so a runner needs nothing installed.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET
from datetime import datetime, timezone
from pathlib import Path

USER_AGENT = "CrossInk/2.1.0 (ESP32; https://github.com/andre5542/crossInk-storyteller)"
ACCEPT = "application/opds+json, application/atom+xml;profile=opds-catalog, */*"
ATOM = "{http://www.w3.org/2005/Atom}"
OPENSEARCH = "{http://a9.com/-/spec/opensearch/1.1/}"
MAX_REDIRECTS = 5
MAX_BODY = 2 * 1024 * 1024  # bigger than any page the X3 would read
DOWNLOAD_PREVIEW = 64  # bytes of a book kept: enough to see a ZIP or an HTML page
DELAY_S = 2.0


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):  # noqa: D401 - urllib hook
        return None


_opener = urllib.request.build_opener(_NoRedirect)


def fetch(url: str, accept: str | None = None, preview_only: bool = False) -> dict:
    """GET `url`, following redirects by hand so each hop is recorded."""
    hops = []
    current = url
    for _ in range(MAX_REDIRECTS + 1):
        headers = {"User-Agent": USER_AGENT, "Accept": accept or ACCEPT, "Accept-Encoding": "identity"}
        if preview_only:
            headers["Range"] = f"bytes=0-{DOWNLOAD_PREVIEW - 1}"
        request = urllib.request.Request(current, headers=headers)
        try:
            response = _opener.open(request, timeout=30)
            status = response.status
        except urllib.error.HTTPError as error:
            response = error
            status = error.code
        except (urllib.error.URLError, TimeoutError, OSError) as error:
            return {"url": url, "hops": hops, "final_url": current, "error": str(error), "body": b""}
        content_type = response.headers.get("Content-Type", "")
        location = response.headers.get("Location")
        if status in (301, 302, 303, 307, 308) and location:
            hops.append({"url": current, "status": status, "location": location})
            response.close()
            current = urllib.parse.urljoin(current, location)
            time.sleep(DELAY_S / 2)
            continue
        # A page sent in place of the book is kept whole: it says why.
        limit = DOWNLOAD_PREVIEW if preview_only and "html" not in content_type else MAX_BODY
        body = response.read(limit)
        response.close()
        return {
            "url": url,
            "hops": hops,
            "final_url": current,
            "status": status,
            "content_type": content_type,
            "www_authenticate": response.headers.get("WWW-Authenticate"),
            "server": response.headers.get("Server"),
            "content_length": response.headers.get("Content-Length"),
            "content_range": response.headers.get("Content-Range"),
            "body": body,
            "truncated": len(body) >= limit,
        }
    return {"url": url, "hops": hops, "final_url": current, "error": "too many redirects", "body": b""}


def links(body: bytes, base: str) -> list[dict]:
    """Links of an Atom feed (feed and entries), or [] for anything else."""
    try:
        root = ET.fromstring(body)
    except ET.ParseError:
        return []
    found = []
    for element in root.iter(f"{ATOM}link"):
        href = element.get("href")
        if not href:
            continue
        found.append(
            {
                "rel": element.get("rel") or "alternate",
                "type": (element.get("type") or "").lower(),
                "href": urllib.parse.urljoin(base, href),
            }
        )
    return found


def opensearch_template(body: bytes) -> str | None:
    try:
        root = ET.fromstring(body)
    except ET.ParseError:
        return None
    for element in root.iter(f"{OPENSEARCH}Url"):
        if "atom" in (element.get("type") or "") and element.get("template"):
            return element.get("template")
    return None


def save(out: Path, name: str, result: dict) -> None:
    out.mkdir(parents=True, exist_ok=True)
    body = result.pop("body")
    meta = {"captured_at": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"), "user_agent": USER_AGENT}
    meta.update(result)
    meta["body_bytes"] = len(body)
    (out / f"{name}.body").write_bytes(body)
    (out / f"{name}.json").write_text(json.dumps(meta, indent=2) + "\n")
    print(f"{name}: {meta.get('status', meta.get('error'))} {meta.get('content_type', '')} {len(body)} bytes")


def is_feed(link: dict) -> bool:
    return link["type"].startswith("application/atom+xml") or link["type"].startswith("application/opds+json")


def is_epub(link: dict) -> bool:
    """A book download: an OPDS acquisition link, or an Atom enclosure."""
    return link["type"] == "application/epub+zip" and (
        link["rel"].startswith("http://opds-spec.org/acquisition") or link["rel"] == "enclosure"
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("catalog", help="folder name, e.g. gutenberg")
    parser.add_argument("root", help="the catalog address the X3 opens")
    parser.add_argument("--search", help="a search term to try, if the catalog offers search")
    parser.add_argument("--extra", action="append", default=[], help="name=url of another feed to save")
    parser.add_argument("--out", default="test/opds_recorded/fixtures")
    parser.add_argument("--user-agent", help="send another client's User-Agent (Storyteller's server sends 'Storyteller')")
    parser.add_argument("--accept", help="send another client's Accept header for feeds")
    args = parser.parse_args()
    global USER_AGENT, ACCEPT
    USER_AGENT = args.user_agent or USER_AGENT
    ACCEPT = args.accept or ACCEPT
    out = Path(args.out) / args.catalog

    root = fetch(args.root)
    root_body = root["body"]
    root_url = root["final_url"]
    save(out, "root", dict(root))
    feed_links = links(root_body, root_url)

    def visit(name: str, url: str, **kwargs) -> dict:
        time.sleep(DELAY_S)
        result = fetch(url, **kwargs)
        kept = dict(result)
        save(out, name, result)
        return kept

    sections = [l for l in feed_links if is_feed(l) and l["rel"] not in ("self", "start", "up", "search", "next")]
    pages = []
    for index, link in enumerate(sections[:2], 1):
        pages.append(visit(f"section-{index}", link["href"]))

    nexts = [l for l in feed_links if l["rel"] == "next"]
    for page in pages:
        nexts += [l for l in links(page["body"], page["final_url"]) if l["rel"] == "next"]
    if nexts:
        visit("next-page", nexts[0]["href"])

    for extra in args.extra:
        name, _, url = extra.partition("=")
        pages.append(visit(name, url))

    all_links = feed_links + [l for page in pages for l in links(page["body"], page["final_url"])]
    search = next((l for l in all_links if l["rel"] == "search"), None)
    if search and args.search:
        template = search["href"] if "{searchTerms}" in search["href"] else None
        if template is None:
            description = visit("search-description", search["href"], accept="application/opensearchdescription+xml, */*")
            template = opensearch_template(description["body"])
            if template:
                template = urllib.parse.urljoin(description["final_url"], template)
        if template:
            query = urllib.parse.quote(args.search)
            filled = template.replace("{searchTerms}", query)
            # Optional OpenSearch parameters ({startPage?} and the like) are left empty.
            filled = re.sub(r"\{[^}]*\}", "", filled)
            visit("search-results", filled)

    book_page = None
    acquisition = None
    for page in [root] + pages:
        for link in links(page["body"], page["final_url"]):
            if acquisition is None and is_epub(link):
                acquisition = link
            if book_page is None and link["rel"] == "subsection" and is_feed(link) and re.search(r"/\d+", urllib.parse.urlparse(link["href"]).path):
                book_page = link
    if acquisition is None and book_page is not None:
        entry = visit("book-entry", book_page["href"])
        acquisition = next(
            (l for l in links(entry["body"], entry["final_url"]) if is_epub(l)),
            None,
        )
    if acquisition is not None:
        visit("download-start", acquisition["href"], accept="application/epub+zip, */*", preview_only=True)

    return 0


if __name__ == "__main__":
    sys.exit(main())
