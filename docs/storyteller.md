---
title: Storyteller
nav_order: 7.5
---

# Storyteller

[Storyteller](https://storyteller.sh/docs/welcome) is a self-hosted server that lines up ebooks with their audiobooks. CrossInk can browse and download your Storyteller library, and it shares your reading position with Storyteller's phone app.

This fork is tested on an Xteink X3. The other readers only ran in the simulator.

## Which server you need

| Server | Library | Reading position | Highlights, bookmarks, and reading time |
|---|---|---|---|
| [My Storyteller fork](https://github.com/andre5542/storyteller#server-changes) | Yes | Yes | Yes |
| Storyteller 3 beta | Yes | Yes | No, they stay on the reader |
| Storyteller 2.14 and older | Yes | No | No, they stay on the reader |

With a server that is not my fork, sync can fail for a book that only has a read-aloud copy.

## Set up

1. Open `Settings > System > Sync Server` and set `Server Type` to `Storyteller`.
2. In `Sync Server URL`, enter the address, for example `http://192.168.1.20:8001`. If you leave it empty, the reader uses `http://storyteller.local:8001`.
3. Choose `Link with code`. The reader shows an address, a code, and a QR code. On your phone or computer, sign in to Storyteller, open the address, and enter the code.
4. The reader asks if it can sync by itself. `Turn on` starts `Auto Sync`, `Reading Stats`, and `Clippings`.

The link lasts 30 days. When it expires, choose `Link with code` again. If you change the server or the account, you must also link again.

You can use your `Username` and `Password` instead of a code. Do this if the server is older than Storyteller 2.12.0 beta 3, which cannot link by code. `Authenticate` tests the account.

## Browse and download

Open `File Transfer > Storyteller`. Select a book to see its cover, details, and description, then choose `Download`. When it is done, the reader offers to open the book.

- Lists show 25 books a page. To jump to a page, use `Go to page`.
- `Download all` downloads the books on the page that you see. You can browse other lists while it works. If you leave the library, the downloads pause, and `Resume downloads` continues them.
- If a book has an ebook and a read-aloud, the reader downloads the ebook. It skips books that have no ebook.
- To delete a downloaded book, hold Select on it. To delete all the downloaded books of a page, hold Select on `Download all`.

The books go in `/Storyteller/<letter>/`, for example `/Storyteller/A/Ada Reed - Title.epub`, because large folders are slow on an SD card. If you set a download folder in the OPDS settings, the reader uses that folder instead. It also finds the books that you already copied to the top folder of the card.

### Covers

The X4 Classic shows covers in lists and on the book's page. The X3 and X4 show them only on the book's page, and only with my Storyteller fork, because they cannot read the WebP covers that other Storyteller servers send. The other readers show no Storyteller covers.

If a cover is missing, `/.crosspoint/download_log.txt` on the card says why.

## Sync

`Auto Sync` in `Settings > System > Sync Server` syncs a book when you open it, when you leave it, or both. To sync by hand, use `Fetch Progress` or `Push Progress` in the reader menu, or `File Transfer > Sync Books`. [Reading Stats Sync](reading-stats-sync.md#progress-and-stats-together) explains what happens when two devices are at different places.

- The reader knows the books that it downloaded from Storyteller. It finds other copies by their title.
- If your copy does not have the chapter that another device sends, the reader uses the percentage instead.
- When you sync a new book, Storyteller marks it as Reading. At 98% or more, it marks it as Read.

With my Storyteller fork, two more settings in `What to Sync` do something:

- `Clippings` sends your clippings and bookmarks, and gets the highlights and bookmarks from your other devices. If you delete one, it goes away everywhere. Notes stay on the other devices. The reader lists highlights from other devices, but does not mark them on the page.
- `Reading Stats` sends the time that you read to Storyteller's Stats page.

## HTTPS

If your server has an `https://` address, enter it in `Sync Server URL`. The connection is then encrypted, but by default the reader accepts any certificate. To make sure that it only talks to your server:

1. Get the certificate of the authority that signed your server's certificate, as a PEM file. For Caddy with `tls internal`, it is `pki/authorities/local/root.crt` in Caddy's data folder. For a self-signed certificate, it is the certificate itself. Never copy a private key.
2. Save it as `sync-server-ca.pem` in the top folder of the SD card. The limit is 8 KB.
3. Restart the reader, then run `Settings > System > Advanced > Self-test`. The server's row says `certificate checked`.

![Self-test with a good certificate, and with one that does not match](images/storyteller/https-self-test.png)

The reader then sends nothing to a server whose certificate is wrong or expired. The address must be a name in the certificate, such as `storyteller.local`, and not an IP address. To go back, delete the file and restart the reader.

This only protects the sync server. Other catalogs, plugins, and fonts are not affected.

## If something fails

| Problem | Try |
|---|---|
| `Storyteller` is not in `File Transfer` | Set `Server Type` to `Storyteller` and sign in first. |
| The link address does not open on the phone | Make sure that the phone is on the same network as the reader. |
| The reader cannot reach the server | Run `Settings > System > Advanced > Self-test`. It also shows if the reader refused the certificate. |
| The book is not in your Storyteller library | Download it from the Storyteller menu, or give both copies the same title. |
| Your Storyteller link has expired | Choose `Link with code` again. |
