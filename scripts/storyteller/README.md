# Storyteller test kit

These tools test CrossInk's Storyteller support in the simulator. `../mock_storyteller_server.py` is a small stand-in for the server, and its `--help` lists the problems that it can imitate. While it runs, these commands expire the reader's link, and give a book a new id:

```bash
curl -X POST http://127.0.0.1:8001/mock/expire-tokens
curl -X POST http://127.0.0.1:8001/mock/reimport/<uuid>
```

The files in this folder are for a real Storyteller.

| File | Use |
|---|---|
| `make_test_books.py OUT` | Makes three simple EPUBs. |
| `make_more_books.py OUT` | Makes 55 more books, with a Unicode title, a book with no author, and a read-aloud. |
| `make_cover_books.py OUT` | Makes 8 books with JPEG covers. It needs Pillow. |
| `start_dev_server.sh` | Starts Storyteller's development server on port 8001. Set `STORYTELLER_DIR`. |
| `create_admin.ts` | Creates the first admin, `reader` with the password `secret`. |
| `approve_device.ts CODE [deny]` | Approves or refuses a `Link with code` request. |
| `slow_proxy.py PORT [DELAY] [--rate KBPS] [--drop-at F]` | Makes the connection slow, or cuts the first large download. |
| `simrun.sh` | Runs the simulator with a script of keys. The top of the file explains it. |
| `mdns-lwip-check/` | Tests that the reader's network code accepts the mDNS answers of the phone relay. |

## Run a real Storyteller without Docker

1. Use Node 24 and Yarn 4.18.
2. Run `ONNXRUNTIME_NODE_INSTALL=skip yarn workspaces focus @storyteller/web`. If a proxy blocks nodejs.org, set `npm_config_nodedir` to your Node folder.
3. Build every package in `libraries/` with `yarn workspace @storyteller/<name> build`. `yarn dev:libs` only builds two of them, and the progress API needs more.
4. If you do not need the web reader, put a script named `readium` on your `PATH` that runs `exec sleep infinity`.
5. Load `applications/web/.env.development`, then run `start_dev_server.sh`. To import thousands of books, first set `NODE_OPTIONS=--max-old-space-size=2048`.
6. Run `create_admin.ts`.
7. Add a folder with `POST /api/v2/import-rules {"kind":"watch","path":...}`, then call `POST /api/v2/books/scan`.

Put this file on the simulated SD card as `/.crosspoint/koreader.json`:

```json
{"cfgVersion":3,"username":"reader","password":"secret","serverUrl":"http://127.0.0.1:8001","serverType":3,"matchMethod":0,"sendMetadata":true,"syncBehavior":0}
```

Then run the simulator with `CROSSINK_SIM_LIVE_OPDS=1` and open `File Transfer > Storyteller`.

To test `Link with code`, leave the username and the password empty and copy a `wifi.json` file into `.crosspoint/`. The simulator writes `Link code XXXX-XXXX` in its log, and `approve_device.ts XXXX-XXXX` approves it.

## Know the simulator

- `pio run -e simulator` shows JPEG and PNG covers, as the X3 and X4 do. `simulator-webp` also shows WebP, as the X4 Classic does.
- The simulator loses the keys that you send while the firmware waits for the network. Hold a key for 200 to 300 ms, and wait a few seconds after something loads.
- `Link with code`, `Authenticate`, and `Sync Book` restart the reader. Put the keys for after the restart in `CROSSPOINT_SIM_INPUT_SCRIPT_AFTER_REBOOT`.
- The reader menu opens on the tab that you used last.

## Know the server

- Upstream Storyteller sends every cover as WebP or AVIF. The [fork](https://github.com/andre5542/storyteller) sends JPEG to readers that ask for it.
- Upstream gives an error 500 for the ebook position of a book that only has a read-aloud. The fork gives a 404.
- A linked device gets a token for 30 days. A server that starts with `-H 0.0.0.0` can show that address for the link, so the firmware shows the address that it used.
- OPDS lists each format of a book as its own entry with the same `urn:uuid`.
