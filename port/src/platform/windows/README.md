# Windows resources

`mariogolf64.rc` gives the Windows program its icon and version. The icon
is drawn in `icon.svg`; after changing it, make `icon.ico` again, with
librsvg and ImageMagick:

```sh
for size in 16 24 32 48 64 128 256; do
    rsvg-convert -w $size -h $size icon.svg -o icon-$size.png
done
magick icon-{16,24,32,48,64,128,256}.png icon.ico
rm icon-*.png
```
