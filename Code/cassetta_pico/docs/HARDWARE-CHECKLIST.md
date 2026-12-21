# Hardware checklist

Everything below the platform interface is tested on a desktop. These are the parts that only a
real PicoCalc with a Pico 2 W can confirm. Record results here (date, firmware commit, NetBox
version) as they are checked.

| # | Check | How | Result |
|---|---|---|---|
| 1 | Boot shows the setup screen in Cassetta colours | flash `cassetta_pico.uf2`, power on | not yet run |
| 2 | Keys: arrows, Enter, Esc, Backspace, Del, Tab, F1, F5, PgUp/PgDn, `/` reach the UI with the codes in `core/keys.h` | type on the setup and list screens | not yet run |
| 3 | Wi-Fi joins (WPA2) and reports a wrong password | setup with a good and a bad password | not yet run |
| 4 | HTTP instance: connect, NetBox version on home | `http://<lab-ip>:8000` | not yet run |
| 5 | HTTPS: fingerprint matches `openssl … -fingerprint -sha256` | first connect to a TLS NetBox | not yet run |
| 6 | HTTPS behind nginx with TLS 1.2 ECDHE-RSA-AES-GCM, and with an ECDSA certificate | two servers | not yet run |
| 7 | Changed certificate shows the warning; nothing is sent before accepting | rotate the server certificate | not yet run |
| 8 | Large responses: device detail, a 20-row list, `api/dcim/` index; 16 KB TLS records | browse | not yet run |
| 9 | Stack depth during the TLS handshake fits 4 KB + core 1 stack | build with `PICO_USE_STACK_GUARDS=1`, connect over HTTPS | not yet run |
| 10 | Heap after 50 requests: no growth (TLS state freed on close) | add a `mallinfo()` print to the serial log | not yet run |
| 11 | Settings survive power-off; *Forget this NetBox* erases them | power cycle | not yet run |
| 12 | Battery percentage in the header (on battery, then USB-C) | look at the header | not yet run |
| 13 | Redraw speed when scrolling a 96-line object | hold ↓ | not yet run |
