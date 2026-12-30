#!/usr/bin/env python3
"""Generate the deterministic legacy-footnotes fixture EPUB.

Its endnotes are marked the way books converted from older HTML do it, with
<a name="..."> instead of an id. There are enough notes to fill several pages,
and each one opens with a unique word, so a test can tell whether the reader
opened the note that was picked or only the start of the notes.
"""

from pathlib import Path
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile, ZipInfo

OUTPUT = Path(__file__).with_name("legacy-footnotes.epub")
FIXED_TIME = (2026, 1, 1, 0, 0, 0)

LEADS = ("Amber Basalt Cedar Damson Ebony Fennel Garnet Hazel Indigo Juniper Kelp Lichen "
         "Marble Nutmeg Onyx Pumice Quartz Rowan").split()
FILLER = ("is the word this note opens with, and the rest of the note is here to take up room on the page, "
          "so that the notes run over several pages and a later one is not on the first of them")

PAGE = """<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml" lang="en">
<head><meta charset="UTF-8"/><title>{title}</title></head>
<body>
{body}
</body>
</html>
"""


def reference(number: int) -> str:
    return f'<a name="_ednref{number}" href="notes.xhtml#_edn{number}">[{number}]</a>'


def note(number: int, lead: str) -> str:
    return f'<p><a name="_edn{number}" href="chapter.xhtml#_ednref{number}">[{number}]</a> {lead} {FILLER}.</p>'


CHAPTER = PAGE.format(title="Chapter", body="\n".join([
    "<h1>Harbour</h1>",
    f"<p>The first sentence has a note{reference(1)} and so has the second, much later in the list"
    f"{reference(17)}. Nothing else happens in this chapter.</p>",
]))
NOTES = PAGE.format(title="Notes", body="\n".join(
    ["<h1>Notes</h1>"] + [note(i, lead) for i, lead in enumerate(LEADS, 1)]))

FILES = {
    "META-INF/container.xml": """<?xml version="1.0" encoding="UTF-8"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
<rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles>
</container>
""",
    "OEBPS/content.opf": """<?xml version="1.0" encoding="UTF-8"?>
<package version="3.0" xmlns="http://www.idpf.org/2007/opf" unique-identifier="uid">
<metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
<dc:identifier id="uid">urn:uuid:5b0f5c8e-0c0a-4f0e-9d57-1f3a5d7c9b11</dc:identifier>
<dc:title>Legacy footnotes</dc:title><dc:creator>CrossInk tests</dc:creator><dc:language>en</dc:language>
<meta property="dcterms:modified">2026-01-01T00:00:00Z</meta>
</metadata>
<manifest>
<item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>
<item id="chapter" href="chapter.xhtml" media-type="application/xhtml+xml"/>
<item id="notes" href="notes.xhtml" media-type="application/xhtml+xml"/>
</manifest>
<spine><itemref idref="chapter"/><itemref idref="notes"/></spine>
</package>
""",
    "OEBPS/nav.xhtml": """<?xml version="1.0" encoding="UTF-8"?>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops">
<head><title>Contents</title></head>
<body><nav epub:type="toc"><ol><li><a href="chapter.xhtml">Harbour</a></li><li><a href="notes.xhtml">Notes</a></li></ol></nav></body>
</html>
""",
    "OEBPS/chapter.xhtml": CHAPTER,
    "OEBPS/notes.xhtml": NOTES,
}


def main() -> None:
    with ZipFile(OUTPUT, "w") as book:
        info = ZipInfo("mimetype", FIXED_TIME)
        info.compress_type = ZIP_STORED
        book.writestr(info, "application/epub+zip")
        for name, text in FILES.items():
            info = ZipInfo(name, FIXED_TIME)
            info.compress_type = ZIP_DEFLATED
            book.writestr(info, text)
    print(f"Wrote {OUTPUT}")


if __name__ == "__main__":
    main()
