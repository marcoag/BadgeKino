# Movies

Two movies converted for the 44 x 11 panel, ready to upload:

    python uploader/lednamebadge.py --movie movies/bad-apple.gif

| File | Length | Frames | Frame rate | Part of the movie space |
|---|---|---|---|---|
| `bad-apple.gif` | 3:39 | 5477 | 25 fps | 85% |
| `xiaoxiao-3.gif` | 1:47 | 2134 | 20 fps | 33% |

The badge holds one movie at a time. An upload replaces the one stored.

## bad-apple.gif

![Six frames of Bad Apple!!](../assets/bad-apple.png)

The shadow art video of "Bad Apple!!". A band of 4:1 from the middle of the
picture, scaled down with averaging, every pixel black or white:

    ffmpeg -i video.mp4 -vf "fps=25,crop=iw:iw/4,scale=44:11:flags=area,format=gray,lut=y='if(gt(val,127),255,0)'" -loop 0 bad-apple.gif

## xiaoxiao-3.gif

![Six frames of Xiao Xiao No. 3](../assets/xiaoxiao-3.png)

"Xiao Xiao No. 3", the stick figure fight by Zhu Zhiqiang. Scaling it down
does not work: the limbs of the figures disappear. So the figures are drawn
again for the panel:

- the figures are cut out, the lines of the room are dropped
- the picture follows the black fighter, zoomed so that a standing figure
  fills the 11 rows
- every figure is reduced to its centre lines, one pixel wide, and gets a
  head of 2 x 2 pixels

## Rights

Both are conversions of other people's works, which belong to their authors.
They are here to show what the firmware does. The licenses of this
repository do not cover them.
