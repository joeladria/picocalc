# Cassetta for PicoCalc

A pocket NetBox browser: a simplified [Cassetta](https://cassetta.dev) for the
[PicoCalc](https://www.clockworkpi.com/) with a Raspberry Pi **Pico 2 W**. It joins Wi-Fi,
connects to a NetBox over HTTPS with an API token, and lets you browse any object the REST API
exposes, on the PicoCalc's 320×320 screen and keyboard.

Written in C on the Pico SDK; see [docs/LANGUAGE.md](docs/LANGUAGE.md) for why (flash and RAM
measured against MicroPython, Rust and BASIC).

```
cassetta netbox.example.com          87%
dmi01-akron-rtr01 (FB-00001)
id             1
device_type    ISR 1111-8P
role           Router
tenant         Dunder-Mifflin, Inc.
platform       Cisco IOS
serial         FDO2231X001
site           DM-Akron
rack           Comms closet
status         Active
...
Enter open/expand  r reload  Esc back
```

## What it does

- **Connect**: Wi-Fi network and password, NetBox URL, and either an API token (v1 or v2
  `nbt_…`) or a username and password, which create a token through
  `/api/users/tokens/provision/` like Cassetta's sign-in. The password is used once and never
  stored. The connection is checked with `/api/status/`, which also gives the NetBox version.
- **Browse**: shortcuts to the common lists (sites, racks, devices, interfaces, cables, prefixes,
  IP addresses, VLANs, VMs, circuits, tenants) and the whole API from `api/` down, plugins
  included: indexes, lists and objects are discovered from the server, not hard-coded.
- **Lists**: 20 rows a page (`?brief=1`), ←/→ to page, `/` to search (NetBox's `q` filter).
- **Objects**: one line per field; related objects (site, rack, device type, tenant…) are links
  you can follow with Enter; choices show their label, tags and lists are joined, custom fields
  show as `cf.<name>`. Empty fields are hidden. Enter on a long value shows it in full.
- **Back** re-reads the previous screen: NetBox stays the only source of truth, nothing is cached.

Not in this version: editing, branching, scanning, traces, rack elevations, maps, multiple
instances. It is read-only.

## Keys

| Key | Where | Does |
|---|---|---|
| ↑ ↓ | everywhere | move |
| Enter | lists, objects | open the row / follow the link / show the full value |
| ← → (PgUp/PgDn) | lists | previous / next page; on objects, scroll a screen |
| `/` | lists | search; Enter applies, Esc cancels |
| Esc / Backspace | lists, objects | back (on a searched list, Esc first clears the search) |
| `r` or F5 | lists, objects | reload |
| F1 | setup | connect |
| Del | setup | clear the field |

## Security

- **Certificates are pinned on first use.** The firmware carries no CA bundle (it would cost
  ~150 KB of flash and a trusted clock). On the first HTTPS connection it shows the server
  certificate's SHA-256 fingerprint; compare it with
  `openssl s_client -connect HOST:443 </dev/null | openssl x509 -noout -fingerprint -sha256`
  and accept. **Nothing — not the token, not a password — is sent until you do.** If the
  certificate later changes, you get a warning and the same choice. Certificate renewals that
  change the key (the Let's Encrypt default) will ask again.
- `http://` URLs work for lab instances; the setup screen warns that the token travels in clear.
- The token, Wi-Fi password, URL and pinned fingerprint are kept in the last 4 KB sector of the
  Pico's flash, unencrypted: anyone holding the device can read them with a debugger or by
  dumping flash. Prefer a token with writes disabled (this app only reads; tokens created
  from a username and password get NetBox's default, which allows writes), and revoke it in
  NetBox if the device is lost. *Settings → Forget this NetBox* erases the sector.

## Build and flash

Needs the Pico SDK 2.1+ with its submodules (`cyw43-driver`, `lwip`, `mbedtls`) and the Arm GNU
toolchain. See the repo's
[Pico SDK wiki page](../../wiki/Setting-Up-the-Pico-SDK-on-Linux-for-Pico-Development.md).

```bash
export PICO_SDK_PATH=/path/to/pico-sdk
cd Code/cassetta_pico
cmake -S . -B build -DCMAKE_BUILD_TYPE=MinSizeRel
cmake --build build -j
# copy build/cassetta_pico.uf2 to the Pico 2 W in BOOTSEL mode (RP2350 drive)
```

The screen and keyboard drivers are shared with `Code/picocalc_helloworld`. Serial output goes
to the PicoCalc's USB-C port at 115200 baud, as for the other PicoCalc firmware.

Measured with `MinSizeRel`, SDK 2.2.0: 405 KB of flash (225 KB of it is the CYW43439 Wi-Fi
firmware), 98 KB of static RAM, ~418 KB of heap left for TLS.

## Tests and the desktop simulator

The NetBox client, parsers and UI are portable C (`core/`) behind a small platform interface
(`core/platform.h`), so they build and run on a desktop too.

```bash
cmake -S host -B build-host && cmake --build build-host
ctest --test-dir build-host --output-on-failure     # unit tests, with ASan/UBSan
./build-host/cassetta_sim                           # the device UI in a terminal (needs OpenSSL)
./build-host/cassetta_sim --keys "<down><down><enter>"   # scripted, prints the final screen
```

The tests replay responses recorded from a real NetBox (`tests/fixtures/<version>/`), sent in
small, odd-sized chunks to exercise the streaming parsers, and drive the UI through setup,
browsing, paging, search, the certificate prompt, token creation and errors. Re-record with:

```bash
NETBOX_URL=http://localhost:8000 NETBOX_TOKEN=nbt_… NETBOX_USER=admin NETBOX_PASSWORD=admin \
  python3 tests/record.py
```

(Cassetta's `dev/netbox/setup.sh` stands up a matching local NetBox with demo data.)

## Layout

| Path | What |
|---|---|
| `core/json_stream.*` | incremental JSON parser: fixed state, values streamed to a callback with their path |
| `core/http_resp.*` | incremental HTTP/1.1 response parser (Content-Length, chunked) |
| `core/netbox.*` | URLs, tokens, requests, the page/error/provision consumers, `nb_fetch` with certificate pinning |
| `core/ui.*`, `core/term.*` | screens on a 40×26 character grid |
| `core/settings.*` | the persisted profile (CRC-checked blob) |
| `core/platform.h` | what the core needs from a platform |
| `pico/` | the PicoCalc platform: display, Wi-Fi + TLS (lwIP/Mbed TLS), flash store, `main` |
| `host/` | desktop build: tests and the simulator (POSIX sockets + OpenSSL) |
| `tests/` | unit tests, recorded fixtures, the recorder |

## Status

- Verified: unit tests (1,000+ checks) against responses from NetBox 4.7.6; the simulator against
  a live NetBox 4.7.6 over HTTP and over TLS (first-use prompt, accepted pin, changed certificate);
  the firmware builds for `pico2_w`.
- **Not yet verified on hardware.** See [docs/HARDWARE-CHECKLIST.md](docs/HARDWARE-CHECKLIST.md).
