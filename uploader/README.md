# Uploader

`lednamebadge.py` from
[led-name-badge-ls32](https://github.com/fossasia/led-name-badge-ls32) with
one addition: `--movie` uploads a long animation to a badge running the
[movie firmware](../src/movie/README.md). Everything else works as described
there. License: GPL-2.0, see [LICENSE](LICENSE).

It needs Python 3 with `pillow` and either `pyusb` (Linux, Windows) or
`hidapi` (macOS). On Linux, install `99-led-badge-44x11.rules` in
`/etc/udev/rules.d/` to use the badge without `sudo`.

## Uploading a movie

    python lednamebadge.py --movie movie.gif

- The file is an animated GIF, PNG or WEBP with frames of exactly 44x11
  pixels. It is not scaled.
- This only works with the movie firmware. The program looks at the name the
  badge reports (`Badge Movie`) before it sends anything, and sends nothing
  to a badge with other firmware.
- Up to 6441 frames fit, more than 4 minutes at 25 frames per second.
- The frame rate is the one of the file, from 0.1 to 100 frames per second.
  Frames that stay longer are repeated. `--movie-fps 30` sets another one:
  GIF files count in 1/100 s and cannot hold 30 frames per second.
- `--movie movie.gif --preview` only checks the file and prints its length.
- `-i` inverts it. `-M` and `-D` select the write method (`hidapi` or
  `libusb`) and the device, as for messages.
- The badge checks what it stored before it confirms. If the upload is
  interrupted, it shows `NO MOVIE`.

## Making a movie from a video

With ffmpeg: cut a band of 4:1 out of the picture, scale it down with
averaging, and make every pixel black or white.

    ffmpeg -i video.mp4 -vf "fps=25,crop=iw:iw/4,scale=44:11:flags=area,format=gray,lut=y='if(gt(val,127),255,0)'" -loop 0 movie.gif

`crop=iw:iw/4` takes the middle of the picture; `crop=iw:iw/4:0:Y` takes the
band that starts at line Y. Pictures with strong contrast and large shapes
work best.

## Tests

    cd tests && PYTHONPATH=.. python -m unittest
