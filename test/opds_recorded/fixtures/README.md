# Saved catalog responses

Real answers from public OPDS catalogs, saved on December 22, 2026 with the
X3's request headers by the `Capture catalog responses` workflow
(`scripts/capture_opds_fixtures.py`). Each is `<name>.body` with the address,
status and content type in `<name>.json`. Some are renamed after what they
show. Bodies of refusals (401, 403, 404) are left empty: only the status
matters to the reader, and those pages carry one-time tokens.

| Catalog | What it answered |
| --- | --- |
| `gutenberg` | Feeds, a search, a book's page and the start of a download. The search description its feeds link is a 404. |
| `standard-ebooks` | 401: the OPDS catalog is for Patrons Circle members, who sign in with their email. |
| `gallica` | 403: a Cloudflare page that asks for a browser. |

Gutenberg's book data is free to reuse. To save new ones, run the workflow
from the Actions tab and read what it puts on the `catalog-captures` branch
before copying any of it here.
