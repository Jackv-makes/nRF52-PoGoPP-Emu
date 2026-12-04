# Pokémon GO Plus+ on the nRF52

Firmware that turns an nRF52840 board into a stand-in for a Pokémon GO Plus+
that you own. It pairs with Pokémon GO the same way a real Plus+ does, catches
and spins by itself, and shows what the app just reported.

There's one sketch, `PlusPlusXiao`, and it builds for more than one board. Each
board has its own page with what you need, how it's used and how it's flashed:

| Board | Screen / controls | Page |
|-|-|-|
| **Seeed XIAO 1.47" touch display** (nRF52840 Plus) | 1.47" IPS, touch + two buttons | [docs/display147.md](docs/display147.md) |
| **Heltec MeshPocket** (nRF52840) | 2.13" e-ink, one button | [docs/meshpocket.md](docs/meshpocket.md) |

It's built on kiyoukan's
[nRF52 Plus+ backup firmware](https://github.com/kiyoukan/nRF52-go-plus-plus-backup-),
which does the hard part, the pairing and reconnect protocol. I added the catch
and spin handling from [pgpemu](https://github.com/shortcuts/pgpemu) and the
per-board screens and buttons. There's also an
[ESP32 version](https://github.com/Jackv-makes/ESP32-PoGoPP-Emu) on the M5Stack
Stick S3.

There is no device material in this repo. The firmware only works with the
Bluetooth address and the keys of a real Plus+, and you have to read those from
a device you own and put them in yourself. It won't build without them.

## Your device material

Follow kiyoukan's README to read the keys from your Plus+'s flash chip and turn
them into a header with their `flash_image_reader`. Then fill in your Plus+'s
public Bluetooth address (little-endian, so `AA:BB:CC:DD:EE:FF` becomes
`{ 0xFF, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA }`), set `PP_DEVICE_MATERIAL_CONFIGURED`
to `1` and save it as `PlusPlusXiao/pp_device_material.h`.
`PlusPlusXiao/pp_device_material.template.h` shows what goes in it.

Make sure the address is really yours. Every Plus+ advertises the same name,
and with the wrong address pairing fails partway.

The same header works for every board here, so you only read your material
once.

## Building

```bash
./build.sh display147     # or: ./build.sh meshpocket
```

That gives you `build-<board>/PlusPlusXiao.uf2`. See the board's page in
`docs/` for how to get it onto that board.

## Keeping your keys private

If you fork this or share a build, leave out `pp_device_material.h`, your flash
images, everything in a `build-*/` directory and any `.uf2` or `.hex` (they
contain your keys), and serial logs (they show your address). The `.gitignore`
covers those files.

**Never have your real Plus+ and one of these boards switched on at the same
time.** They share one address, and that confuses the phone.

## Disclaimer

This is a hobby project and there are probably rough edges. It's meant for
backing up a Plus+ you own, nothing else. I'm not affiliated with Nintendo,
Niantic, The Pokémon Company, Seeed or Heltec. A device that plays for you may
be against the game's terms of service, and if your account gets in trouble
over it, that is on you. Getting the keys means opening your Plus+ and reading
a 1.8 V flash chip, and if that kills it, that is on you too. I've only tested
this on my own boards, with the material from my own Plus+.

The firmware and the documentation here were written with help from AI. If
something in the text doesn't match the code, trust the code and let me know.

## License

GNU AGPL v3.0, the same as kiyoukan's firmware that this builds on. See
[LICENSE](LICENSE).

## Credits

* [kiyoukan](https://github.com/kiyoukan/nRF52-go-plus-plus-backup-) for working
out the Plus+ pairing and reconnect protocol and publishing the nRF52 firmware
this runs on.
* [shortcuts](https://github.com/shortcuts/pgpemu) for pgpemu, and yohanes,
spezifisch and paper183 for the pgpemu work it builds on. The button press
timing comes from there.
* [mallek](https://github.com/mallek/nRF52-go-plus-plus-backup-) for working out
what the Plus+'s LED patterns actually mean, from a real field log checked
against the in-game Journal. That's how the screens tell a catch from a
getaway, a full bag from a full box, and a skipped stop from a real warning.

Board-specific credits are on each board's page.
