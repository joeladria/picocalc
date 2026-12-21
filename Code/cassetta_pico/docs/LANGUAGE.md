# Which language for Cassetta on the PicoCalc?

An assessment of the realistic options for a NetBox browser on a PicoCalc with a Raspberry Pi
Pico 2 W, judged on flash, RAM and whether it can do what the job needs. **Recommendation: C on
the Pico SDK** (lwIP + Mbed TLS, both shipped with the SDK), with the NetBox and UI logic written
as portable C that also builds on a desktop for tests and a simulator. That is what this branch
implements.

## What the hardware gives us

| Resource | Pico 2 W in a PicoCalc |
|---|---|
| CPU | RP2350, 2 × Cortex-M33 at 150 MHz |
| SRAM | 520 KB, the only RAM the CPU can address directly |
| Flash | 4 MB QSPI (code runs from it via XIP) |
| PSRAM | 8 MB on the PicoCalc board, but wired to GPIO 2/3/20/21 and driven by PIO (see `Code/picocalc_helloworld`), so it is **not memory-mapped**: usable only through explicit read/write calls, as a slow block store, never as heap |
| Wi-Fi | CYW43439 over SPI; its firmware blob alone is 225 KB of flash |
| Screen | 320 × 320 SPI panel, 18-bit colour over a 25 MHz bus; a full-screen redraw is ~300 KB of SPI traffic |
| Keyboard | STM32 controller on I2C 0x1F (also reports battery) |

## What the job needs

1. **HTTPS with a token.** Most NetBox instances are only reachable over TLS. TLS is the
   dominant cost: a TLS 1.2 client must be able to receive a 16 KB record, so roughly 19 KB of
   record buffers plus handshake state (bignums, ECDHE) for each connection.
2. **JSON that does not fit in RAM comfortably.** Measured on the demo data of NetBox 4.7.6:
   a device detail is 2.4 KB, a 50-device list page 105 KB, 50 interfaces 75 KB. Parsing into a
   tree multiplies that several times. The same 20 devices with `?brief=1` are 2.9 KB.
3. **A text UI on a small screen**, with a keyboard, and a place to keep one instance profile.
4. NetBox remains the only source of truth (as in Cassetta): nothing is cached between screens.

## Options

| | C (Pico SDK) | MicroPython | Rust (embassy) | PicoMite / WebMite BASIC |
|---|---|---|---|---|
| Flash image | **405 KB measured** (of which 225 KB is the Wi-Fi firmware; app ~18 KB, Mbed TLS + lwIP ~150 KB) | ~0.9 MB UF2 payload for the PicoCalc Pico 2 W build in `Bin/MicroPython`, before any app code | est. 350–450 KB | ~1 MB+ |
| Static RAM | **98 KB measured** (36 KB lwIP packet pool, 31 KB UI + page buffers, 8 KB lwIP heap) | interpreter, GC heap, and the PicoCalc display driver's buffers, decided by the firmware build | similar to C | interpreter + program |
| RAM left for TLS + work | **~418 KB contiguous heap** | whatever the GC heap leaves; fragmentation decides whether the 16 KB TLS buffers can be allocated after a while | similar to C | n/a |
| TLS | Mbed TLS via lwIP `altcp_tls`, in the SDK, tuned by a config header | `ssl` module (Mbed TLS) — works, but allocates from the GC heap | `embedded-tls` (TLS 1.3 only, limited certificate handling) or binding Mbed TLS from C | WebMite has no general TLS client |
| JSON | streaming parser, a few hundred bytes of state | `json.loads` builds the whole tree: a 4 KB response becomes tens of KB of objects; a streaming parser in Python is slow | `serde-json-core` (needs the whole document) or a hand-written streaming one | none |
| PicoCalc drivers | in this repo (`picocalc_helloworld`: lcdspi, i2ckbd) | in the PicoCalc MicroPython build | none: would be rewritten | built in |
| Iteration speed | slower (flash per change), offset by the desktop simulator | fastest (REPL, copy a file) | slow | fast |

### Why not MicroPython

It is the quickest way to a prototype and the PicoCalc already has a build for it. But this app
is exactly the case where it struggles: TLS buffers and parsed JSON both come out of one
garbage-collected heap, and NetBox responses are large and nested. Expect `MemoryError` on bigger
objects unless every request is cut down (`?brief=1`, `?fields=`) and objects are discarded with
care. Even then heap fragmentation can make the next TLS connection fail. The firmware alone
also takes over twice the flash of the whole C build. (Its RAM figures could not be measured here
without hardware; the comparison rests on how it allocates, not on a benchmark.)

### Why not Rust

Rust would fit the memory profile as well as C. What it lacks today on the RP2350 + CYW43 is a
proven TLS 1.2 client: `embedded-tls` is TLS 1.3 only and many on-premises NetBox front ends still
negotiate 1.2; binding Mbed TLS from C removes most of the reason to choose Rust. It also has no
PicoCalc display or keyboard drivers.

### Why not BASIC (PicoMite/WebMite)

No TLS client and no JSON beyond trivial cases. Fine for local tools, not for a NetBox API client.

## How the C design keeps memory flat

- **Streaming everything.** Bytes go network → HTTP parser (chunked or Content-Length) →
  streaming JSON parser → a consumer that keeps only what the screen shows. No response is ever
  held whole. Parser state is ~1 KB (a 12-deep container stack and one 256-byte value buffer).
- **Small requests.** Lists use `?brief=1&limit=20` (id, display, description per row), one
  page at a time; detail screens flatten nested objects to their `display`/`label` while streaming.
- **Fixed buffers, no fragmentation.** The UI owns one page buffer (20 list rows or 96 detail
  lines, ~27 KB). The only dynamic allocation is Mbed TLS during a connection, freed after it.
- **A text grid, not a framebuffer.** The UI draws into a 40 × 26 character grid (2 KB); the
  display layer sends only cells that changed. A 320 × 320 RGB565 framebuffer would cost 200 KB.
- **No CA bundle.** Verifying certificates against public roots would cost ~150 KB of flash and
  needs a trusted clock. The device instead pins the server's leaf certificate on first use
  (fingerprint shown for checking), which also works with private CAs common on internal NetBox
  instances. The token is never sent to a certificate the user has not accepted.
- **TLS 1.2 only, modern suites only** (ECDHE-RSA/ECDSA with AES-GCM): keeps Mbed TLS to ~100 KB
  of code. TLS 1.3 in Mbed TLS 3.6 needs the PSA crypto core, more flash for no benefit here.
- **One connection at a time, `Connection: close`.** No connection pool, one set of TLS buffers.

## Headroom and what to watch

- ~418 KB of heap is free with the UI loaded; a TLS connection takes roughly 40–60 KB at peak.
  There is room to raise `NB_ROWS_MAX`/`NB_LINES_MAX` or keep a TLS session for reuse later.
- The main stack is 4 KB (`PICO_STACK_SIZE`), with the unused core 1 stack below it. Mbed TLS
  handshakes are the deepest path: confirm on hardware (enable `PICO_USE_STACK_GUARDS` in a debug
  build) before shrinking it.
- Flash use is ~10% of 4 MB; the last 4 KB sector holds settings.
