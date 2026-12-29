# badgekino

A firmware for the 44 x 11 LED name badge that plays one long movie: several
minutes of animation, in a loop, from the moment the badge is switched on.

It does nothing else. There is no Bluetooth, no text, no menu. A movie is
uploaded over USB with the script in [uploader/](uploader/README.md), stored
in the program flash of the chip, and played from there. Up to 6441 frames
fit: 4:17 at 25 frames per second, longer at a lower frame rate, see
[How long a movie can be](#how-long-a-movie-can-be).

Two movies come with it, see [movies/](movies/README.md):

| | Length |
|---|---|
| `movies/bad-apple.gif` | 3:39 |
| `movies/xiaoxiao-3.gif` | 1:47 |

What the panel shows, drawn from the frames of the movies (these are not
photos of a badge):

**Bad Apple!!**

![A few seconds of Bad Apple!! on the 44 x 11 panel](assets/bad-apple-clip.gif)

![Six frames of Bad Apple!!](assets/bad-apple.png)

**Xiao Xiao No. 3**

![A few seconds of Xiao Xiao No. 3 on the 44 x 11 panel](assets/xiaoxiao-3-clip.gif)

![Six frames of Xiao Xiao No. 3](assets/xiaoxiao-3.png)

## Supported badge

> **Warning: flashing this firmware on another badge can brick it.**
> The firmware the badge is sold with cannot be read back from every badge.
> See [badgemagic-firmware](https://github.com/fossasia/badgemagic-firmware)
> for how to save and restore it before you flash anything.

- **Chip:** WCH CH582M (RISC-V)
- **Display:** 11 rows of 44 LEDs

Badges that look the same from the outside can have another chip or another
number of columns. Open the badge and read the marking of the chip, and count
the columns. [CH582.md](CH582.md) has photos of the board.

## Build

It needs [GNU make](https://www.gnu.org/software/make/) and the MounRiver
toolchain, for example
[MRS_Toolchain_Linux_x64_V1.92.tar.xz](https://github.com/ch32-riscv-ug/MounRiver_Studio_Community_miror/releases/download/1.92-toolchain/MRS_Toolchain_Linux_x64_V1.92.tar.xz).

```sh
export PREFIX=../MRS_Toolchain_Linux_x64_V1.92/RISC-V_Embedded_GCC/bin/riscv-none-embed-
make
```

The output is `build/badgekino-ch582.bin`. Pick the line of your
badge:

| Badge | Build command |
|-------|---------------|
| First-gen (Micro USB) | `HARDWARE_REV1=1 make` |
| Second-gen (USB-C) | `make` |
| Second-gen (USB-C), 2 keys, alternate wiring | `LED_T_PB6=1 KEY1_ACTIVE_LOW=1 make` |
| Third-gen (USB-C) | `HARDWARE_REV3=1 make` |

Some second-gen badges with 2 keys are wired differently. The two flags are
independent, use the ones your badge needs:

| With `make` | Add |
|---|---|
| display columns 39 and 40 stay dark | `LED_T_PB6=1` |
| holding the PA1 button does not switch the badge off | `KEY1_ACTIVE_LOW=1` |

Put `BUILD_DIR=some-dir` in front to keep the variants apart, or
`make clean` in between. `tools/movie/build-movie.sh` builds all four into
`movie-builds/`.

## Flash

Install [wchisp](https://github.com/ch32-rs/wchisp#installing) and bring the
chip into its bootloader: it starts there when the PB22 button (the one near
the USB port on most boards) is held down while the chip gets power.

- Disconnect the battery, then hold the button while plugging in the USB
  cable.
- Or connect the USB cable, hold the button, and short the capacitor C3 for a
  moment with tweezers. Its place differs between the Micro USB and the USB-C
  board:

  ![c3](assets/burn-badge.svg)

In the bootloader one LED near the middle of the display is lit, and the
badge shows up over USB as `4348:55e0`. It stays there for about ten seconds.
Then:

```sh
wchisp config reset
wchisp flash build/badgekino-ch582.bin
```

`wchisp config reset` matters: the firmware writes the movie to the program
flash itself, and a badge with the configuration it was sold with may refuse
that.

Flashing the firmware again keeps the stored movie.

## Upload a movie

With the badge connected over USB and switched on:

```sh
python uploader/lednamebadge.py --movie movies/bad-apple.gif
```

The badge shows a bar that fills up, checks what it stored, and starts to
play. The file is an animated GIF, PNG or WEBP with frames of exactly 44 x 11
pixels. [uploader/README.md](uploader/README.md) has the options, what the
script needs, and how to make a movie from a video.

## How long a movie can be

The limit is the flash memory of the chip, and it counts frames, not seconds.
The CH582M has 512 KB of flash and 32 KB of RAM:

| Part of the flash | Size | Used for |
|---|---|---|
| Program flash | 448 KB | the firmware and the movie |
| Data flash | 32 KB | nothing |
| Bootloader | 24 KB | the bootloader of WCH that flashes the chip |
| Configuration | 8 KB | settings of the chip |

The program flash is divided like this:

| Range | Size | |
|---|---|---|
| `0x00000`–`0x0FFFF` | 64 KB | the firmware. It needs about 22 KB, the rest is kept free for it |
| `0x10000`–`0x100FF` | 256 bytes | the header of the movie |
| `0x10100`–`0x6FFFF` | 392,960 bytes | the frames |

A frame is stored as it is, without compression: 44 x 11 pixels of one bit
each, 61 bytes. So 6441 frames fit, whatever is in them, and the running time
depends on the frame rate of the file:

| Frame rate | Longest movie |
|---|---|
| 30 fps | 3:34 |
| 25 fps | 4:17 |
| 20 fps | 5:22 |
| 15 fps | 7:09 |
| 10 fps | 10:44 |

The frame rate can be anything from 0.1 to 100 frames per second. Drawn
animation is often made at 12 to 15 frames per second and loses nothing
there; filmed material looks smooth from about 20.

The RAM does not limit the length. The firmware keeps only the next 32 frames
decoded in RAM and loads more from the flash while the movie runs.

`python uploader/lednamebadge.py --movie file.gif --preview` prints the
number of frames, the length and the size of a file without uploading it.

## Using the badge

| | |
|---|---|
| Switched on with a movie stored | the movie plays, in a loop |
| Switched on without one | `NO MOVIE` |
| Switched on while charging | the battery level, blinking. A short press of the PA1 button, or the end of charging, starts the movie |
| Hold the PA1 button for a second | off. The same button switches it on again |
| Hold the PB22 button for two seconds | restart |

## How it works

[src/movie/README.md](src/movie/README.md) describes the flash layout, the
format of a stored movie, the upload protocol and the playback.

The parts that have no hardware in them are tested on the host:

```sh
make -C tests/movie
cd uploader/tests && PYTHONPATH=.. python -m unittest
```

## Where it comes from

badgekino is built on
[badgemagic-firmware](https://github.com/fossasia/badgemagic-firmware) by
FOSSASIA: the drivers for the display, the battery and USB come from there,
and so does the description of the hardware. That firmware has Bluetooth, a
mobile app, text and games; for it, and for the way back to it or to the
firmware the badge was sold with, see that repository.

The uploader is `lednamebadge.py` from
[led-name-badge-ls32](https://github.com/fossasia/led-name-badge-ls32) with
`--movie` added.

## License

- The firmware: Apache-2.0, see [LICENSE.md](LICENSE.md).
- `uploader/`: GPL-2.0, see [uploader/LICENSE](uploader/LICENSE).
- `movies/`: not covered by either, see [movies/README.md](movies/README.md).
