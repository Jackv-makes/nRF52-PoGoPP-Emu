# Pokémon GO Plus+ on the Heltec MeshPocket

![The Heltec MeshPocket running the firmware](../images/device-meshpocket.jpg)

*This photo is from an earlier build. The current firmware also shows the
battery in the top-right of the title bar — a percent (or `USB` while it's
charging) next to a small battery icon — and sits the `GO Plus +` title on the
left to make room. Everything else is the same as the photo: `LINK`, `MODE`,
the `C` / `F` / `S` counters and `UP`.*

This turns a [Heltec MeshPocket](https://heltec.org/project/mesh-pocket/)
(board HT-n5262, an nRF52840 with a 2.13" e-ink screen) into a stand-in for a
Pokémon GO Plus+ that you own. It catches and spins by itself, and the e-ink
screen shows the link, the mode, the battery and counters for what you've
caught, what fled and the stops you've spun since it was switched on.

Shared setup — your device material, the disclaimer, licensing and credits — is
in the [top-level README](../README.md). This page is just the MeshPocket.

## What you need

* A Heltec MeshPocket with the 2.13" e-ink screen (the 5000 mAh one is what I
have), [on Amazon](https://link.amazon/B08FyV5ru) (my affiliate link). It has
its own LiPo, so nothing extra to carry it around.
* Your own Plus+, and your device material (see the
[top-level README](../README.md#your-device-material))
* `arduino-cli` with the Seeed nRF52 core (`Seeeduino:nrf52`, I use 1.1.13)

## Building and flashing

```bash
./build.sh meshpocket
```

That gives you `build-meshpocket/PlusPlusXiao.uf2`. The MeshPocket ships
Meshtastic on an Adafruit UF2 bootloader, so you flash it by drag-and-drop:

1. Double-tap the **RST** button. The board shows up as a drive called
`HT-n5262`.
2. Copy `PlusPlusXiao.uf2` onto it.

The copy throws an I/O error partway — that's normal and means it worked. The
bootloader takes the file and reboots into the firmware before the copy
finishes, so the drive disappears out from under it. (The 1200-baud serial
touch that some boards use to enter the bootloader doesn't do anything here;
use the double-tap.)

### Getting Meshtastic back

Nothing in this repo overwrites the bootloader, so to go back to Meshtastic you
just flash its image the same way. Grab the stock image for your MeshPocket
from Meshtastic's firmware releases
(`firmware-heltec-mesh-pocket-5000-*.uf2`, or the `-inkhud` one) and drop it on
the `HT-n5262` drive.

## Using it

Pair it in Pokémon GO under Settings > Connected Devices and Services, the same
way as a real Plus+.

The MeshPocket has one button, **USR**, next to the RST button:

|Control|What it does|
|-|-|
|USR, click|refreshes the screen now|
|USR, double-click|next mode: AUTO (catch + spin), CATCH, SPIN|
|USR, hold 5 s|wipes the pairing|

There's no MANUAL mode and no press-the-button-to-catch on this board — it's
meant to sit in a pocket and play on its own, so the one button is for looking
at the screen and picking the mode.

The single LED on the board blinks three times each time it catches a Pokémon
or spins a stop, so you can tell it's working without looking at the screen.

### The screen

e-ink holds its picture with no power and only draws current while it's
redrawing, but each redraw flashes black-to-white and takes most of a second,
so I don't refresh it constantly. It **redraws once a minute**, and a **click of
the USR button redraws it right away** if you want to see the latest without
waiting.

The black title bar runs across the top: GO Plus + on the left, and on the
right the battery — a percent next to a little battery icon, or `USB` when it's
plugged in. There's no fuel gauge in the MeshPocket, so the percent is worked
out from the cell voltage and is a rough guide, not exact. Under the bar, in
big text: **LINK** is the link state (READY when it's waiting for the phone),
**MODE** is the current mode, then a row of counters — **C** caught, **F** fled,
**S** spun — and **UP**, how long the phone has been connected this time.

The Plus+ gives one short flash for both a full Pokémon box and a full item
bag, so the screen tells them apart by what the app showed just before it, the
same way the display147 board does.

## What works

Working on my board:

* Pairing with Pokémon GO, auto catch and auto spin
* The e-ink screen, the battery readout, the counters and the catch/spin LED
blink
* Charging over USB

## Credits (this board)

* [Heltec](https://heltec.org/project/mesh-pocket/) for the MeshPocket.
* The [Meshtastic](https://github.com/meshtastic/firmware) project for its
SSD1680 e-ink driver — the start-up and refresh sequence for this exact panel
comes from there. It's a lot more reliable than a generic driver on this
display.

The protocol, catch/spin and LED-pattern credits are in the
[top-level README](../README.md#credits).
