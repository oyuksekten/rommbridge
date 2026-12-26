"""Draws the starter's messages at build time and writes them as C++, because the starter has no text drawing of its own.
make-pictures.py <message.svg> <output folder>   (needs rsvg-convert with IBM Plex Sans, and Pillow)"""
import subprocess
import sys
from pathlib import Path

from PIL import Image

MESSAGES = {
    "helperMissing": ("RomMBridge's helper isn't running.", "Start it and try again."),
    "appNotOpened": ("RomMBridge's helper couldn't open the app.", "Its log.txt says why."),
}

template = Path(sys.argv[1]).read_text(encoding="utf-8")
output = Path(sys.argv[2])
code = ['// Made by make-pictures.py.\n#include "pictures.hpp"\n\nnamespace rb::ps5 {\n']
for name, lines in MESSAGES.items():
    svg = template.replace("LINE1", lines[0]).replace("LINE2", lines[1])
    png = output / f"{name}.png"
    subprocess.run(["rsvg-convert", "-o", png], input=svg.encode(), check=True)
    image = Image.open(png).convert("RGB")
    width, height = image.size
    assert (width, height) == (1920, 1080)
    # The picture's memory has red first, so the number has it last.
    pixels = [0xFF000000 | b << 16 | g << 8 | r for r, g, b in image.getdata()]
    ground = pixels[0]
    runs = []
    for y in range(height):
        row = pixels[y * width:(y + 1) * width]
        x = 0
        while x < width:
            end = x + 1
            while end < width and row[end] == row[x]:
                end += 1
            if row[x] != ground:
                runs.append(f"{{{x},{y},{end - x},{row[x]:#x}}}")
            x = end
    code.append(f"static const Run {name}Runs[] = {{\n" + ",\n".join(runs) + "};\n")
    code.append(f'const Picture {name}{{{ground:#x}, {name}Runs, {name}Runs + {len(runs)}, "RomMBridge test: {" ".join(lines)}"}};\n')
    print(f"{name}: {len(runs)} runs")
code.append("}  // namespace rb::ps5\n")
(output / "pictures.cpp").write_text("\n".join(code), encoding="utf-8", newline="\n")
