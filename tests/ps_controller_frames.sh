#!/bin/bash
# In rb-ps5-starter:1 with this repo mounted at /work:ro and an output directory at /out.
set -euo pipefail
cd /tmp
python3 /work/ps5/standalone/make-fonts.py /work/shared/fonts fonts.hpp
echo '#define RB_VERSION "PC simulation"' > version.hpp
clang++-18 -std=c++20 -O2 -Wall -Wextra -Werror -I/work -I/tmp -I/work/tests/ps5_stub \
    /work/tests/ps_controller_frames.cpp /work/ps5/standalone/controller.cpp -o controller
./controller
python3 - <<'PY'
from pathlib import Path
from PIL import Image

for path in Path(".").glob("*.rgba"):
    image = Image.frombytes("RGBA", (1920, 1080), path.read_bytes())
    image.convert("RGB").save(Path("/out") / path.with_suffix(".png"))
PY
