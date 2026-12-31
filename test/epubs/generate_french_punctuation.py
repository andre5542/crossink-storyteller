#!/usr/bin/env python3
"""Generate the deterministic french-punctuation fixture EPUB.

One page of dialogue with a plain space before ; : ? ! and inside « », as many
French books and web articles have it. The widths of the sentences differ, so
several of these spaces fall at the end of a line.
"""

from pathlib import Path
from zipfile import ZipFile

from generate_synced_highlights import FILES, write

OUTPUT = Path(__file__).with_name("french-punctuation.epub")

TEXT = [
    "Le vieux gardien leva la tête : « Vous avez vu la lampe ? » Personne ne répondit. Il posa sa tasse ; le café "
    "était froid. « Alors, personne ? Pas même toi, Lucie ? »",
    "« Moi ? » dit Lucie. « Je dormais ! » Elle rougit pourtant : la fenêtre était restée ouverte. « Et le "
    "<i>Saint-Aubin</i> ? Est-il rentré ? »",
    "« Pas encore ! Il a du retard ; la brume est épaisse. Tu entends la cloche ? Trois coups : c’est lui ! »",
    "Ils coururent vers le quai. « Attention à la marche ! » cria le gardien. « Quelle marche ? » demanda-t-elle, "
    "trop tard. Le bateau glissait déjà le long du mur : noir, muet, sans une lumière. « Il y a quelqu’un ? »",
    "« Oui ! » répondit une voix. « Vous en avez mis, du temps ! Et cette lampe, alors ? Qui l’a éteinte ? »",
]


def main() -> None:
    page = "\n".join(["<h1>La lampe</h1>"] + [f"<p>{text}</p>" for text in TEXT])
    files = {
        "META-INF/container.xml": FILES["META-INF/container.xml"],
        "OEBPS/content.opf": """<?xml version="1.0" encoding="UTF-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="book-id">
  <metadata xmlns:dc="http://purl.org/dc/elements/1.1/">
    <dc:identifier id="book-id">crossink-french-punctuation</dc:identifier>
    <dc:title>La lampe</dc:title>
    <dc:language>fr</dc:language>
    <meta property="dcterms:modified">2026-01-01T00:00:00Z</meta>
  </metadata>
  <manifest>
    <item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>
    <item id="lampe" href="lampe.xhtml" media-type="application/xhtml+xml"/>
  </manifest>
  <spine>
    <itemref idref="lampe"/>
  </spine>
</package>
""",
        "OEBPS/nav.xhtml": """<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops" lang="fr">
<head><meta charset="UTF-8"/><title>Table</title></head>
<body>
  <nav epub:type="toc"><ol>
    <li><a href="lampe.xhtml">La lampe</a></li>
  </ol></nav>
</body>
</html>
""",
        "OEBPS/lampe.xhtml": f"""<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE html>
<html xmlns="http://www.w3.org/1999/xhtml" lang="fr">
<head><meta charset="UTF-8"/><title>La lampe</title></head>
<body>
{page}
</body>
</html>
""",
    }
    with ZipFile(OUTPUT, "w") as archive:
        write(archive, files)
    print(f"wrote {OUTPUT}")


if __name__ == "__main__":
    main()
