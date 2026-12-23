"""Draw the logo PNGs of the Store package from the application icon of
scripts/make_icon.py, each at its own size, into packaging/msix/Assets/.
Needs Pillow and the fonts make_icon.py needs. Run from anywhere:
    python packaging/msix/make_assets.py"""
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "scripts"))
from make_icon import BLACK, draw  # noqa: E402

OUT = os.path.join(HERE, "Assets")
SCALES = [100, 125, 150, 200, 400]
TARGETS = [16, 20, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96, 256]
TILES = {                      # name: (width, height) at 100 %
    "Square44x44Logo": (44, 44),
    "Square71x71Logo": (71, 71),
    "Square150x150Logo": (150, 150),
    "Square310x310Logo": (310, 310),
    "Wide310x150Logo": (310, 150),
    "StoreLogo": (50, 50),
    "FrdLogo": (44, 44),       # .frd files in Explorer
}


def main():
    os.makedirs(OUT, exist_ok=True)
    icon = draw()

    def save(name, w, h):
        side = min(w, h)
        im = Image.new("RGBA", (w, h), BLACK + (255,))
        im.paste(icon.resize((side, side), Image.LANCZOS), ((w - side) // 2, (h - side) // 2))
        im.save(os.path.join(OUT, name + ".png"), optimize=True)

    for name, (w, h) in TILES.items():
        for s in SCALES:
            save(f"{name}.scale-{s}", (w * s + 50) // 100, (h * s + 50) // 100)
    for name in ("Square44x44Logo", "FrdLogo"):
        for t in TARGETS:
            save(f"{name}.targetsize-{t}", t, t)
            if name == "Square44x44Logo":      # taskbar and Start: no plate behind the icon
                save(f"{name}.targetsize-{t}_altform-unplated", t, t)
                save(f"{name}.targetsize-{t}_altform-lightunplated", t, t)
    print(f"wrote {len(os.listdir(OUT))} files to {OUT}")


if __name__ == "__main__":
    main()
