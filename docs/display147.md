# Pokémon GO Plus+ on the XIAO 1.47" touch display

![The XIAO 1.47" display running the firmware](../images/device-display147.jpg)

This turns Seeed's
[XIAO 1.47" touch display](https://www.seeedstudio.com/1-47-Inch-Touch-Display-Powered-by-XIAO-nRF52840-Plus-p-6995.html)
into a stand-in for a Pokémon GO Plus+ that you own. It catches and spins by
itself, and the screen shows what the app just reported and counts what you've
caught, what fled and the stops you've spun since it was switched on.

Shared setup — your device material, the disclaimer, licensing and credits — is
in the [top-level README](../README.md). This page is just the display147
board.

## What you need

* The [XIAO 1.47" touch display](https://www.seeedstudio.com/1-47-Inch-Touch-Display-Powered-by-XIAO-nRF52840-Plus-p-6995.html)
(the nRF52840 Plus version)
* A LiPo if you want to carry it around. Mine is a 3.7 V 700 mAh cell.
* A case if you want one — [my shell on MakerWorld](https://makerworld.com/models/3713691).
* Your own Plus+, and your device material (see the
[top-level README](../README.md#your-device-material))
* `arduino-cli` with the Seeed nRF52 core (`Seeeduino:nrf52`, I use 1.1.13)

## Building and flashing

```bash
./build.sh display147
```

That gives you `build-display147/PlusPlusXiao.uf2`. Double-tap the reset button
so the board shows up as a drive and copy the file onto it. That replaces
Seeed's demo firmware. I flashed mine over USB serial instead, so I haven't
tried the drag-and-drop on this board myself.

Button B sits on one of the nRF52840's NFC pins. On the first boot the firmware
switches those pins to normal GPIO, which takes one extra reset.

## Using it

Pair it in Pokémon GO under Settings > Connected Devices and Services, the same
way as a real Plus+.

The board has a little slide switch for the battery. It has to be in the
**down** position, or the board goes dark as soon as you unplug USB.

|Control|What it does|
|-|-|
|A, click|a manual catch or spin press (when connected)|
|A, double-tap|locks or unlocks B and the touch screen|
|A, hold 5 s|wipes the pairing (not while locked)|
|B, click|next mode: AUTO (catch + spin), CATCH, SPIN, MANUAL|
|B, hold 1.5 s|screen brightness low / mid / high|
|Tap the mode card|same as B|
|Tap the top banner|dismisses it, or searches for the phone when not connected|

Double-tap A to lock the controls, so nothing gets changed by accident in a
pocket. While it's locked, B and the touch screen only show LOCKED, and holding
A won't wipe the pairing. A still does its catch and spin presses. The padlock
next to the B on the mode card shows which way it is: orange and shut when it's
locked. Since A waits a moment to see if a second tap is coming, a single click
goes out about a third of a second after you let go.

The screen shows the link and the battery at the top, then the last thing the
app reported, the mode, and counters for what you've caught, what fled and the
stops you've spun since it was switched on. The last row, LINKED, shows how long
the phone has been connected this time.

The Plus+ gives one short flash for both a full Pokémon box and a full item
bag, so the screen tells them apart by what the app showed just before it: BAG
FULL if the last thing was a stop, BOX FULL otherwise. And the flash a stop
gives when it won't spin, say it's on cool-down or you've driven out of range,
shows as NO SPIN now, not the BAG FULL the raw pattern used to be read as.

The screen goes dark after 30 seconds to save battery, and a tap or a button
wakes it. The buttons work with it dark. On battery it goes to sleep after 15
minutes without a connection, and A or B wakes it. All the settings are saved,
and so is the lock.

## Battery life

I haven't measured it yet, so these are my estimates from the datasheets and
from how the firmware runs, next to my
[ESP32 version](https://github.com/Jackv-makes/ESP32-PoGoPP-Emu) on the M5Stack
Stick S3. To keep it fair, both get a 250 mAh battery, the size the Stick has
built in.

||This board|ESP32 version on the Stick S3|
|-|-|-|
|Battery|250 mAh|250 mAh, built in|
|Screen when idle|off after 30 seconds|off after a minute|
|Between Bluetooth events|the chip sleeps|the chip stays awake, at 80 MHz|
|Draw while connected|about 2 to 4 mA with the screen off, 12 to 20 mA more with it on|about 20 to 35 mA with the screen off|
|Time playing|about 17 to 34 hours if you glance at it now and then, about 10 to 18 hours with the screen always on|about 7 to 12 hours|

The nRF52840 is made for small battery gadgets, and its Bluetooth stack sleeps
between events on its own. The ESP32 version stays awake between events, even at
its slower clock, so on the same battery it runs flat a lot sooner.

## What works

Working on my board:

* Pairing with Pokémon GO, auto catch and auto spin
* The screen, the counters and charging from USB

## Credits (this board)

* [Seeed Studio](https://www.seeedstudio.com/) for the board, and their display
library, where the screen's start-up settings come from.

The protocol, catch/spin and LED-pattern credits are in the
[top-level README](../README.md#credits).
