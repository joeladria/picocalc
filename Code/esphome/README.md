# ESPHome template for the PicoCalc

An [ESPHome](https://esphome.io) description of the PicoCalc mainboard: the display, the
keyboard, both backlights, the battery gauge, the speakers, the SD card detect and the
onboard LED, wired up the way the V2.0 schematic wires them to the Pico footprint.

ESPHome replaces the firmware on the Pico, so this turns a PicoCalc into a
Home Assistant node with a 4" screen and a keyboard - it does not run alongside the
BIOS, MicroPython or PicoMite images in `Bin/`. To go back, flash one of those the usual
way (hold BOOTSEL, drop the `.uf2` on the RPI-RP2 drive).

## Files

| File | Purpose |
| --- | --- |
| `picocalc.yaml` | The hardware template: every peripheral on the board, with the pins from the schematic. |
| `picocalc-example.yaml` | A device built on top of it: WiFi, the Home Assistant API, OTA and a few key bindings. |
| `picocalc-lvgl.yaml` | A three page LVGL test GUI, styled as a 1980s cassette-futurism HUD: network, Home Assistant, clock, battery, backlights, speaker and keyboard. |
| `components/picocalc/` | External component for the STM32 south bridge (keyboard, backlights, battery, power off). |

## Requirements

* ESPHome 2026.7.0 or newer, which is where the platform key became `rp2:`. On older
  versions rename that block to `rp2040:` - the rest of the template is unchanged.
* A Pico with a radio (`rpipicow`, `rpipico2w`) if you want WiFi, the API or OTA. A plain
  Pico H or Pico 2 works for everything else and logs over USB.
* An RP2350 board (Pico 2 / Pico 2 W) if you want to buffer more of the screen at once;
  see [display](#display) below.

## Getting started

```bash
cp picocalc-example.yaml my-picocalc.yaml   # or picocalc-lvgl.yaml for the GUI
                                            # keep it next to picocalc.yaml and components/
$EDITOR my-picocalc.yaml                    # set the name and the board
$EDITOR secrets.yaml                        # wifi_ssid, wifi_password, api_encryption_key, ota_password
esphome run my-picocalc.yaml
```

For the first flash the Pico has to be in BOOTSEL mode: unplug it, hold BOOT, plug the USB
cable back in, release. It shows up as an `RPI-RP2` drive and `esphome run` offers it as an
upload target. Set the dip switch on the back of the PicoCalc so the USB-C port is wired to
the Pico rather than to the CH340, otherwise the drive never appears. Later updates go over
OTA, or over USB without touching the button.

`picocalc.yaml` is a complete configuration on its own - `esphome config picocalc.yaml`
validates, and it builds a device with no networking at all. `picocalc-example.yaml` pulls
it in as a package instead:

```yaml
packages:
  picocalc: !include picocalc.yaml
```

Package lists are concatenated rather than merged, so add to the blocks the template
already declares with `!extend` (as the example does for `picocalc: - id: !extend south_bridge`)
rather than declaring them a second time. `!remove` takes something back out, which is how
the GUI drops the template's display lambda.

## The LVGL test GUI

`picocalc-lvgl.yaml` is the same hardware with a screen you can drive from the keyboard.
It builds on the template as a package, takes the demo lambda and font off the display so
LVGL owns the panel, and puts three pages on it.

The look is 1980s cassette-futurism: a black screen, green phosphor line art, square
corners, a bitmap terminal font (`unscii_16`) and HUD corner brackets, with "Power off"
picked out in amber like a physical warning light. It's all one LVGL `theme:` plus four
`line:` widgets on the top layer for the corner brackets - no images, no custom fonts,
nothing that costs flash:

```yaml
lvgl:
  theme:
    dark_mode: true
    obj: {bg_color: 0x000000, border_color: 0x1F5C33, border_width: 1, radius: 0, text_color: 0x33FF66}
    bar: {indicator: {bg_color: 0x33FF66, radius: 0}}
    # ...and so on for button, slider, switch, led, line
```

Every widget type gets a flat, unfilled outline by default; the pressed state of a button
and the indicator of a bar or slider are the only solid fills on the whole screen. Swap the
two hex colors in `theme:` for your own palette to retheme it - the layout doesn't change.

| Page | Shows | Tests |
| --- | --- | --- |
| Network (F1) | SSID, IP, signal strength bar, Home Assistant link LED, uptime | WiFi, the API connection, `wifi_signal` and `wifi_info` |
| Power (F2) | Battery bar and charge state, SD card presence, both backlight sliders | The south bridge gauge, backlight writes, card detect |
| Keys (F3) | Last key with its code, a press counter, LED switch, "Play a tune", "Power off" | The keyboard, `rtttl` on the speaker, the buttons |

A status bar across the top carries the clock (SNTP) and the battery percentage on every
page. Keyboard bindings:

| Key | Does |
| --- | --- |
| Tab | Move focus to the next widget |
| Up / Down / Left / Right | Move within the focused widget, or adjust a slider in edit mode |
| Enter | Click a button, or enter and leave edit mode on a slider |
| F1 / F2 / F3 | Jump to a page |
| Esc | Back to the Network page |

That works because the component can publish individual keys as binary sensors, which is
what LVGL's `keypads:` wants:

```yaml
binary_sensor:
  - platform: picocalc
    type: key
    key: up          # a name, a single quoted character, or a raw code like 0x91
    id: key_up
```

LVGL on a 320x320 screen is demanding for an RP2040. The GUI keeps the draw buffer at an
eighth of the screen (about 26 kB) on top of LVGL's own heap; if it fails to allocate,
lower `buffer_size` further or move to an RP2350 board, which has twice the SRAM. LVGL logs
the buffer it settled on at boot. Building it also pulls the LVGL library from the
PlatformIO registry, so the first compile needs network access.

## Hardware map

From `clockwork_Mainboard_V2.0_Schematic.pdf` and the sample code under `Code/`:

| Pin | Net | Used by |
| --- | --- | --- |
| GP0 / GP1 | `UART0_TX` / `UART0_RX` | Serial, routed by the back dip switch to the CH340 or the STM32 |
| GP2 - GP5 | `RAM_TX`, `RAM_RX`, `RAM_IO2`, `RAM_IO3` | 8 MB ESP-PSRAM64H |
| GP6 / GP7 | `I2C1_SDA` / `I2C1_SCL` | STM32 south bridge at 0x1F |
| GP8 / GP9 | `UART1_TX` / `UART1_RX` | STM32 debug port |
| GP10 - GP12 | `SPI1_SCK`, `SPI1_TX`, `SPI1_RX` | LCD |
| GP13 - GP15 | `SPI1_CS`, `LCD_DC`, `LCD_RST` | LCD |
| GP16 - GP19 | `SPI0_RX`, `SPI0_CS`, `SPI0_SCK`, `SPI0_TX` | microSD socket |
| GP20 / GP21 | `RAM_CS` / `RAM_SCK` | PSRAM |
| GP22 | `SD_DET` | microSD card detect, low when a card is inserted |
| GP25 / `LED` | - | Onboard Pico LED (pin 64 through the CYW43 on a Pico W) |
| GP26 / GP27 | `PWM_L` / `PWM_R` | PWM audio into the AW8010 amplifiers |
| GP28 | - | Free, on the expansion header |

The display is a 4" 320x320 IPS panel on an ST7365P controller, which is ILI9488 compatible
and only takes 18 bit pixels over SPI. Everything the Pico cannot reach directly - the
7x8 key matrix, the twelve buttons, the LCD and keyboard backlights, and the AXP2101 PMU -
hangs off the STM32 (CKS32F103R8T6) and is reached over I2C.

Note that some of the sample code in `Code/` uses GP28 for the left audio channel. The
schematic labels GP26 `PWM_L` and GP27 `PWM_R`, which is what this template follows.

## What the template exposes

| Entity | Notes |
| --- | --- |
| `display` | 320x320, drawn in slices, with a demo lambda showing battery and last key |
| Display backlight, Keyboard backlight | Dimmable lights, both driven by the STM32 |
| Onboard LED | Binary light |
| Battery level, Battery charging | From the AXP2101, refreshed every 60 s (`type: charging`) |
| Last key | Text sensor with the name of the last key pressed |
| SD card | Presence binary sensor on GP22 |
| Power off | Button that asks the PMU to cut power |
| `rtttl` | Ringtone player on the left speaker channel |

Key presses are also available as an automation trigger:

```yaml
picocalc:
  - id: !extend south_bridge
    on_key:
      - if:
          condition:
            lambda: "return state == picocalc::KEY_STATE_PRESSED && key == 0x81;"  # F1
          then:
            - light.dim_relative:
                id: lcd_backlight
                relative_brightness: -10%
```

`key` is the raw code from the keyboard firmware, `state` is `picocalc::KEY_STATE_PRESSED`,
`KEY_STATE_HOLD` or `KEY_STATE_RELEASED`, and `name` is the printable name
(`"a"`, `"enter"`, `"f1"`, `"page_up"`, ...).

## The south bridge component

```yaml
picocalc:
  - id: south_bridge
    i2c_id: bus_south_bridge
    address: 0x1F               # fixed in the keyboard firmware
    key_poll_interval: 20ms     # the matrix is scanned every 16 ms
    battery_update_interval: 60s
    transaction_delay: 5ms      # pause between selecting a register and reading it
    on_key: ...
```

The STM32 is an interrupt driven Arduino I2C slave: the master writes one register number in
its own transaction, and reads two bytes back in a second one a moment later. The component
splits those two halves across `loop()` iterations so nothing blocks, and drains the key FIFO
back to back while events keep coming. Its firmware asks for a 10 kHz bus, which is why the
`i2c:` block sets `frequency: 10kHz`.

Registers, from `Code/picocalc_keyboard/reg.h`:

| Register | Meaning |
| --- | --- |
| `0x01` | Firmware version, `major << 4 | minor` |
| `0x05` | LCD backlight, 0-255, quantised to steps of 16 and never below 16 |
| `0x09` | Pop one key event: state byte, then key code |
| `0x0A` | Keyboard backlight, 0-255, quantised to steps of 32 |
| `0x0B` | Battery: bit 7 is charging, bits 0-6 are the percentage |
| `0x0E` | Power off after N seconds, minimum 6 |

Beyond the entities above, the component publishes any key as a binary sensor
(`type: key`), which is how the LVGL GUI navigates.

Writes set bit 7 of the register number. Because the firmware clamps the LCD backlight at 16,
turning that light off in Home Assistant dims the screen rather than blanking it.

Using the component from another repository, rather than from a checkout of this one:

```yaml
external_components:
  - source: github://clockworkpi/PicoCalc/Code/esphome/components@master
    components: [picocalc]
```

## Display

The panel is described with the `mipi_spi` platform and the `ILI9488_A` model, whose
initialisation sequence is the same one `Code/picocalc_helloworld/lcdspi/lcdspi.c` writes,
with the dimensions cut down to the 320x320 window and inversion turned on.

A full 16 bit frame buffer would be 200 kB, which does not fit in the RP2040's 264 kB of
SRAM, so the template buffers `12.5%` of the screen and draws it in slices. That is fine for
text and status screens and slow for full screen animation. On a Pico 2 or Pico 2 W there is
room to raise `display_buffer_size`, up to `100%`. ESPHome does not use the board's 8 MB of
PSRAM, which is driven by PIO in the vendor firmware.

The SPI clock is 31.25 MHz because that is the nearest divider the RP2 offers above the
25 MHz the vendor firmware uses; drop it to `15.625MHz` if the panel misbehaves.

## Limitations

* No SD card access. ESPHome has no SD component for the RP2 platform, so SPI0 is left
  commented out in the template and only the card detect pin is used.
* Audio is PWM square waves through `rtttl`, not sampled sound. ESPHome prints
  `Component rtttl is not known to work with the selected output type` for the RP2 PWM
  output; the warning is stale, `rp2040_pwm` does implement frequency changes.
* The keyboard is read as events. There is no HID or terminal, and caps/num lock state and
  the C64 matrix registers are not exposed.
* WiFi needs the CYW43439 radio, so a Pico W or Pico 2 W. Boards labelled "RP2040 Pico W"
  that carry an ESP radio instead are not supported by ESPHome.

## Checked

* `esphome config` passes for `picocalc.yaml`, `picocalc-example.yaml` and
  `picocalc-lvgl.yaml` on ESPHome 2026.8.1.
* The `picocalc` component and the C++ ESPHome generates around it compile clean
  (`g++ -fsyntax-only`, host build tree). Nothing in the component is RP2 specific.
* The full RP2 firmware build was **not** run: ESPHome generated the sources, but the
  arm-none-eabi toolchain download was blocked in the environment this was written in. Run
  `esphome compile picocalc.yaml` once before relying on it, and expect to tune
  `display_buffer_size` and the SPI clock against real hardware.
