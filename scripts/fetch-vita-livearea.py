#!/usr/bin/env python3
"""Download official Steam FTL artwork (AppID 212680) at VPK build time
and compose 8-bit indexed PNG LiveArea assets for PlayStation Vita:
  - icon0.png                   (128x128, PNG8)
  - livearea/contents/bg.png    (840x500, PNG8)
  - livearea/contents/startup.png (280x158, PNG8 with alpha)

No copyrighted artwork is stored in the repository; everything is fetched
from Steam's public store CDN into the build directory during packaging.
"""

from __future__ import annotations

import argparse
import os
import sys
import urllib.error
import urllib.request
from pathlib import Path

try:
    from PIL import Image, ImageDraw, ImageEnhance, ImageFilter
except ImportError as exc:
    sys.stderr.write(
        "ERROR: Pillow (PIL) is required to build Vita LiveArea PNGs "
        "(install with: pip install pillow)\n"
    )
    raise SystemExit(1) from exc

STEAM_APP_ID = 212680
STEAM_CDN_BASES = (
    f"https://shared.fastly.steamstatic.com/store_item_assets/steam/apps/{STEAM_APP_ID}",
    f"https://cdn.cloudflare.steamstatic.com/steam/apps/{STEAM_APP_ID}",
    f"https://shared.akamai.steamstatic.com/store_item_assets/steam/apps/{STEAM_APP_ID}",
)
REQUIRED_FILES = ("library_hero.jpg", "logo.png")


def fetch_file(name: str, cache_dir: Path, force: bool = False) -> Path | None:
    dest = cache_dir / name
    if dest.is_file() and dest.stat().st_size > 0 and not force:
        return dest
    cache_dir.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_suffix(dest.suffix + ".part")
    for base in STEAM_CDN_BASES:
        url = f"{base}/{name}"
        try:
            req = urllib.request.Request(
                url, headers={"User-Agent": "ftl-vita-build/1.0"}
            )
            with urllib.request.urlopen(req, timeout=20) as resp:
                data = resp.read()
            if not data:
                continue
            tmp.write_bytes(data)
            os.replace(tmp, dest)
            return dest
        except (urllib.error.URLError, TimeoutError, OSError) as err:
            sys.stderr.write(f"[livearea] download failed ({url}): {err}\n")
            if tmp.exists():
                tmp.unlink(missing_ok=True)
    return None


def crop_trimmed_logo(logo: Image.Image) -> Image.Image:
    logo = logo.convert("RGBA")
    bbox = logo.getbbox()
    if bbox:
        logo = logo.crop(bbox)
    return logo


def composite_logo(
    canvas: Image.Image,
    logo: Image.Image,
    target_w: int,
    cx: int,
    cy: int,
    shadow_alpha: float = 0.65,
    shadow_radius: float = 6.0,
) -> None:
    scale = target_w / float(logo.width)
    target_h = max(1, int(round(logo.height * scale)))
    resized = logo.resize((target_w, target_h), Image.Resampling.LANCZOS)

    # Soft dark drop-shadow behind the white FTL wordmark for OLED legibility.
    alpha = resized.getchannel("A")
    shadow_a = alpha.point(lambda p: int(p * shadow_alpha))
    shadow = Image.new("RGBA", resized.size, (4, 8, 16, 0))
    shadow.putalpha(shadow_a)
    pad = int(shadow_radius * 2 + 4)
    padded_shadow = Image.new(
        "RGBA", (resized.width + pad * 2, resized.height + pad * 2), (0, 0, 0, 0)
    )
    padded_shadow.paste(shadow, (pad, pad))
    padded_shadow = padded_shadow.filter(ImageFilter.GaussianBlur(radius=shadow_radius))

    x = cx - target_w // 2
    y = cy - target_h // 2
    canvas.alpha_composite(padded_shadow, (x - pad, y - pad + 2))
    canvas.alpha_composite(resized, (x, y))


def save_vita_png8(img: Image.Image, path: Path, preserve_alpha: bool = False) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if preserve_alpha:
        rgba = img.convert("RGBA")
        quant = rgba.quantize(
            colors=256, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.FLOYDSTEINBERG
        )
    else:
        rgb = img.convert("RGB")
        quant = rgb.quantize(
            colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG
        )
    quant.save(path, format="PNG", optimize=True)


