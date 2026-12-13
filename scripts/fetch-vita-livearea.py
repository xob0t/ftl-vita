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
        # Threshold very faint blur tails to exact zero alpha so FASTOCTREE keeps
        # a dedicated fully transparent palette entry (alpha == 0) with no box halo.
        px = rgba.load()
        w, h = rgba.size
        for y in range(h):
            for x in range(w):
                r, g, b, a = px[x, y]
                if a < 8:
                    px[x, y] = (0, 0, 0, 0)
        quant = rgba.quantize(
            colors=255, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE
        )
        # Ensure the palette index used at transparent pixels has exact alpha 0.
        trns = bytearray(quant.info.get("transparency", b"\xff" * 256))
        if len(trns) < 256:
            trns.extend(b"\xff" * (256 - len(trns)))
        qpx = quant.load()
        for y in range(h):
            for x in range(w):
                if px[x, y][3] == 0:
                    trns[qpx[x, y]] = 0
        quant.save(path, format="PNG", optimize=True, transparency=bytes(trns))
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

    # 3. livearea/contents/startup.png (280x158) — Transparent Official FTL Logo
    # Pure transparent background with the crisp official FTL Advanced Edition logo
    # floating cleanly above Vita's bottom-center Start button (no box or heavy halo).
    sw, sh = 280, 158
    startup = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
    scale = 236.0 / float(logo.width)
    th = max(1, int(round(logo.height * scale)))
    resized_logo = logo.resize((236, th), Image.Resampling.LANCZOS)
    startup.alpha_composite(resized_logo, ((sw - 236) // 2, 66 - th // 2))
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
