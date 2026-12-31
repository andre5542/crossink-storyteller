#!/usr/bin/env python3
"""Generate the deterministic synced-highlights fixture EPUB.

A short chapter and a long one (59 pages at the default text size). Every
paragraph has its own number, a refrain comes back in every sixth paragraph,
and the marked passages stand once each, one of them about two thirds into the
long chapter and running over a paragraph break.
"""

from pathlib import Path
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile, ZipInfo


OUTPUT = Path(__file__).with_name("synced-highlights.epub")
FIXED_TIME = (2026, 1, 1, 0, 0, 0)

NUMBERS = ["first", "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth", "ninth", "tenth", "eleventh",
           "twelfth"]
PLACES = ["the old mill", "the lower bridge", "the salt barn", "the ferry steps", "the chapel wall"]
ACTIONS = ["counted the empty boats", "mended a torn net", "read the tide table aloud", "carried water uphill",
           "wrote two short letters", "listened for the evening train", "swept sand from the doorway"]
WEATHER = ["The wind came from the north.", "Rain had darkened the stones.", "The fog lifted before noon.",
           "Nothing moved on the water."]
REFRAIN = "The bell rang twice and nobody came."

FIRST_PAGE = "Ines counted the masts twice before she spoke."
LANTERN = "A lantern swung behind the third window, and for the first time since March the dog did not bark."
AFTER_LANTERN = "The keeper wrote the hour down"


def paragraph(number: int) -> str:
    sentences = []
    for i in range(5):
        k = number * 5 + i
        sentences.append(f"On the {NUMBERS[k % 12]} day of week {number} someone near {PLACES[k % 5]} "
                         f"{ACTIONS[(k * 3 + number) % 7]}. {WEATHER[(k + number) % 4]}")
    if number % 6 == 0:
        sentences.insert(3, REFRAIN)
    return " ".join(sentences)


def long_chapter() -> str:
    paragraphs = [paragraph(n) for n in range(1, 61)]
    paragraphs[38] += " " + LANTERN
    paragraphs[39] = AFTER_LANTERN + ", as he had done every night. " + paragraphs[39]
    return "\n".join(f"<p>{text}</p>" for text in paragraphs)


def page(title: str, body: str) -> str:
    return f"""<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml" lang="en">
<head><meta charset="UTF-8"/><title>{title}</title></head>
<body>
<h1>{title}</h1>
{body}
</body>
</html>
"""


FILES = {
    "META-INF/container.xml": """<?xml version="1.0" encoding="UTF-8"?>
<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">
  <rootfiles>
    <rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/>
  </rootfiles>
</container>
""",
    "OEBPS/content.opf": """<?xml version="1.0" encoding="UTF-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="book-id">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:identifier id="book-id">crossink-synced-highlights</dc:identifier>
    <dc:title>Synced Highlights</dc:title>
    <dc:language>en</dc:language>
    <meta property="dcterms:modified">2026-01-01T00:00:00Z</meta>
  </metadata>
  <manifest>
    <item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>
    <item id="harbour" href="harbour.xhtml" media-type="application/xhtml+xml"/>
    <item id="weeks" href="weeks.xhtml" media-type="application/xhtml+xml"/>
  </manifest>
  <spine>
    <itemref idref="harbour"/>
    <itemref idref="weeks"/>
  </spine>
</package>
""",
    "OEBPS/nav.xhtml": """<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops" lang="en">
<head><meta charset="UTF-8"/><title>Contents</title></head>
<body>
  <nav epub:type="toc"><ol>
    <li><a href="harbour.xhtml">The harbour</a></li>
    <li><a href="weeks.xhtml">Sixty weeks</a></li>
  </ol></nav>
</body>
</html>
""",
    "OEBPS/harbour.xhtml": page("The harbour", f"<p>Fog lay over the harbour until ten. {FIRST_PAGE} There was one "
                                "too many, and it carried no lamp.</p>\n<p>“Go home,” said the harbour master. "
                                "“Count them again tomorrow.”</p>"),
    "OEBPS/weeks.xhtml": page("Sixty weeks", long_chapter()),
}


def write(archive: ZipFile, files: dict) -> None:
    for name, text in {"mimetype": "application/epub+zip", **files}.items():
        info = ZipInfo(name, FIXED_TIME)
        info.compress_type = ZIP_STORED if name == "mimetype" else ZIP_DEFLATED
        info.external_attr = 0o100644 << 16
        archive.writestr(info, text.encode("utf-8"))


def main() -> None:
    with ZipFile(OUTPUT, "w") as archive:
        write(archive, FILES)
    print(f"wrote {OUTPUT}")


if __name__ == "__main__":
    main()
