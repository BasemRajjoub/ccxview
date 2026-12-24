#!/usr/bin/env python3
"""same-output.py DIR_A DIR_B: the two hold the same files; pictures may differ in a few pixels."""
import pathlib, sys
from PIL import Image, ImageChops

a, b = map(pathlib.Path, sys.argv[1:3])
def files(d): return sorted(p.relative_to(d) for p in d.rglob("*") if p.is_file())
bad = [f"only on one side: {p}" for p in set(files(a)) ^ set(files(b))]
for p in set(files(a)) & set(files(b)):
    if (a / p).read_bytes() == (b / p).read_bytes():
        continue
    if p.suffix != ".png":
        bad.append(f"{p}: differs")
        continue
    x, y = Image.open(a / p).convert("RGB"), Image.open(b / p).convert("RGB")
    if x.size != y.size:
        bad.append(f"{p}: {x.size} and {y.size}")
        continue
    n = sum(1 for px in ImageChops.difference(x, y).getdata() if max(px) > 24)
    if n > x.width * x.height * 0.001:
        bad.append(f"{p}: {n} pixels differ")
    else:
        print(f"  {p}: {n} pixels differ (noise)")
print("\n".join(bad))
sys.exit(1 if bad else 0)
