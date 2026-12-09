#!/usr/bin/env python3
"""Regenerate the SDK's portable C units using the existing DC converter.
Output goes under the Zeebo target; neither recovered nor 3DS source is edited.
"""
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent.parent
REPO = HERE.parent.parent
GAME = REPO / "port" / "dreamcast" / "game"


def main():
    out = HERE / "generated" / "sdk"
    out.mkdir(parents=True, exist_ok=True)
    script = GAME / "platform" / "sdk" / "strip_cw_asm.py"
    for name in ("mtx.c", "mtxvec.c", "mtx44.c", "vec.c", "quat.c", "OSAlloc.c"):
        subprocess.run([sys.executable, str(script), str(REPO / "src" / "lib" / name), str(out / name)], check=True)


if __name__ == "__main__":
    main()
