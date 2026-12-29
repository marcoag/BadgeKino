# Movie firmware

A second firmware for the same badges. It does one thing: it plays one long
animation, stored in the program flash, in a loop from the moment the badge
is switched on. There is no Bluetooth, no text, no menu and no game in it.
The first movie it was made for is 3:39 long: 5477 frames at 25 frames per
second.

A movie is uploaded over USB with `lednamebadge.py --movie` from
[led-name-badge-ls32](https://github.com/fossasia/led-name-badge-ls32). The
mobile app and uploads of text do not work with this firmware.

## Build and flash

```sh
export PREFIX=../MRS_Toolchain_Linux_x64_V1.92/RISC-V_Embedded_GCC/bin/riscv-none-embed-
MOVIE=1 BUILD_DIR=build-movie make
```

The output is `build-movie/badgemagic-movie-ch582.bin`. The board flags of
the normal firmware apply where they change something:

| Badge | Build command |
|-------|---------------|
| First-gen (Micro USB) | `MOVIE=1 HARDWARE_REV1=1 make` |
| Second-gen (USB-C) | `MOVIE=1 make` |
| Second-gen (USB-C), 2 keys, alternate wiring | `MOVIE=1 LED_T_PB6=1 KEY1_ACTIVE_LOW=1 make` |
| Third-gen (USB-C) | `MOVIE=1 HARDWARE_REV3=1 make` |

`KEY_COUNT` and `SWAP_KEYS` make no difference here. Use a `BUILD_DIR` of its
own, or `make clean` first, when switching between this and the normal
firmware. `tools/movie/build-movie.sh` builds all four.

Flash it like the normal firmware, see [Installation](../../README.md#installation):

```sh
wchisp config reset
wchisp flash build-movie/badgemagic-movie-ch582.bin
```

`wchisp config reset` matters: the firmware writes the movie to the program
flash itself, and a badge that still has the configuration it was sold with
may refuse that. The upload then ends with "could not write to its flash
memory".

To go back, flash the normal firmware the same way. `wchisp flash` only
erases what the image needs, so a stored movie survives flashing the movie
firmware again, and it is ignored by the normal firmware.

## Using it

| | |
|---|---|
| Switched on with a movie stored | the movie plays, in a loop |
| Switched on without one | `NO MOVIE` |
| Switched on while charging | the battery level, blinking. A short press of the PA1 button, or the end of charging, starts the movie |
| Hold the PA1 button for a second | off. The same button switches it on again |
| Hold the PB22 button for two seconds | restart for the bootloader, as in the normal firmware |
| During an upload | a bar that fills up. It flickers while the flash is written |

The PA1 button is KEY1 and the PB22 button is KEY2 on most boards, see the
table in the [main README](../../README.md). The buttons stay with their
pins: PB22 is the boot pin of the chip and PA1 is the pin that wakes it.

Upload a movie, with the badge connected over USB:

```sh
python lednamebadge.py --movie movie.gif
```

The file is an animated GIF, PNG or WEBP with frames of exactly 44 x 11
pixels. Its frame rate is kept, from 0.1 to 100 frames per second. Up to
6441 frames fit, 4:17 at 25 frames per second.

## How it works

### Flash layout

| Range | Size | |
|---|---|---|
| `0x00000`–`0x0FFFF` | 64 KiB | this firmware (about 22 KiB are used; the build fails beyond 64) |
| `0x10000`–`0x100FF` | 256 B | movie header |
| `0x10100`–`0x6FFFF` | 383.75 KiB | frames |

The data flash is not used.

### Stored movie

The header, all numbers little endian, the rest of its page `0xFF`:

| Offset | Size | |
|---|---|---|
| 0 | 8 | `BDGMOVIE` |
| 8 | 1 | header version, 1 |
| 9 | 1 | format, 0: raw frames |
| 10 | 1 | width, 44 |
| 11 | 1 | height, 11 |
| 12 | 4 | frame period in microseconds, 10000 to 10000000 |
| 16 | 4 | number of frames |
| 20 | 4 | length of the frame data in bytes |
| 24 | 4 | CRC-32 (zlib) of the frame data |

A frame is 44 x 11 bits in 61 bytes. The pixel in column x (0 is left) and
row y (0 is top) is bit `x * 11 + y`; bit n is bit `n % 8` of byte `n / 8`,
least significant first. A set bit is a lit LED. Frame n starts at
`0x10100 + n * 61`.

### Upload

Over the HID interface, in reports of 64 bytes. The badge reports the product
name `Badge Movie`, and the script looks at that name before it sends
anything, so that a movie never reaches other firmware.

1. The host sends a start report: the 28 header bytes above, then zeros.
2. The badge erases the first block of the movie area, which removes the
   stored movie, and answers with a status report.
3. The host sends the frame data, the last report filled up with zeros.
4. The badge writes page by page and erases each further block when it gets
   there. While it is busy the endpoint answers NAK, so the host waits.
5. After the last byte the badge computes the CRC of what is in the flash.
   Only if it matches, it writes the header, reads it back and answers
   "done".

So a movie is either complete and checked, or not there. A start report at
any time begins again. When no data comes for 5 seconds, the badge gives up.

The status report: `BDGMSTAT`, a status byte at offset 8, the protocol
version at 9, the capacity in bytes at 12 and the number of bytes received
at 16.

| Status | |
|---|---|
| 0 | accepted, send the frames |
| 1 | done, the movie is stored |
| 2 | too large |
| 3 | not supported: version, format, size or frame period |
| 4 | CRC mismatch |
| 5 | flash erase or write failed |
| 6 | the data stopped coming |

### Playback

The display is refreshed a whole number of times per frame, 80 to 160 times
per second (100 for a movie of 25 frames per second), by one hardware timer. So every frame is shown for exactly the
same time, without tearing, and the running time is that of the file.

The timer interrupt takes the frames from a ring of 32 decoded frames in RAM.
The main loop loads the next batch from flash whenever the ring is less than
half full. The end of the movie and its beginning go through the same ring,
so the loop has no gap.

## Tests

The upload and the frame format have no hardware in them and are tested on
the host:

```sh
make -C tests/movie
```
