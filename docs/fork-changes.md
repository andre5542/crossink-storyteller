---
title: Fork Changes
nav_order: 7.6
---

# What this fork adds to CrossInk

This fork is [CrossInk](https://github.com/uxjulia/CrossInk) with
[Storyteller](https://storyteller-platform.dev/docs/welcome) support. This page
sums up what it adds; the [changelog](https://github.com/andre5542/crossInk-storyteller/blob/main/CHANGELOG.md)
has every change, and [Storyteller](storyteller.md) has the set-up steps.

Each feature says the first build that has it. **2.0.0.52** is the stable
release (tested on an X3). Builds marked **Nightly** are pre-releases that
have only run in the simulator so far. Open pull requests are not in any build.
Screenshots come from the simulator with test data.

## Storyteller sync

- **Reading position** with a Storyteller server, shared with the Storyteller
  app, its read-aloud player, the Kindle plugin and the web reader. Positions
  go through as KOReader XPointers. Works with Storyteller 3 (upstream's beta)
  or the [Storyteller fork](https://github.com/andre5542/storyteller). (2.0.0.52)
- **Link with code**: the reader shows an address, a short code and a QR code
  to approve from a phone, so no password is stored on it. (2.0.0.52)
- **KOReader-style sync settings**: what to do when the server is ahead or
  behind (`Silently`, `Prompt`, `Never`), `Fetch Progress` and `Push Progress`
  in the reader menu, `Auto Sync` when a book opens or closes, and
  `Also on Power On/Off` to sync on the power button. (2.0.0.52)
- **Highlights and bookmarks** sync as clippings with `Sync Clippings`, both
  ways, deletions included. Needs the Storyteller fork. (Nightly 2.0.0.56)
- **Reading time** goes to the Storyteller fork's Stats page with
  `Include Stats`. (Nightly 2.0.0.56)

## Storyteller library

`File Transfer > Storyteller` browses the library with no separate OPDS
server to add: Search, Currently Reading, Recently Added, All books,
Collections, Reading status, Series and Authors. (2.0.0.52)

<img src="./images/storyteller/menu.png" height="400" alt="The Storyteller menu: Search, Currently Reading, Recently Added, All books, Collections, Reading status, Series and Authors" />

- **Large libraries**: 25 books a page, a header with the range shown,
  `Go to page`, and `Download all` for the page shown, which keeps going in the
  background while you browse. Books are saved under `/Storyteller/<letter>/`
  so no folder holds the whole library. (2.0.0.52)

<img src="./images/storyteller/list-page.png" height="400" alt="Page 2 of a 10,006-book list, with Previous Page, Download all (25) and Go to page rows" />

- **Book page**: cover, reading status and progress, size and page count,
  series, collections, year, language and tags, with `Prev Book` and
  `Next Book`. Covers on the X3 and X4 need the Storyteller fork, which sends
  JPEG. (2.0.0.52)

<img src="./images/storyteller/book-page.png" height="400" alt="A book page with its cover, status, size, series, year and language, tags and description" />

- **Delete from the reader**: hold Select on a downloaded book, or on the
  `Download all` row to delete that list's downloaded books, after a
  confirmation. (2.0.0.52)

<img src="./images/storyteller/delete-downloaded.png" height="400" alt="The confirmation to delete a list's 8 downloaded books" />

- **Downloads that recover**: a failed download carries on from the part
  already on the card, and shows how much has arrived. (2.0.0.52)

## Updates

- **Online updates from this fork's releases**, with an `Update Channel`
  setting (`Stable` or `Nightly`) and `Retry` when an update fails. See
  [release channels](release-channels.md). (2.0.0.52)

## Other additions

- **Articles** on Home, with the Readeck plugin installed: downloaded articles
  in their own list, apart from the books, with archiving from the list, the
  reader menu and the last page. **Sync** downloads the articles with the tags you
  choose, sends what was waiting and can remove what you archived in Readeck. The
  sign-in to Readeck starts from your
  Storyteller address, username and password. See
  [the Readeck example](sd-plugins.md#example-articles-saved-in-readeck).

<img src="./images/articles/list.png" height="400" alt="Articles: Download articles, then two articles with how far one was read" />
<img src="./images/articles/sign-in.png" height="400" alt="Sign in to Readeck: address, username, password, Sign In, and Use a code instead" />

- **Other Firmware** in `Settings > System`: download eenk (interactive
  stories), CrossPet or Typewriter (a text editor for Bluetooth keyboards), or
  use a `.bin` file of your own, and run it from the reader's spare slot without
  removing CrossInk. Hold the front Right button while turning the reader on to
  come back. See [Other Firmware](other-firmware.md).

<img src="./images/other-firmware/list.png" height="400" alt="Other Firmware: eenk installed, CrossPet and Typewriter not downloaded, and a file on the SD card" />
<img src="./images/other-firmware/detail.png" height="400" alt="eenk on the SD card, with Start and Update, and how to come back to CrossInk" />

- **Self-test** in `Settings > System > Advanced`: Wi-Fi, the SD card's speed,
  the Storyteller server and `storyteller.local`, free memory and the battery,
  saved to `/crossink-selftest.txt`. (Nightly 2.1.0.61)
- **Battery Current** in the same menu shows what the X3's fuel gauge measures.
  (2.0.0.52)

<img src="./images/storyteller/advanced-settings.png" height="400" alt="Settings, System, Advanced: Online Updates, Update Channel, Battery Current and Self-test" />

- **Clipping Hold Moves By** (`Word`, `Line`, `Paragraph` or `Page`) sets how
  far a held button moves while selecting a clipping. (2.0.0.52)

<img src="./images/storyteller/clipping-paragraph.png" height="400" alt="A clipping selection that ends at the end of a paragraph" />

- **Full-Page Image**, a shortcut that shows the page's largest picture as big
  as the screen allows. (2.0.0.52)

<img src="./images/storyteller/full-page-image.png" height="400" alt="A test picture shown full width" />

- **Add Server** in the OPDS list offers KOReader's catalogs (Project
  Gutenberg, Standard Ebooks, Gallica and others) in one step. (2.0.0.52)
- Language packs from this fork's releases.

## For developers

- A regression suite that every pull request and release must pass: the
  firmware runs in the simulator with the X3/X4's memory and network limits
  (`tools/regression/`, [simulator device limits](simulator-device-limits.md)).
- A USB test rig for a real X3/X4 (`tools/device-rig`).