def build_from_steam_art(hero_path: Path, logo_path: Path, out_dir: Path) -> None:
    hero = Image.open(hero_path).convert("RGBA")
    logo = crop_trimmed_logo(Image.open(logo_path))

    # 1. icon0.png (128x128) — Vita LiveArea bubble (circular safe area ~r=54px)
    # Frame the iconic planet terminator at the top-left fading into deep space.
    # Leave corners un-masked; PS Vita applies its own circular bubble mask.
    h = hero.height
    sq_x0 = min(max(0, int(hero.width * 0.14)), hero.width - h)
    icon_bg = hero.crop((sq_x0, 0, sq_x0 + h, h)).resize(
        (128, 128), Image.Resampling.LANCZOS
    )
    icon_bg = ImageEnhance.Contrast(icon_bg.convert("RGB")).enhance(1.12).convert("RGBA")
    composite_logo(icon_bg, logo, target_w=96, cx=64, cy=66, shadow_alpha=0.82, shadow_radius=4.5)
    save_vita_png8(icon_bg, out_dir / "icon0.png", preserve_alpha=False)

    # 2. livearea/contents/bg.png (840x500) — Full LiveArea background
    # Pure official Steam hero art (planet on the left, deep nebula across the right);
    # the FTL logo lives cleanly on the LiveArea startup gate so it isn't duplicated.
    crop_w = min(hero.width, int(round(hero.height * (840.0 / 500.0))))
    bg = hero.crop((0, 0, crop_w, hero.height)).resize(
        (840, 500), Image.Resampling.LANCZOS
    )
    bg = ImageEnhance.Contrast(bg.convert("RGB")).enhance(1.08).convert("RGBA")
    save_vita_png8(bg, out_dir / "livearea" / "contents" / "bg.png", preserve_alpha=False)

    # 3. livearea/contents/startup.png (280x158) — Chamfered Neo-Tactical Start Gate
    # Keep logo cleanly above the bottom ~42px where Vita overlays the green Start pill.
    sw, sh = 280, 158
    chamfer = 14
    poly = [
        (chamfer, 0),
        (sw - 1 - chamfer, 0),
        (sw - 1, chamfer),
        (sw - 1, sh - 1 - chamfer),
        (sw - 1 - chamfer, sh - 1),
        (chamfer, sh - 1),
        (0, sh - 1 - chamfer),
        (0, chamfer),
    ]
    inner_poly = [
        (chamfer + 3, 4),
        (sw - 5 - chamfer, 4),
        (sw - 5, chamfer + 3),
        (sw - 5, sh - 5 - chamfer),
        (sw - 5 - chamfer, sh - 5),
        (chamfer + 3, sh - 5),
        (4, sh - 5 - chamfer),
        (4, chamfer + 3),
    ]

    # Sample starry space texture from the right side of library_hero.jpg for the gate.
    st_x0 = int(hero.width * 0.42)
    st_w = int(round(hero.height * (sw / float(sh))))
    st_crop = hero.crop((st_x0, 0, min(hero.width, st_x0 + st_w), hero.height)).resize(
        (sw, sh), Image.Resampling.LANCZOS
    )
    st_crop = ImageEnhance.Brightness(st_crop.convert("RGB")).enhance(0.55).convert("RGBA")
    tint = Image.new("RGBA", (sw, sh), (8, 16, 30, 145))
    st_crop.alpha_composite(tint)

    mask = Image.new("L", (sw, sh), 0)
    ImageDraw.Draw(mask).polygon(poly, fill=255)
    startup = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
    startup.paste(st_crop, (0, 0), mask)

    draw = ImageDraw.Draw(startup)
    draw.polygon(poly, outline=(220, 232, 242, 235))
    # Crisp 2px outer chamfer frame + subtle teal inner rail.
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        shifted = [(px + dx, py + dy) for px, py in poly]
        draw.polygon(shifted, outline=(210, 224, 236, 180))
    draw.polygon(inner_poly, outline=(88, 178, 210, 140))

    # Official FTL logo centered cleanly in the upper portion (above Vita's Start pill).
    composite_logo(startup, logo, target_w=172, cx=sw // 2, cy=62, shadow_alpha=0.80, shadow_radius=5.0)
    save_vita_png8(startup, out_dir / "livearea" / "contents" / "startup.png", preserve_alpha=True)


def build_offline_fallback(out_dir: Path) -> None:
    sys.stderr.write(
        "[livearea] WARNING: Steam CDN unreachable; generating minimal offline fallback artwork.\n"
    )
    for rel, size in (
        ("icon0.png", (128, 128)),
        ("livearea/contents/bg.png", (840, 500)),
        ("livearea/contents/startup.png", (280, 158)),
    ):
        img = Image.new("RGB", size, (10, 18, 30))
        d = ImageDraw.Draw(img)
        w, h = size
        d.rectangle((4, 4, w - 5, h - 5), outline=(140, 200, 225), width=2)
        save_vita_png8(img, out_dir / rel, preserve_alpha=False)


def main() -> int:
    parser = argparse.ArgumentParser(description="Fetch Steam FTL art and build Vita LiveArea assets")
    parser.add_argument("--out-dir", type=Path, required=True, help="Output sce_sys directory")
    parser.add_argument("--cache-dir", type=Path, required=True, help="Download cache directory")
    parser.add_argument("--force", action="store_true", help="Re-download Steam assets")
    args = parser.parse_args()

    fetched: dict[str, Path] = {}
    for name in REQUIRED_FILES:
        path = fetch_file(name, args.cache_dir, force=args.force)
        if path is not None:
            fetched[name] = path

    if len(fetched) == len(REQUIRED_FILES):
        build_from_steam_art(fetched["library_hero.jpg"], fetched["logo.png"], args.out_dir)
        print(f"[livearea] Built Steam-art Vita LiveArea assets in {args.out_dir}")
    else:
        build_offline_fallback(args.out_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
