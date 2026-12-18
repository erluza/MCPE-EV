#include "gpu/font.h"
#include <cmath>

#include "gpu/sprite.h"
#include "gpu/gu.h"
#include "client/i18n.h"

#include <cstring>

namespace {
const int CELL = 8;
const int COLS = 16;
const int LINE_HEIGHT = 10;

// UTF-8 decoder with a Latin-1 fallback for legacy single-byte strings.
unsigned int nextCodepoint(const unsigned char*& p) {
    unsigned char b = *p;
    if (b < 0x80) {
        p++;
        return b;
    }
    if ((b & 0xE0) == 0xC0 && p[1] && (p[1] & 0xC0) == 0x80) {
        unsigned int cp = ((unsigned int)(b & 0x1F) << 6) | (unsigned int)(p[1] & 0x3F);
        p += 2;
        return cp;
    }
    if ((b & 0xF0) == 0xE0 && p[1] && p[2] &&
        (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
        unsigned int cp = ((unsigned int)(b & 0x0F) << 12) |
                          ((unsigned int)(p[1] & 0x3F) << 6) |
                          (unsigned int)(p[2] & 0x3F);
        p += 3;
        return cp;
    }
    p++;
    return b;
}

// Map a Unicode code point onto one or two 8x8 cells of default8.png.
// The high half of the vanilla atlas is CP437; a handful of missing
// Western-European letters live in repurposed box-drawing cells.
int glyphCells(unsigned int cp, unsigned char out[2]) {
    if (cp >= 0x20 && cp <= 0x7E) { out[0] = (unsigned char)cp; return 1; }
    if (cp == 0x00A0) { out[0] = ' '; return 1; }
    if (cp == 0x2019) { out[0] = '\''; return 1; }
    if (cp == 0x0153) { out[0] = 'o'; out[1] = 'e'; return 2; }
    if (cp == 0x0152) { out[0] = 'O'; out[1] = 'E'; return 2; }
    static const struct { unsigned short cp; unsigned char cell; } kMap[] = {
        { 0x00A1, 0xAD }, { 0x00BF, 0xA8 }, { 0x00C0, 0xC0 }, { 0x00C1, 0xC1 },
        { 0x00C2, 0xC2 }, { 0x00C3, 0xC3 }, { 0x00C4, 0x8E }, { 0x00C9, 0x90 },
        { 0x00CA, 0xCA }, { 0x00D6, 0x99 }, { 0x00DC, 0x9A }, { 0x00DF, 0xE1 },
        { 0x00E0, 0x85 }, { 0x00E1, 0xA0 }, { 0x00E2, 0x83 }, { 0x00E3, 0xB0 },
        { 0x00E4, 0x84 }, { 0x00E7, 0x87 }, { 0x00E8, 0x8A }, { 0x00E9, 0x82 },
        { 0x00EA, 0x88 }, { 0x00ED, 0xA1 }, { 0x00EE, 0x8C }, { 0x00F1, 0xA4 },
        { 0x00F3, 0xA2 }, { 0x00F4, 0x93 }, { 0x00F5, 0xB1 }, { 0x00F6, 0x94 },
        { 0x00FA, 0xA3 }, { 0x00FB, 0x96 }, { 0x00FC, 0x81 },
    };
    for (unsigned i = 0; i < sizeof(kMap) / sizeof(kMap[0]); i++)
        if (kMap[i].cp == cp) { out[0] = kMap[i].cell; return 1; }
    out[0] = '?';
    return 1;
}
}

bool fontLoad(const char* path, Font* out) {
    if (!textureLoad(path, &out->tex))
        return false;
    out->lineHeight = LINE_HEIGHT;

    const unsigned char* px = (const unsigned char*)out->tex.data;
    const int stride = out->tex.texW;

    for (int i = 0; i < 256; i++) {
        int xt = i % COLS;
        int yt = i / COLS;
        int cellX = xt * CELL;
        int cellY = yt * CELL;

        int x = CELL - 1;
        for (; x >= 0; x--) {
            bool emptyColumn = true;
            for (int y = 0; y < CELL && emptyColumn; y++) {
                int px_x = cellX + x;
                int px_y = cellY + y;
                unsigned char alpha = px[((size_t)px_y * stride + px_x) * 4 + 3];
                if (alpha > 0)
                    emptyColumn = false;
            }
            if (!emptyColumn)
                break;
        }

        if (i == ' ')
            x = 4 - 2;
        out->charWidth[i] = (unsigned char)(x + 2);

        int b = CELL - 1;
        for (; b >= 0; b--) {
            bool emptyRow = true;
            for (int q = 0; q < CELL && emptyRow; q++) {
                unsigned char a = px[((size_t)(cellY + b) * stride + (cellX + q)) * 4 + 3];
                if (a > 0) emptyRow = false;
            }
            if (!emptyRow) break;
        }
        out->charBottom[i] = (unsigned char)(b + 1);
    }
    return true;
}

int fontTextInkRowsRaw(const Font* f, const char* text) {
    int rows = 0;
    const unsigned char* p = (const unsigned char*)text;
    while (p && *p) {
        unsigned int cp = nextCodepoint(p);
        if (cp == '\n') continue;
        unsigned char cells[2];
        int n = glyphCells(cp, cells);
        for (int i = 0; i < n; i++) {
            const int b = f->charBottom[cells[i]];
            if (b > rows) rows = b;
        }
    }
    return rows;
}

int fontTextInkRows(const Font* f, const char* text) {
    return fontTextInkRowsRaw(f, i18nText(text));
}

void fontFree(Font* f) {
    textureFree(&f->tex);
    memset(f, 0, sizeof(*f));
}

static void drawGlyphs(const Font* f, float x, float y, const char* text, unsigned int color, float scale) {

    const int ditherPrev = guDitherWanted();
    guSetDither(0);

    textureBind(&f->tex);

    float cursorX = x, cursorY = y;
    const unsigned char* p = (const unsigned char*)text;
    while (p && *p) {
        unsigned int cp = nextCodepoint(p);
        if (cp == '\n') {
            cursorX = x;
            cursorY += f->lineHeight * scale;
            continue;
        }
        unsigned char cells[2];
        int n = glyphCells(cp, cells);
        for (int i = 0; i < n; i++) {
            unsigned char ch = cells[i];
            int xt = ch % COLS;
            int yt = ch / COLS;

            spriteDraw(&f->tex, floorf(cursorX + 0.5f), floorf(cursorY + 0.5f),
                       CELL * scale, CELL * scale,
                      (float)(xt * CELL), (float)(yt * CELL), (float)CELL, (float)CELL,
                      color);
            cursorX += f->charWidth[ch] * scale;
        }
    }
    guSetDither(ditherPrev);
}

void fontDrawTextRaw(const Font* f, float x, float y, const char* text, unsigned int color, float scale) {
    if (!text) return;
    drawGlyphs(f, x, y, text, color, scale);
}

void fontDrawText(const Font* f, float x, float y, const char* text, unsigned int color, float scale) {
    fontDrawTextRaw(f, x, y, i18nText(text), color, scale);
}

void fontDrawTextShadowRaw(const Font* f, float x, float y, const char* text, unsigned int color, float scale) {
    if (!text) return;
    unsigned int alphaByte = color & 0xFF000000u;
    unsigned int shadow = ((color & 0x00FCFCFCu) >> 2) | alphaByte;

    float off = floorf(scale); if (off < 1.0f) off = 1.0f;
    drawGlyphs(f, x + off, y + off, text, shadow, scale);
    drawGlyphs(f, x, y, text, color, scale);
}

void fontDrawTextShadow(const Font* f, float x, float y, const char* text, unsigned int color, float scale) {
    fontDrawTextShadowRaw(f, x, y, i18nText(text), color, scale);
}

void fontDrawTransformed(const Font* f, float x, float y, const char* text,
                         unsigned int color, float rotDeg, float scale,
                         bool centered) {
    text = i18nText(text);
    float len = (float)fontTextWidthRaw(f, text);
    const float a  = rotDeg * 3.14159265f / 180.0f;
    const float cs = cosf(a) * scale, sn = sinf(a) * scale;
    const float startX = centered ? -len * 0.5f : 0.0f;

    unsigned int shadow = ((color & 0x00FCFCFCu) >> 2) | (color & 0xFF000000u);
    textureBind(&f->tex);
    for (int pass = 0; pass < 2; pass++) {
        const float off = (pass == 0) ? 1.0f : 0.0f;
        const unsigned int col = (pass == 0) ? shadow : color;
        float cursorX = startX;
        const unsigned char* p = (const unsigned char*)text;
        while (p && *p) {
            unsigned int cp = nextCodepoint(p);
            unsigned char cells[2];
            int n = glyphCells(cp, cells);
            for (int i = 0; i < n; i++) {
                unsigned char ch = cells[i];
                spriteDrawRot(&f->tex, x, y, cs, sn,
                              cursorX + off, off, (float)CELL, (float)CELL,
                              (float)((ch % COLS) * CELL), (float)((ch / COLS) * CELL),
                              (float)CELL, (float)CELL, col);
                cursorX += f->charWidth[ch];
            }
        }
    }
}

int fontTextWidthRaw(const Font* f, const char* text) {
    int maxLen = 0, len = 0;
    const unsigned char* p = (const unsigned char*)text;
    while (p && *p) {
        unsigned int cp = nextCodepoint(p);
        if (cp == '\n') {
            if (len > maxLen) maxLen = len;
            len = 0;
        } else {
            unsigned char cells[2];
            int n = glyphCells(cp, cells);
            for (int i = 0; i < n; i++)
                len += f->charWidth[cells[i]];
        }
    }
    return len > maxLen ? len : maxLen;
}

int fontTextWidth(const Font* f, const char* text) {
    return fontTextWidthRaw(f, i18nText(text));
}
