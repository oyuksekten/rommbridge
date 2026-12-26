#!/bin/bash
# In rb-ps5-starter:1 with the repository mounted at /work:ro and the output folder at /out.
set -euo pipefail
cd /tmp
python3 /work/ps5/standalone/make-fonts.py /work/shared/fonts fonts.hpp
clang++-18 -std=c++20 -O2 -Wall -Wextra -Werror -I/work -I/tmp /work/tests/ps_preview_frames.cpp \
    /work/shared/ui/ps/preview.cpp -o frames
./frames "${VERSION:-preview}"
python3 - <<'PY'
from pathlib import Path
from PIL import Image

for path in Path(".").glob("*.rgba"):
    image = Image.frombytes("RGBA", (1920, 1080), path.read_bytes())
    image.convert("RGB").save(Path("/out") / path.with_suffix(".png"))
PY
