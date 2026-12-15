#!/usr/bin/env python3
"""Optional: makes a copy of a texture pack sized for the PSP, so it loads faster and takes less space.

The PSP version reads the PNGs of a PC pack as they are (put the pack in texpacks/<name>/ next to the EBOOT), and resizes each one
when it is first used, to a power-of-two multiple of the original texture's size (at most 4 times and 128 texels each way). This
tool does that resize beforehand on the computer, keeping the names and folders, so the PSP has less to read and decode. PNGs it
does not know (not a texture of the game) are copied as they are. It is not needed: from the second time a texture is used, the PSP
reads it already resized from the pack's own disk cache (psp_cache.idx / psp_cache.bin, made by itself), so this only saves Memory
Stick space and makes the very first load a bit shorter.

Needs Pillow (pip install pillow). Run it from the folder with the Makefile, after extracting the assets (they give each texture's
original size):

    python3 tools/psp/texpack_shrink.py <pack_folder> <output_folder>
"""
import os
import shutil
import sys

try:
    from PIL import Image
except ImportError:
    sys.exit("texpack_shrink.py needs Pillow: pip install pillow")

MAX = 128


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src, dst = sys.argv[1], sys.argv[2]
    done = copied = 0
    for root, _, files in os.walk(src):
        for name in files:
            if not name.lower().endswith(".png"):
                continue
            path = os.path.join(root, name)
            rel = os.path.relpath(path, src).replace("\\", "/")
            out = os.path.join(dst, rel)
            os.makedirs(os.path.dirname(out), exist_ok=True)
            game = rel[4:] if rel.startswith("gfx/") else rel  # (packs often keep their textures in a gfx folder)
            if not os.path.exists(game):
                shutil.copyfile(path, out)
                copied += 1
                continue
            ow, oh = Image.open(game).size
            im = Image.open(path).convert("RGBA")
            k = 1
            while k < 4 and ow * k * 2 <= MAX and oh * k * 2 <= MAX and ow * k * 2 <= im.width and oh * k * 2 <= im.height:
                k *= 2
            if (ow * k, oh * k) != im.size and ow * k <= im.width and oh * k <= im.height:
                im = im.resize((ow * k, oh * k), Image.BOX)
            im.save(out)
            done += 1
    print("%d resized, %d copied as they are" % (done, copied))


if __name__ == "__main__":
    main()
