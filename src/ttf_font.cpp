#include "render.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_STROKER_H
#include FT_ADVANCES_H
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace ftl {
namespace {
struct Face {
    FT_Library library = nullptr;
    FT_Face face = nullptr;
    FT_Stroker stroker = nullptr;

    Face() = default;
    Face(const Face&) = delete;
    Face& operator=(const Face&) = delete;

    ~Face() {
        if (stroker) {
            FT_Stroker_Done(stroker);
        }
        if (face) {
            FT_Done_Face(face);
        }
        if (library) {
            FT_Done_FreeType(library);
        }
    }
};

// FreeType replaces the glyph pointer when stroking/converting. Keep ownership
// in one scope so every error path releases whichever glyph is currently live.
struct ScopedGlyph {
    FT_Glyph value = nullptr;

    ScopedGlyph() = default;
    ScopedGlyph(const ScopedGlyph&) = delete;
    ScopedGlyph& operator=(const ScopedGlyph&) = delete;

    ~ScopedGlyph() {
        if (value) {
            FT_Done_Glyph(value);
        }
    }
};

void check(FT_Error e) {
    if (e) {
        throw std::runtime_error("freetype_error: " + std::to_string(e));
    }
}
} // namespace

Font& Renderer::chineseFont(int pixels,
                            bool outline,
                            const std::string& characters,
                            int sourceSize) {
    int baselineOffset = outline ? 2 : pixels == 16 ? -2 : 0;
    int heightOverride = 0;
    int lineHeightOffset = 0;
    if (sourceSize != 0) {
        // ResourceControl::GetChineseFont0x5a25a0 maps source font IDs to
        // independent pixel sizes and baseline overrides.
        outline = sourceSize >= 62 && sourceSize <= 64;
        switch (sourceSize) {
        case 5:
            pixels = 11;
            baselineOffset = 1;
            break;
        case 9:
            pixels = 13;
            baselineOffset = 1;
            break;
        case 10:
            pixels = 14;
            baselineOffset = 0;
            break;
        case 12:
            pixels = 16;
            baselineOffset = -2;
            break;
        case 13:
            pixels = 17;
            baselineOffset = -3;
            break;
        case 14:
        case 16:
            pixels = 20;
            baselineOffset = 7;
            break;
        case 18:
            pixels = 32;
            baselineOffset = -3;
            break;
        case 20:
            pixels = 48;
            baselineOffset = -4;
            break;
        case 24:
            pixels = 27;
            baselineOffset = 13;
            break;
        case 51:
        case 61:
            pixels = 11;
            baselineOffset = 0;
            break;
        case 52:
            pixels = 18;
            baselineOffset = 0;
            break;
        case 53:
            pixels = 27;
            baselineOffset = 1;
            break;
        case 59:
            pixels = 18;
            baselineOffset = 1;
            break;
        case 62:
            pixels = 16;
            baselineOffset = 2;
            break;
        case 63:
            pixels = 24;
            baselineOffset = 2;
            break;
        case 64:
            pixels = 31;
            baselineOffset = 3;
            break;
        default:
            pixels = sourceSize;
            baselineOffset = 0;
            break;
        }
        heightOverride = int(std::round(pixels * 4.f / 3.f));
        switch (sourceSize) {
        case 5:
            lineHeightOffset = -2;
            break;
        case 10:
            lineHeightOffset = 1;
            break;
        case 12:
            lineHeightOffset = 2;
            break;
        case 13:
            lineHeightOffset = 3;
            break;
        case 14:
            lineHeightOffset = 11;
            break;
        case 16:
        case 18:
        case 51:
        case 59:
        case 61:
            lineHeightOffset = -3;
            break;
        case 20:
            lineHeightOffset = -2;
            break;
        case 24:
            lineHeightOffset = 22;
            break;
        case 52:
            lineHeightOffset = 3;
            break;
        case 53:
            lineHeightOffset = 7;
            break;
        case 62:
            lineHeightOffset = 6;
            break;
        case 63:
            lineHeightOffset = 11;
            break;
        case 64:
            lineHeightOffset = 17;
            break;
        default:
            break;
        }
    }
    auto key = "zh:" + std::to_string(pixels) + ":source:" + std::to_string(sourceSize) +
               (outline ? ":outline:" : ":plain:") + characters;
    if (auto it = fonts_.find(key); it != fonts_.end()) {
        return it->second;
    }
    // formatLines57a740 may introduce a visible hyphen at byte1 and needs
    // space advances even when the requested string contains neither glyph.
    std::set<std::uint32_t> chars{32, 45};
    for (std::size_t i = 0; i < characters.size();) {
        auto c = static_cast<unsigned char>(characters[i++]);
        std::uint32_t cp = c;
        int n = 0;
        if (c >= 0xf0) {
            cp = c & 7;
            n = 3;
        } else if (c >= 0xe0) {
            cp = c & 15;
            n = 2;
        } else if (c >= 0xc0) {
            cp = c & 31;
            n = 1;
        }
        while (n-- && i < characters.size()) {
            cp = (cp << 6) | (static_cast<unsigned char>(characters[i++]) & 63);
        }
        if (cp >= 32) {
            chars.insert(cp);
        }
    }
    auto bytes = archive_.read("fonts/zh-Hans/black.ttf");
    Face f;
    check(FT_Init_FreeType(&f.library));
    check(FT_New_Memory_Face(f.library, bytes.data(), FT_Long(bytes.size()), 0, &f.face));
    check(FT_Set_Char_Size(f.face, 0, pixels * 64, 0, 72));
    if (outline) {
        check(FT_Stroker_New(f.library, &f.stroker));
        FT_Stroker_Set(f.stroker, 128, FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0);
    }
    int cell = pixels * 2 + 12;
    int columns = 16;
    int w = cell * columns;
    int h = cell * std::max(1, (int(chars.size()) + columns - 1) / columns);
    Bytes rgba(std::size_t(w) * h * 4, 255);
    for (std::size_t i = 3; i < rgba.size(); i += 4) {
        rgba[i] = 0;
    }
    Font out{nullptr,
             int(std::round(float(f.face->height) * pixels / f.face->units_per_EM)),
             int(std::round(float(f.face->ascender) * pixels / f.face->units_per_EM)),
             {}};
    out.baseline += baselineOffset;
    if (sourceSize != 0) {
        out.lineHeight = out.height + lineHeightOffset;
        out.height = heightOverride;
    }
    int idx = 0;
    for (auto cp : chars) {
        const auto glyph = FT_Get_Char_Index(f.face, cp);
        FT_Fixed advance = 0;
        check(FT_Get_Advance(f.face, glyph, FT_LOAD_NO_HINTING, &advance));
        check(FT_Load_Glyph(f.face, glyph, FT_LOAD_NO_BITMAP));
        ScopedGlyph stroked;
        int left = 0;
        int top = 0;
        int gw = 0;
        int gh = 0;
        if (outline) {
            check(FT_Get_Glyph(f.face->glyph, &stroked.value));
            check(FT_Glyph_StrokeBorder(&stroked.value, f.stroker, false, true));
            check(FT_Glyph_To_Bitmap(&stroked.value, FT_RENDER_MODE_NORMAL, nullptr, true));
            auto b = reinterpret_cast<FT_BitmapGlyph>(stroked.value);
            left = b->left;
            top = b->top;
            gw = int(b->bitmap.width);
            gh = int(b->bitmap.rows);
        }
        check(FT_Render_Glyph(f.face->glyph, FT_RENDER_MODE_NORMAL));
        if (!outline) {
            left = f.face->glyph->bitmap_left;
            top = f.face->glyph->bitmap_top;
            gw = int(f.face->glyph->bitmap.width);
            gh = int(f.face->glyph->bitmap.rows);
        }
        if (gw > cell || gh > cell) {
            throw std::runtime_error("glyph_exceeds_atlas_cell");
        }
        int x = (idx % columns) * cell;
        int y = (idx / columns) * cell;
        ++idx;
        const auto& base = f.face->glyph->bitmap;
        for (int row = 0; row < gh; ++row) {
            for (int col = 0; col < gw; ++col) {
                int alpha = 0;
                if (outline) {
                    auto b = reinterpret_cast<FT_BitmapGlyph>(stroked.value);
                    alpha = b->bitmap.buffer[row * b->bitmap.pitch + col];
                }
                int bx = col + left - f.face->glyph->bitmap_left;
                int by = row - top + f.face->glyph->bitmap_top;
                if (bx >= 0 && by >= 0 && bx < int(base.width) && by < int(base.rows)) {
                    int a = base.buffer[by * base.pitch + bx];
                    alpha = outline ? std::max(0, alpha - a) : a;
                }
                // Original global sil_freetype_antialias is 1 (live value),
                // independent of the texture filtering flag font_set_antialias.
                rgba[(std::size_t(y + row) * w + x + col) * 4 + 3] =
                    static_cast<unsigned char>(alpha);
            }
        }
        float adv = std::round(advance / 65536.f);
        out.glyphs.emplace(cp, Glyph{x, y, gw, gh, top, float(left), adv - left - gw});
    }
    out.atlas = texture(rgba.data(), w, h);
    return fonts_.emplace(std::move(key), std::move(out)).first->second;
}

#ifdef __vita__
bool Renderer::buildVitaFreeTypeFont(Font& f, int physPixels) {
    if (vitaTtfBytes_.empty()) {
        try {
            vitaTtfBytes_ = archive_.read("fonts/zh-Hans/black.ttf");
        } catch (...) {
            return false;
        }
    }
    if (vitaTtfBytes_.empty()) {
        return false;
    }
    Face face;
    if (FT_Init_FreeType(&face.library) != 0 ||
        FT_New_Memory_Face(face.library,
                           vitaTtfBytes_.data(),
                           FT_Long(vitaTtfBytes_.size()),
                           0,
                           &face.face) != 0 ||
        FT_Set_Pixel_Sizes(face.face, 0, FT_UInt(physPixels)) != 0) {
        return false;
    }
    std::set<std::uint32_t> chars;
    for (const auto& [cp, _] : f.glyphs) {
        if (cp >= 32) {
            chars.insert(cp);
        }
    }
    for (std::uint32_t cp = 32; cp <= 126; ++cp) {
        chars.insert(cp);
    }
    for (std::uint32_t cp = 0xA0; cp <= 0xFF; ++cp) {
        chars.insert(cp);
    }
    struct Rendered {
        std::uint32_t cp = 0;
        int w = 0;
        int h = 0;
        int left = 0;
        int top = 0;
        float advance = 0;
        int ox = 0;
        int oy = 0;
        std::vector<unsigned char> alpha;
    };
    std::vector<Rendered> rendered;
    rendered.reserve(chars.size());
    int maxW = 1;
    for (auto cp : chars) {
        const auto gi = FT_Get_Char_Index(face.face, cp);
        if (gi == 0 && cp != 32) {
            continue;
        }
        if (FT_Load_Glyph(face.face, gi, FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT) != 0 ||
            FT_Render_Glyph(face.face->glyph, FT_RENDER_MODE_NORMAL) != 0) {
            continue;
        }
        const auto& slot = face.face->glyph;
        const auto& bmp = slot->bitmap;
        Rendered item;
        item.cp = cp;
        item.w = int(bmp.width);
        item.h = int(bmp.rows);
        item.left = slot->bitmap_left;
        item.top = slot->bitmap_top;
        item.advance = std::round(float(slot->advance.x) / 64.f);
        if (item.w > 0 && item.h > 0) {
            item.alpha.resize(std::size_t(item.w) * std::size_t(item.h));
            for (int r = 0; r < item.h; ++r) {
                for (int c = 0; c < item.w; ++c) {
                    item.alpha[std::size_t(r) * std::size_t(item.w) + std::size_t(c)] =
                        bmp.buffer[r * bmp.pitch + c];
                }
            }
            maxW = std::max(maxW, item.w);
        }
        rendered.push_back(std::move(item));
    }
    if (rendered.empty()) {
        return false;
    }
    std::sort(rendered.begin(), rendered.end(), [](const Rendered& a, const Rendered& b) {
        return a.h != b.h ? a.h > b.h : a.w > b.w;
    });
    const int pad = 2;
    const int atlasW = std::max(256, maxW + pad * 2);
    int penX = pad;
    int penY = pad;
    int rowH = 0;
    for (auto& item : rendered) {
        if (item.w == 0 || item.h == 0) {
            continue;
        }
        if (penX + item.w + pad > atlasW) {
            penX = pad;
            penY += rowH + pad;
            rowH = 0;
        }
        item.ox = penX;
        item.oy = penY;
        penX += item.w + pad;
        rowH = std::max(rowH, item.h);
    }
    const int atlasH = std::max(16, penY + rowH + pad);
    Bytes rgba(std::size_t(atlasW) * std::size_t(atlasH) * 4, 255);
    for (std::size_t i = 0; i < std::size_t(atlasW) * std::size_t(atlasH); ++i) {
        rgba[i * 4 + 3] = 0;
    }
    f.nativeGlyphs.clear();
    for (const auto& item : rendered) {
        if (item.w > 0 && item.h > 0) {
            for (int r = 0; r < item.h; ++r) {
                const std::size_t dstRow = std::size_t(item.oy + r) * std::size_t(atlasW);
                const std::size_t srcRow = std::size_t(r) * std::size_t(item.w);
                for (int c = 0; c < item.w; ++c) {
                    rgba[(dstRow + std::size_t(item.ox + c)) * 4 + 3] =
                        item.alpha[srcRow + std::size_t(c)];
                }
            }
        }
        f.nativeGlyphs.emplace(
            item.cp,
            Font::NativeGlyph{
                item.ox, item.oy, item.w, item.h, item.left, item.top, item.advance});
        // Sync logical glyph advances so measure()/bounds()/wrappedLines() match
        // the native FreeType glyphs exactly (preventing any box overflow).
        const float logicalAdv = item.advance / 0.75f;
        const float logicalPre = float(item.left) / 0.75f;
        const int logicalW = item.w > 0 ? std::max(1, int(std::round(float(item.w) / 0.75f))) : 0;
        const int logicalH = item.h > 0 ? std::max(1, int(std::round(float(item.h) / 0.75f))) : 0;
        const int logicalAsc = int(std::round(float(item.top) / 0.75f));
        const float logicalPost = logicalAdv - logicalPre - float(logicalW);
        auto it = f.glyphs.find(item.cp);
        if (it != f.glyphs.end()) {
            it->second.w = logicalW;
            it->second.h = logicalH;
            it->second.ascent = logicalAsc;
            it->second.pre = logicalPre;
            it->second.post = logicalPost;
        } else {
            f.glyphs.emplace(
                item.cp,
                Glyph{0, 0, logicalW, logicalH, logicalAsc, logicalPre, logicalPost});
        }
    }
    // Store the rasterized physical pixel size under sentinel codepoint 0 so
    // scaled draws (e.g. Hangar/Upgrades ship name at 3x, headers at 2x) can
    // lazily cache an exact 1:1 FreeType atlas at the target OLED pixel size.
    f.nativeGlyphs.emplace(0, Font::NativeGlyph{0, 0, 0, physPixels, 0, 0, 0.f});
    f.nativeAtlas = texture(rgba.data(), atlasW, atlasH, false);
    f.vitaMode = Font::VitaFontMode::FreeType;
    return true;
}
#endif
} // namespace ftl
