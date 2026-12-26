# The PSP's moving icon and background

`psp/assets/ICON1.PMF` and `psp/assets/PIC1.PNG` are what these scripts made. Both were seen working in the home menu of a PSP-3000
(6.61, ARK-5). The app's build only takes the files, so run this only to change them, and then try the new ones on a PSP: the PSP
takes less than ffmpeg does.

Needed on the PC: Python 3 with numpy and Pillow, ffmpeg with libx264, and Docker with the image `sb-hosttest:local` (only `icon.py`
uses it, to compile `frames.cpp`). From the repository's folder, with `OUT` an existing folder outside it:

```sh
python tools/psp_menu/back.py OUT/PIC1.PNG
python tools/psp_menu/icon.py OUT/frames
ffmpeg -framerate 30000/1001 -i OUT/frames/icon1-%03d.png -c:v libx264 -preset veryslow -profile:v main -level 2.1 \
    -pix_fmt yuv420p -color_range tv -colorspace bt470bg -crf 14 \
    -x264-params ref=1:bframes=0:weightp=0:keyint=59:min-keyint=30:scenecut=0:aud=1:nal-hrd=vbr:vbv-maxrate=600:vbv-bufsize=600:threads=1:pic-struct=1:force-cfr=1 \
    -f h264 OUT/icon1.h264
python tools/psp_menu/pmf.py OUT/icon1.h264 OUT/ICON1.PMF
python tools/psp_menu/check.py OUT/ICON1.PMF
```

`check.py` reads the file back without `pmf.py`. The PSP's menu is said to take at most about 500 KB for ICON1.PMF and SND0.AT3
together (we have no sound). The files were made on Windows with Python 3.12.10, numpy 2.5.4, Pillow 13.0.0,
and ffmpeg 9.0 with x264 core 165 r3223. With other versions the bytes may differ.
