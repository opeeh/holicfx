"""Builds the README demo images from the raw frames written by holicfx-showcase.

Usage: python make-images.py <folder with *.rgba> [output folder, default: this folder]

Each .rgba file is 1920x1080 premultiplied RGBA. The logo frames are composited over a dark background.
Every output is a side-by-side "before / after" comparison, 1280x400, with labels.
"""
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFont

W, H = 1920, 1080
BACKGROUND = (24, 22, 32)


def load(folder: Path, name: str) -> Image.Image:
    data = (folder / f"{name}.rgba").read_bytes()
    img = Image.frombytes("RGBA", (W, H), data)
    # premultiplied alpha over a solid background: out = src + bg * (1 - a)
    r, g, b, a = img.split()
    inv = ImageChops.invert(a)
    bg = Image.new("RGB", (W, H), BACKGROUND)
    bg_part = ImageChops.multiply(bg, Image.merge("RGB", (inv, inv, inv)))
    return ImageChops.add(Image.merge("RGB", (r, g, b)), bg_part)


def font(size: int) -> ImageFont.ImageFont:
    for name in ("segoeuib.ttf", "arialbd.ttf", "DejaVuSans-Bold.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default()


def compare(before: Image.Image, after: Image.Image, title: str, crop=None) -> Image.Image:
    if crop:
        before, after = before.crop(crop), after.crop(crop)
    pane_w, pane_h = 632, 356
    before = before.resize((pane_w, pane_h), Image.LANCZOS)
    after = after.resize((pane_w, pane_h), Image.LANCZOS)
    canvas = Image.new("RGB", (1280, 400), (13, 17, 23))
    canvas.paste(before, (8, 36))
    canvas.paste(after, (640, 36))
    d = ImageDraw.Draw(canvas)
    f = font(20)
    d.text((8, 8), "Without filter", fill=(160, 168, 180), font=f)
    d.text((640, 8), title, fill=(240, 240, 245), font=f)
    return canvas


def main() -> None:
    src = Path(sys.argv[1])
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(__file__).parent
    out.mkdir(parents=True, exist_ok=True)
    scene = load(src, "scene")
    logo = load(src, "logo")
    logo_crop = (440, 248, 1480, 833)  # 16:9 around the emblem
    images = {
        "blur.png": compare(scene, load(src, "scene-blur"), "Blur (Gaussian, 24 px)"),
        "sdf-effects.png": compare(logo, load(src, "logo-sdf"), "SDF Effects (glow, outline, shadow)", logo_crop),
        "color-grade.png": compare(scene, load(src, "scene-color-grade"), "Color Grade (cool night look)"),
        "3d-transform.png": compare(scene, load(src, "scene-transform"), "3D Transform (perspective)"),
        "shader-glitch.png": compare(scene, load(src, "scene-glitch"), "Shader: glitch.effect"),
        "shader-neon-glow.png": compare(logo, load(src, "logo-neon-glow"), "Shader: neon-glow.effect", logo_crop),
        "shader-audio-pulse.png": compare(scene, load(src, "scene-audio-pulse"), "Shader: audio-pulse.effect (80 Hz tone)"),
    }
    for name, img in images.items():
        img.save(out / name, optimize=True)
        print("wrote", out / name)


if __name__ == "__main__":
    main()
