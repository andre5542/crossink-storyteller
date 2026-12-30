---
title: Fork Changes
nav_order: 7.6
---

# What this fork adds to CrossInk

This page lists the differences from [CrossInk](https://github.com/uxjulia/CrossInk). The number is the first build that has the feature. 2.0.0.52 is the stable release, tested on an X3. The later builds are Nightlies, which are not tested on a device yet unless this page says so. The [changelog](https://github.com/andre5542/crossink-storyteller/blob/main/CHANGELOG.md) has every change.

The pictures come from the simulator, with test books.

## Storyteller

[Storyteller](storyteller.md) explains how to use these.

- Your reading position syncs with a Storyteller server, and so with its phone app, its web reader, and the Kindle. (2.0.0.52)
- You link the reader with a code or a QR code, so it does not store your password. (2.0.0.52)
- The sync settings work as in KOReader: you choose what happens when the server is ahead or behind, and if a book syncs when you open or close it. (2.0.0.52)
- Highlights and bookmarks sync with the [Storyteller fork](https://github.com/andre5542/storyteller) (2.0.0.53), and so does your reading time (2.0.0.56).
- The reader can make sure that an `https://` server is yours. (2.1.0.65)
- `Undo Sync Choice` goes to the other place if you chose the wrong one. (2.1.0.71)

`File Transfer > Storyteller` shows your library, with search, collections, series, authors, and reading status. (2.0.0.52)

<img src="./images/storyteller/menu.png" height="400" alt="The Storyteller menu: Search, Currently Reading, Recently Added, All books, Collections, Reading status, Series and Authors" />
<img src="./images/storyteller/list-page.png" height="400" alt="Page 2 of a 10,006-book list, with Previous Page, Download all (25) and Go to page rows" />
<img src="./images/storyteller/book-page.png" height="400" alt="A book page with its cover, status, size, series, year and language, tags and description" />
<img src="./images/storyteller/delete-downloaded.png" height="400" alt="The confirmation to delete a list's 8 downloaded books" />

`Download all` works while you browse, and a download that fails continues from the part that is already on the card. (2.0.0.52)

## Articles

With the Readeck plugin, `Articles` on Home lists the web articles that you saved, apart from your books. You can archive them on the reader. This works on a real X3. (2.1.0.72)

`Sync` downloads the articles with the tags that you choose. (2.1.0.74)

[Plugins](sd-plugins.md#example-articles-saved-in-readeck) explains both.

<img src="./images/articles/list.png" height="400" alt="Articles: Download articles, then two articles with how far one was read" />
<img src="./images/articles/sync-options.png" height="400" alt="Sync options: Sync now, Remove archived articles, and Readeck's tags, one of them on" />

## Other firmware

`Settings > System > Other Firmware` runs a second firmware from the reader's spare slot, such as the interactive story player eenk. CrossInk stays installed. [Other Firmware](other-firmware.md) explains how to go back and what can go wrong. (2.1.0.66)

<img src="./images/other-firmware/list.png" height="400" alt="Other Firmware: eenk installed, CrossPet and Typewriter not downloaded, and a file on the SD card" />
<img src="./images/other-firmware/detail.png" height="400" alt="eenk on the SD card, with Start and Update, and how to come back to CrossInk" />

## Smaller additions

- `Check for Updates` installs this fork's releases, and `Update Channel` chooses Stable or Nightly. See [Release channels](release-channels.md). (2.0.0.52)
- `Self-test` in `Settings > System > Advanced` tests the Wi-Fi, the SD card, the server, the memory, and the battery. It saves the result in `/crossink-selftest.txt`. (2.1.0.61)
- `Battery Current` in the same menu shows what the X3's battery chip measures. (2.0.0.52)
- `Clipping Hold Moves By` sets how far a held button moves when you select a clipping: a word, a line, a paragraph, or a page. (2.0.0.52)
- `Full-Page Image`, a shortcut, shows the largest picture of the page as big as the screen allows. (2.0.0.52)
- `Add Server` in the OPDS list offers Project Gutenberg, Standard Ebooks, Gallica, and other catalogs. (2.0.0.52)
- The language packs come from this fork's releases.

<img src="./images/storyteller/advanced-settings.png" height="400" alt="Settings, System, Advanced: Online Updates, Update Channel, Battery Current and Self-test" />
<img src="./images/storyteller/clipping-paragraph.png" height="400" alt="A clipping selection that ends at the end of a paragraph" />
<img src="./images/storyteller/full-page-image.png" height="400" alt="A test picture shown full width" />

## For developers

- Every pull request and release must pass a [regression suite](https://github.com/andre5542/crossink-storyteller/tree/main/tools/regression). It runs the firmware in the simulator with the [memory and network limits of an X3](simulator-device-limits.md).
- A [test rig](https://github.com/andre5542/crossink-storyteller/tree/main/tools/device-rig) presses the buttons of a real X3 or X4 over USB.
