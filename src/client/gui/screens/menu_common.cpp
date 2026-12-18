
#include "client/gui/screens/skin_page.h"
#include <pspgu.h>
#include <pspkernel.h>
#include <pspctrl.h>
#include <psputility.h>
#include <cstdio>
#include <cstring>
#include <cmath>

#include "client/gui/screens/menu.h"
#include "client/gui/screens/control_scheme.h"
#include "client/i18n.h"
#include "client/gui/screens/panorama.h"
#include "client/gui/hud.h"
#include "gpu/gu.h"
#include "gpu/button_icons.h"
#include "world/level/tile/entity/sign_tile_entity.h"
#include "network/mcpe_client.h"

unsigned int g_heldButtons = 0;

unsigned int menuSelectionSig(const MenuState& s) {
    unsigned int h = 2166136261u;
    const int fields[] = {
        (int)s.screen, s.worldSelected, s.deleteSelected, s.createSelected,
        s.newWorldGamemode, s.uiRow, s.topSelected, s.selected,
        s.joinUiRow, s.joinBarSel, s.joinRow, s.joinEditMode, s.addSelected,
        s.optFocus, s.optCategory, s.optTabHighlight, s.optItemHighlight,
    };
    for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
        h = (h ^ (unsigned int)fields[i]) * 16777619u;
    h = (h ^ optionsValueSig()) * 16777619u;
    return (h ^ skinPageSig()) * 16777619u;
}

void drawRect(float x, float y, float w, float h, unsigned int color) {
    guiFill(x, y, w, h, color);
}

void uiDraw(MenuState& s, float x, float y, float w, float h,
            float tsx, float tsy, float asx, float asy,
            float sw, float sh, unsigned int tint) {

    Texture* tex = s.haveTouch ? &s.touchGui : &s.guiAtlas;
    float sx = s.haveTouch ? tsx : asx, sy = s.haveTouch ? tsy : asy;
    textureBind(tex);
    spriteDraw(tex, x, y, w, h, sx, sy, sw, sh, tint);
}

void guiOptionSwitch(MenuState& s, float x, float y, float w, float h,
                     bool on, bool hovered, unsigned int tint, float scale) {

    (void)hovered;
    if (scale < 1.5f) scale = 1.0f; else scale = 2.0f;
    const float dw = TOGGLE_CELL_W * scale, dh = TOGGLE_CELL_H * scale;
    const float px = floorf(x * UI_SCALE + (w * UI_SCALE - dw) / 2.0f);
    const float py = floorf(y * UI_SCALE + (h * UI_SCALE - dh) / 2.0f);
    float onOff = on ? TOGGLE_CELL_W : 0.0f;
    uiDraw(s, px, py, dw, dh,
           160.0f + onOff, 206.0f, GA_SS_TOGGLE_X + onOff, GA_SS_TOGGLE_Y,
           TOGGLE_CELL_W, TOGGLE_CELL_H, tint);
}

void drawMenuHeader(MenuState& s, const char* title, float x, float w, float h, float textScale,
                    float titleX, float titleW) {
    uiDraw(s, x * UI_SCALE, MENU_BAR_Y * UI_SCALE, 2.0f * UI_SCALE, (h - 1.0f) * UI_SCALE,
           150.0f, 26.0f, GA_HDR_LEFT_X, GA_HDR_LEFT_Y, 2.0f, 25.0f, WHITE);
    uiDraw(s, (x + 2.0f) * UI_SCALE, MENU_BAR_Y * UI_SCALE, (w - 4.0f) * UI_SCALE, (h - 1.0f) * UI_SCALE,
           153.0f, 26.0f, GA_HDR_BODY_X, GA_HDR_BODY_Y, 8.0f, 25.0f, WHITE);
    uiDraw(s, (x + w - 2.0f) * UI_SCALE, MENU_BAR_Y * UI_SCALE, 2.0f * UI_SCALE, (h - 1.0f) * UI_SCALE,
           162.0f, 26.0f, GA_HDR_RIGHT_X, GA_HDR_RIGHT_Y, 2.0f, 25.0f, WHITE);
    uiDraw(s, x * UI_SCALE, (MENU_BAR_Y + h - 1.0f) * UI_SCALE, w * UI_SCALE, 3.0f * UI_SCALE,
           153.0f, 52.0f, GA_HDR_SHADOW_X, GA_HDR_SHADOW_Y, 8.0f, 3.0f, WHITE);
    if (!title || !s.haveFont) return;

    if (titleW <= 0.0f) { titleX = x; titleW = w; }
    float tw = fontTextWidth(&s.font, title) * textScale;

    while (textScale > 1.0f && tw > titleW * UI_SCALE) {
        textScale -= 1.0f;
        tw = fontTextWidth(&s.font, title) * textScale;
    }
    fontDrawTextShadow(&s.font, (titleX + titleW / 2.0f) * UI_SCALE - tw / 2.0f,
                       (MENU_BAR_Y + h / 2.0f) * UI_SCALE - 4.0f * textScale, title, 0xFFE0E0E0u, textScale);
}

float menuBarButtonW(MenuState& s, const char* label) {
    if (!s.haveFont) return 38.0f * MENU_PX;

    return (fontTextWidth(&s.font, label) * MENU_BAR_TEXT + 14.0f) * MENU_PX;
}

void menuBarButton(MenuState& s, float x, float w, const char* label, bool hovered) {
    guiTButton(s, x, MENU_BAR_Y + MENU_BAR_BTNY, w, MENU_BAR_BTNH, hovered, MENU_BEVEL);
    guiTButtonLabel(s, x, MENU_BAR_Y + MENU_BAR_BTNY, w, MENU_BAR_BTNH, label, hovered, true, MENU_BAR_TEXT);
}

void drawTextField(MenuState& s, float x, float y, float w, float h,
                   const char* text, const char* placeholder, bool focused, float scale) {
    const unsigned int FILL   = 0xFF353737u;
    const unsigned int BORDER = 0xFF606067u;
    drawRect(x * UI_SCALE, y * UI_SCALE, w * UI_SCALE, h * UI_SCALE, FILL);

    unsigned int edge = focused ? 0xFFFFFFFFu : BORDER;
    drawRect(x * UI_SCALE, y * UI_SCALE, w * UI_SCALE, UI_SCALE, edge);
    drawRect(x * UI_SCALE, (y + h - 1.0f) * UI_SCALE, w * UI_SCALE, UI_SCALE, edge);
    drawRect(x * UI_SCALE, y * UI_SCALE, UI_SCALE, h * UI_SCALE, edge);
    drawRect((x + w - 1.0f) * UI_SCALE, y * UI_SCALE, UI_SCALE, h * UI_SCALE, edge);
    if (!s.haveFont) return;
    bool empty = !text || !text[0];
    const char* shown = empty ? placeholder : text;
    if (!shown || !shown[0]) return;

    fontDrawTextClipped(&s.font, (x + 5.0f) * UI_SCALE, (y + h / 2.0f) * UI_SCALE - 4.0f * scale,
                        shown, empty ? 0xFF808080u : 0xFFFFFFFFu, scale,
                        (w - 10.0f) * UI_SCALE / scale);
}

void drawHeaderBar(MenuState& s, bool shadow) {
    if (!s.haveGui) { guiFill(0, 0, G(VW), G(HEADER_H), 0xFF5B535Fu); return; }
    textureBind(&s.guiAtlas);
    spriteDraw(&s.guiAtlas, 0,             0, G(2),      G(HEADER_H), GA_HDR_LEFT,  0xFFFFFFFFu);
    spriteDraw(&s.guiAtlas, G(2),          0, G(VW - 4), G(HEADER_H), GA_HDR_BODY,  0xFFFFFFFFu);
    spriteDraw(&s.guiAtlas, G(VW - 2),     0, G(2),      G(HEADER_H), GA_HDR_RIGHT, 0xFFFFFFFFu);
    if (shadow)
        spriteDraw(&s.guiAtlas, 0, G(HEADER_H), G(VW), G(3), GA_HDR_SHADOW, 0xFFFFFFFFu);
}

void drawWindowFrame(MenuState& s) {
    drawNinePatch(s, GA_SS_WINDOW_X, GA_SS_WINDOW_Y, 16, 16, 4, 0, 0, VW, VH);
    drawHeaderBar(s);
}

void drawHeaderTitle(MenuState& s, const char* title, unsigned int color,
                     float centreX, float width) {
    if (!s.haveFont) return;
    float tw = fontTextWidth(&s.font, title) * UI_SCALE;
    fontDrawTextShadow(&s.font, G(centreX) + (G(width) - tw) / 2.0f,
                       (G(HEADER_H) - 8.0f * UI_SCALE) / 2.0f, title, color, UI_SCALE);
}

void drawDirtBackground(MenuState& s, float y, float h, float uOffset, unsigned int tint) {
    if (!s.haveBg) return;
    if (h < 0.0f) h = VH * UI_SCALE - y;
    textureBind(&s.dirtBg);
    sceGuTexWrap(GU_REPEAT, GU_REPEAT);
    float tileScale = (float)s.dirtBg.realW / (32.0f * UI_SCALE);
    spriteDraw(&s.dirtBg, 0.0f, y, VW * UI_SCALE, h,
               uOffset * tileScale, 0.0f, (VW * UI_SCALE) * tileScale, h * tileScale, tint);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
}

int holdChargeUpdate(HoldCharge& c, int slotKey, int count, bool crossHeld) {
    const int MIN_CHARGE_MS = 200;
    if (crossHeld && count > 0) {
        unsigned int now = sceKernelGetSystemTimeLow();
        if (c.key != slotKey) { c.key = slotKey; c.start = now; }
        int heldMs = (int)((now - c.start) / 1000);
        float share = (heldMs - MIN_CHARGE_MS) / (700.0f + 10.0f * count);
        c.share = share < 0.0f ? 0.0f : (share > 1.0f ? 1.0f : share);
        if (count > 1 && c.share >= 1.0f) { c.reset(); return count; }
        return 0;
    }
    if (c.key == slotKey && count > 0) {
        int heldMs = (int)((sceKernelGetSystemTimeLow() - c.start) / 1000);
        int want = (int)(count * c.share);
        if (want < 1 || heldMs < MIN_CHARGE_MS) want = 1;
        c.reset();
        return want;
    }
    c.reset();
    return 0;
}

#include "gpu/sprite.h"
#include "gpu/gui_atlas.h"

void drawNinePatch(MenuState& s, float sx, float sy, float sw, float sh, float corner,
                   float gx, float gy, float gw, float gh, float destCorner,
                   unsigned int tint) {
    if (!s.haveGui) {
        drawRect(gx * UI_SCALE, gy * UI_SCALE, gw * UI_SCALE, gh * UI_SCALE, 0xFF444444u);
        return;
    }

    const float c = corner, S = UI_SCALE;
    const float dc = (destCorner < 0.0f) ? corner : destCorner;
    const float X0 = floorf(gx * S + 0.5f),        Y0 = floorf(gy * S + 0.5f);
    const float X1 = floorf((gx + gw) * S + 0.5f), Y1 = floorf((gy + gh) * S + 0.5f);
    const float dcp = floorf(dc * S + 0.5f);
    const float xs[4] = { X0, X0 + dcp, X1 - dcp, X1 };
    const float ys[4] = { Y0, Y0 + dcp, Y1 - dcp, Y1 };
    const float us[4] = { 0, c, sw - c, sw };
    const float vs[4] = { 0, c, sh - c, sh };
    textureBind(&s.guiAtlas);
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) {
            float dw = xs[i + 1] - xs[i], dh = ys[j + 1] - ys[j];
            if (dw <= 0 || dh <= 0) continue;
            spriteDraw(&s.guiAtlas, xs[i], ys[j], dw, dh,
                       sx + us[i], sy + vs[j], us[i + 1] - us[i], vs[j + 1] - vs[j], tint);
        }
}

void fontDrawTextClipped(const Font* font, float x, float y, const char* text,
                         unsigned int color, float scale, float maxWidthRaw) {
    text = i18nText(text);
    if (!text) return;
    if (fontTextWidthRaw(font, text) <= maxWidthRaw) {
        fontDrawTextShadowRaw(font, x, y, text, color, scale);
        return;
    }
    char base[132];
    int len = (int)strlen(text);
    if (len > (int)sizeof(base) - 8) len = (int)sizeof(base) - 8;
    memcpy(base, text, (size_t)len);
    base[len] = '\0';

    char out[140];
    while (len > 0) {
        base[len] = '\0';
        snprintf(out, sizeof(out), "%s...", base);
        if (fontTextWidthRaw(font, out) <= maxWidthRaw) {
            fontDrawTextShadowRaw(font, x, y, out, color, scale);
            return;
        }
        len--;
        while (len > 0 && (((unsigned char)base[len] & 0xC0) == 0x80))
            len--;
    }
    fontDrawTextShadowRaw(font, x, y, "...", color, scale);
}

void fontDrawTextWrapped(const Font* font, float x, float y, const char* text,
                         unsigned int color, float scale, float maxWidthRaw) {
    text = i18nText(text);
    if (!text) return;
    float lineH = font->lineHeight * scale;
    char line[160]; line[0] = '\0';
    char word[96];
    const char* p = text;
    while (*p) {
        while (*p == ' ') p++;
        int wl = 0;
        while (*p && *p != ' ' && wl < (int)sizeof(word) - 1) word[wl++] = *p++;
        word[wl] = '\0';
        if (wl == 0) break;

        char trial[256];
        if (line[0]) snprintf(trial, sizeof(trial), "%s %s", line, word);
        else         snprintf(trial, sizeof(trial), "%s", word);

        if (!line[0] || fontTextWidthRaw(font, trial) <= maxWidthRaw) {
            snprintf(line, sizeof(line), "%s", trial);
        } else {
            fontDrawTextShadowRaw(font, x, y, line, color, scale);
            y += lineH;
            snprintf(line, sizeof(line), "%s", word);
        }
    }
    if (line[0]) fontDrawTextShadowRaw(font, x, y, line, color, scale);
}

static bool oskActive = false;
static int oskTarget = 0;

static SignTileEntity* g_oskSign = 0;
static int g_oskSignLine = 0;
static unsigned short oskDesc[128];
static unsigned short oskInText[128];
static unsigned short oskOutText[128];
static SceUtilityOskData oskData;
static SceUtilityOskParams oskParams;

#if defined(PLATFORM_PS2) || defined(__PS2__)
static bool g_ps2OskActive = false;
static char g_ps2OskBuf[128];
static int  g_ps2OskLen = 0;
static int  g_ps2OskMax = 64;
static int  g_ps2OskRow = 0;
static int  g_ps2OskCol = 0;
static bool g_ps2OskShift = false;
static unsigned int g_ps2OskPrevButtons = 0;

static const char* const kPs2OskRows[4] = {
    "1234567890-=",
    "qwertyuiop[]",
    "asdfghjkl;'#",
    "zxcvbnm,./?"
};
static const char* const kPs2OskActions[5] = {
    "SPACE", "SHIFT", "DEL", "OK", "CANCEL"
};

static char ps2OskDisplayChar(int row, int col)
{
    char ch = kPs2OskRows[row][col];
    if (g_ps2OskShift && ch >= 'a' && ch <= 'z')
        ch = (char)(ch - 'a' + 'A');
    return ch;
}


static void ps2OskReadPad(unsigned int& cur, unsigned int& pressed)
{
    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    sceCtrlReadBufferPositive(&pad, 1);
    cur = pad.Buttons;
    pressed = cur & ~g_ps2OskPrevButtons;
    g_ps2OskPrevButtons = cur;
}
#endif

static void finishOsk(MenuState& s)
{
    if (oskTarget == OSK_TARGET_SIGN) {
        char line[SignTileEntity::MAX_LINE_LENGTH + 1];
        int n = 0;
        for (int i = 0; i < SignTileEntity::MAX_LINE_LENGTH && oskOutText[i]; i++)
            line[n++] = (char)oskOutText[i];
        line[n] = 0;

        if (SignTileEntity* live = signEditLive()) {
            live->messages[g_oskSignLine] = line;
            if (McpeNet::client().isPlaying())
                McpeNet::client().sendSignUpdate(live->x, live->y, live->z, live->messages);
        }
        g_oskSign = 0;
        return;
    }

    if (oskTarget == OSK_TARGET_CHAT) {
        char line[112];
        int n = 0;
        for (int i = 0; i < 100 && oskOutText[i]; i++) {
            unsigned int c = oskOutText[i] & 0xFFFFu;
            line[n++] = (c >= 32 && c < 127) ? (char)c : ' ';
        }
        line[n] = 0;
        if (line[0]) McpeNet::client().sendChat(line);
        return;
    }

    char* targetStr = 0;
    int   targetCap = 0;
    switch (oskTarget) {
        case OSK_TARGET_WORLD_NAME: targetStr = s.newWorldName; targetCap = sizeof(s.newWorldName); break;
        case OSK_TARGET_WORLD_SEED: targetStr = s.newWorldSeed; targetCap = sizeof(s.newWorldSeed); break;
        case OSK_TARGET_SRV_NAME:   targetStr = s.addName;      targetCap = sizeof(s.addName);      break;
        case OSK_TARGET_SRV_ADDR:   targetStr = s.addAddr;      targetCap = sizeof(s.addAddr);      break;
        case OSK_TARGET_SRV_PORT:   targetStr = s.addPort;      targetCap = sizeof(s.addPort);      break;
        default: return;
    }

    for (int i = 0; i < targetCap - 1 && oskOutText[i]; i++) {
        targetStr[i] = (char)oskOutText[i];
        targetStr[i+1] = 0;
    }
    if (oskOutText[0] == 0) targetStr[0] = 0;
}

void startOsk(int target, const char* desc, const char* intext, int maxLen) {
    oskTarget = target;
    memset(&oskData, 0, sizeof(oskData));
    memset(&oskParams, 0, sizeof(oskParams));
    memset(oskDesc, 0, sizeof(oskDesc));
    memset(oskInText, 0, sizeof(oskInText));
    memset(oskOutText, 0, sizeof(oskOutText));

    for (int i = 0; desc[i] && i < 127; i++) oskDesc[i] = desc[i];
    for (int i = 0; intext[i] && i < 127; i++) oskInText[i] = intext[i];

    oskData.language = PSP_UTILITY_OSK_LANGUAGE_DEFAULT;
    oskData.lines = 1;
    oskData.unk_24 = 1;

    oskData.inputtype = PSP_UTILITY_OSK_INPUTTYPE_ALL;
    oskData.desc = oskDesc;
    oskData.intext = oskInText;
    if (maxLen > 64) maxLen = 64;

    oskData.outtextlength = (int)(sizeof(oskOutText) / sizeof(oskOutText[0]));
    oskData.outtextlimit  = maxLen;
    oskData.outtext = oskOutText;

#if defined(PLATFORM_PS2) || defined(__PS2__)
    g_ps2OskActive = true;
    g_ps2OskLen = 0;
    g_ps2OskMax = maxLen > 0 ? maxLen : 1;
    if (g_ps2OskMax > 100) g_ps2OskMax = 100;
    for (int i = 0; i < g_ps2OskMax && intext[i]; i++)
        g_ps2OskBuf[g_ps2OskLen++] = intext[i];
    g_ps2OskBuf[g_ps2OskLen] = 0;
    g_ps2OskRow = 0;
    g_ps2OskCol = 0;
    g_ps2OskShift = false;
    {
        SceCtrlData pad;
        memset(&pad, 0, sizeof(pad));
        sceCtrlReadBufferPositive(&pad, 1);
        g_ps2OskPrevButtons = pad.Buttons;
    }
    oskActive = true;
    guSuspendForDialog();
    return;
#else
    oskParams.base.size = sizeof(oskParams);
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_LANGUAGE, &oskParams.base.language);
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_UNKNOWN, &oskParams.base.buttonSwap);
    oskParams.base.graphicsThread = 17;
    oskParams.base.accessThread = 19;
    oskParams.base.fontThread = 18;
    oskParams.base.soundThread = 16;
    oskParams.datacount = 1;
    oskParams.data = &oskData;

    sceUtilityOskInitStart(&oskParams);
    oskActive = true;

    guSuspendForDialog();
#endif
}

void signStartEdit(SignTileEntity* ste) {
    if (!ste) return;
    g_signEditing = ste;
    signEditRemember(ste->x, ste->y, ste->z);
    ste->selectedLine = 0;
}

void signOskForget() { g_oskSign = 0; }

void signEditLine(int line) {
    SignTileEntity* ste = signEditLive();
    if (!ste || line < 0 || line >= SignTileEntity::NUM_LINES) return;
    g_oskSign = ste;
    g_oskSignLine = line;
    char desc[24];
    snprintf(desc, sizeof(desc), "%s", i18nFormat("Sign line %d:", line + 1));
    startOsk(OSK_TARGET_SIGN, desc, g_oskSign->messages[line].c_str(),
             SignTileEntity::MAX_LINE_LENGTH);
}

bool menuOskUpdate(MenuState& s) {
    if (!oskActive) return false;

#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (g_ps2OskActive) {
        unsigned int cur = 0, pressed = 0;
        ps2OskReadPad(cur, pressed);

        const int actionCount = 5;
        const bool onActionRow = (g_ps2OskRow == 4);
        const int colCount = onActionRow ? actionCount : 12;

        if (pressed & PSP_CTRL_LEFT) {
            if (g_ps2OskCol > 0) g_ps2OskCol--;
            else g_ps2OskCol = colCount - 1;
        }
        if (pressed & PSP_CTRL_RIGHT) {
            if (g_ps2OskCol < colCount - 1) g_ps2OskCol++;
            else g_ps2OskCol = 0;
        }
        if (pressed & PSP_CTRL_UP) {
            if (g_ps2OskRow == 0) {
                g_ps2OskRow = 4;
                int a = g_ps2OskCol / 2; if (a > 4) a = 4;
                g_ps2OskCol = a;
            } else if (g_ps2OskRow == 4) {
                g_ps2OskRow = 3;
                int c = g_ps2OskCol * 2 + 1; if (c > 11) c = 11;
                g_ps2OskCol = c;
            } else {
                g_ps2OskRow--;
            }
        }
        if (pressed & PSP_CTRL_DOWN) {
            if (g_ps2OskRow == 4) {
                g_ps2OskRow = 0;
                int c = g_ps2OskCol * 2 + 1; if (c > 11) c = 11;
                g_ps2OskCol = c;
            } else if (g_ps2OskRow == 3) {
                g_ps2OskRow = 4;
                int a = g_ps2OskCol / 2; if (a > 4) a = 4;
                g_ps2OskCol = a;
            } else {
                g_ps2OskRow++;
            }
        }

        if (pressed & PSP_CTRL_TRIANGLE) g_ps2OskShift = !g_ps2OskShift;
        if (pressed & PSP_CTRL_SQUARE) {
            if (g_ps2OskLen > 0) g_ps2OskBuf[--g_ps2OskLen] = 0;
        }

        bool closed = false;
        bool cancelled = false;
        if (pressed & PSP_CTRL_CIRCLE) {
            closed = true; cancelled = true;
        } else if (pressed & PSP_CTRL_START) {
            closed = true;
        } else if (pressed & PSP_CTRL_CROSS) {
            if (!onActionRow) {
                if (g_ps2OskLen < g_ps2OskMax) {
                    g_ps2OskBuf[g_ps2OskLen++] = ps2OskDisplayChar(g_ps2OskRow, g_ps2OskCol);
                    g_ps2OskBuf[g_ps2OskLen] = 0;
                }
            } else {
                switch (g_ps2OskCol) {
                    case 0: // SPACE
                        if (g_ps2OskLen > 0 && g_ps2OskLen < g_ps2OskMax) {
                            g_ps2OskBuf[g_ps2OskLen++] = ' ';
                            g_ps2OskBuf[g_ps2OskLen] = 0;
                        }
                        break;
                    case 1: // SHIFT
                        g_ps2OskShift = !g_ps2OskShift;
                        break;
                    case 2: // DEL
                        if (g_ps2OskLen > 0) g_ps2OskBuf[--g_ps2OskLen] = 0;
                        break;
                    case 3: // OK
                        closed = true;
                        break;
                    case 4: // CANCEL
                        closed = true; cancelled = true;
                        break;
                    default: break;
                }
            }
        }

        if (closed) {
            memset(oskOutText, 0, sizeof(oskOutText));
            if (!cancelled) {
                for (int i = 0; i < g_ps2OskLen && i < 127; i++)
                    oskOutText[i] = (unsigned short)(unsigned char)g_ps2OskBuf[i];
            }
            g_ps2OskActive = false;
            oskActive = false;
            guResumeFromDialog();
            finishOsk(s);
            return true;
        }

        guDialogBegin(0xFF000000u);
        guOrtho();
        sceGuDisable(GU_DEPTH_TEST);
        textureBindLastBoundReset();
        drawDirtBackground(s);
        drawRect(0.0f, 0.0f, 480.0f, 272.0f, 0x70000000u);
        drawRect(22.0f, 6.0f, 436.0f, 258.0f, 0xC0101014u);
        drawRect(24.0f, 8.0f, 432.0f, 254.0f, 0xC01E2228u);

        if (s.haveFont) {
            char desc[128];
            int dn = 0;
            for (int i = 0; i < 127 && oskDesc[i]; i++)
                desc[dn++] = (char)(oskDesc[i] & 0xFF);
            desc[dn] = 0;
            fontDrawTextShadow(&s.font, 34.0f, 16.0f, desc[0] ? desc : "Enter text",
                               0xFFA0FFFFu, 1.5f);

            drawRect(30.0f, 36.0f, 420.0f, 26.0f, 0xFF000000u);
            drawRect(31.0f, 37.0f, 418.0f, 24.0f, 0xFF202830u);
            char field[160];
            snprintf(field, sizeof(field), "%s_", g_ps2OskBuf);
            fontDrawTextClipped(&s.font, 36.0f, 43.0f, field, 0xFFFFFFFFu, 1.5f, 404.0f);

            const float gx = 36.0f, gy = 72.0f;
            const float cw = 34.0f, chh = 26.0f;
            for (int r = 0; r < 4; ++r) {
                for (int c = 0; c < 12; ++c) {
                    float x = gx + c * cw;
                    float y = gy + r * chh;
                    bool sel = (g_ps2OskRow == r && g_ps2OskCol == c);
                    drawRect(x + 1.0f, y + 1.0f, cw - 2.0f, chh - 2.0f,
                             sel ? 0xFF3A6EA5u : 0xFF2B3038u);
                    char buf[2] = { ps2OskDisplayChar(r, c), 0 };
                    float tw = (float)fontTextWidth(&s.font, buf) * 1.25f;
                    fontDrawTextShadow(&s.font, x + (cw - tw) * 0.5f,
                                       y + (chh - 10.0f) * 0.5f, buf,
                                       sel ? 0xFFFFFF80u : 0xFFFFFFFFu, 1.25f);
                }
            }
            const float ay = gy + 4 * chh;
            const float abw = (cw * 12.0f) / 5.0f;
            for (int a = 0; a < 5; ++a) {
                float x = gx + a * abw;
                bool sel = (g_ps2OskRow == 4 && g_ps2OskCol == a);
                drawRect(x + 1.0f, ay + 1.0f, abw - 2.0f, chh - 2.0f,
                         sel ? 0xFF3A6EA5u : 0xFF2B3038u);
                const char* label = kPs2OskActions[a];
                float tw = (float)fontTextWidth(&s.font, label) * 1.0f;
                fontDrawTextShadow(&s.font, x + (abw - tw) * 0.5f,
                                   ay + (chh - 8.0f) * 0.5f, label,
                                   sel ? 0xFFFFFF80u : 0xFFFFFFFFu, 1.0f);
            }
            fontDrawTextClipped(&s.font, 34.0f, 238.0f,
                                "D-Pad Move  X Select  O Cancel  [] Delete  /\\ Shift  Start OK",
                                0xFFB0B0B0u, 1.0f, 412.0f);
        }

        guDialogEnd();
        guDialogPresent();
        return true;
    }
#endif

    int status = sceUtilityOskGetStatus();

    if (status == PSP_UTILITY_DIALOG_QUIT ||
        status == PSP_UTILITY_DIALOG_FINISHED) {
        sceUtilityOskShutdownStart();
    } else if (status == PSP_UTILITY_DIALOG_NONE) {
        oskActive = false;
        guResumeFromDialog();
        finishOsk(s);
        return true;
    }

    guDialogBegin(0xFF000000u);

    guOrtho();
    sceGuDisable(GU_DEPTH_TEST);

    textureBindLastBoundReset();
    drawDirtBackground(s);
    guDialogEnd();
    if (status == PSP_UTILITY_DIALOG_VISIBLE) {
        sceUtilityOskUpdate(1);

        guWaitGeIdle();
    }
    guDialogPresent();
    return true;
}

Texture g_btnIcons;
bool    g_btnIconsHave = false;

void drawNameTag(MenuState& s, float centreX, float y, const char* name, float scale) {
    if (!s.haveFont || !name || !name[0]) return;

    const float half = (float)(fontTextWidth(&s.font, name) / 2) * scale;
    drawRect(centreX - half - scale, y - scale, (half + scale) * 2.0f, 9.0f * scale,
             0x40000000u);
    fontDrawText(&s.font, centreX - half, y, name, 0xFFFFFFFFu, scale);
}

void buttonHintsDraw(MenuState& s, const ButtonHint* hints, int n, float y, float scale) {
    if (!g_btnIconsHave || !s.haveFont) return;

    const float BASE_H = 15.0f;
    const float MID    = (BASE_H - 1.0f) * 0.5f;

    const float TEXT_TOP = floorf(MID - 3.0f + 0.5f);
    float x = 6.0f;
    for (int i = 0; i < n; i++) {

        const bool held = (g_heldButtons & hints[i].btn) != 0;
        const ButtonIconRect r = buttonIconRect(hints[i].icon, held);
        const float iconTop = floorf(MID - (r.h - 1.0f) * 0.5f + 0.5f);
        buttonIconDraw(hints[i].icon, x, y + iconTop * scale, held, scale,
                       0xC8FFFFFFu);
        x += r.w * scale + 3.0f * scale;
        if (hints[i].label[0]) {
            fontDrawTextShadow(&s.font, x, y + TEXT_TOP * scale,
                               hints[i].label, 0xFFE0E0E0u, scale);
            x += fontTextWidth(&s.font, hints[i].label) * scale + 10.0f * scale;
        }
    }
}

bool optionsScreenUp(const MenuState& s) {
    extern bool g_optionsOpen;
    return s.screen == SCREEN_OPTIONS || g_optionsOpen;
}

ButtonHint menuFaceHint(bool confirm, const char* label) {

    const bool circle = confirm ? (g_japaneseLayout != 0) : (g_japaneseLayout == 0);
    return (ButtonHint){ circle ? BTN_ICON_CIRCLE : BTN_ICON_CROSS,
                         circle ? PSP_CTRL_CIRCLE : PSP_CTRL_CROSS, label };
}

ButtonIcon menuShoulderIcon(bool right) {
    if (controlSchemeIsPadLayout()) return right ? BTN_ICON_R1 : BTN_ICON_L1;
    return right ? BTN_ICON_R : BTN_ICON_L;
}

void menuHintsDraw(MenuState& s) {
    ButtonHint hints[8];
    int n = 0;

    if (controlsPageIsOpen()) {
        if (controlsPageEditing()) {
            hints[n++] = (ButtonHint){ BTN_ICON_UP,    PSP_CTRL_UP,       "" };
            hints[n++] = (ButtonHint){ BTN_ICON_DOWN,  PSP_CTRL_DOWN,     "Place" };
            hints[n++] = (ButtonHint){ menuShoulderIcon(false), PSP_CTRL_LTRIGGER, "" };
            hints[n++] = (ButtonHint){ menuShoulderIcon(true),  PSP_CTRL_RTRIGGER, "Anchor" };
            hints[n++] = menuFaceHint(true, "Step");
            buttonHintsDraw(s, hints, n);
            return;
        }
        hints[n++] = (ButtonHint){ BTN_ICON_UP,     PSP_CTRL_UP,     "" };
        hints[n++] = (ButtonHint){ BTN_ICON_DOWN,   PSP_CTRL_DOWN,   "Move" };
        hints[n++] = (ButtonHint){ menuShoulderIcon(false), PSP_CTRL_LTRIGGER, "" };
        hints[n++] = (ButtonHint){ menuShoulderIcon(true),  PSP_CTRL_RTRIGGER, "Layout" };
        hints[n++] = (ButtonHint){ BTN_ICON_LEFT,   PSP_CTRL_LEFT,   "" };
        hints[n++] = (ButtonHint){ BTN_ICON_RIGHT,  PSP_CTRL_RIGHT,  "Change" };
        hints[n++] = menuFaceHint(true, "Select");
        hints[n++] = menuFaceHint(false, "Back");
        buttonHintsDraw(s, hints, n);
        return;
    }
    if (skinPageIsOpen()) {
        hints[n++] = (ButtonHint){ menuShoulderIcon(false), PSP_CTRL_LTRIGGER, "" };
        hints[n++] = (ButtonHint){ menuShoulderIcon(true),  PSP_CTRL_RTRIGGER, "Pack" };
        hints[n++] = (ButtonHint){ BTN_ICON_LEFT,  PSP_CTRL_LEFT,  "" };
        hints[n++] = (ButtonHint){ BTN_ICON_RIGHT, PSP_CTRL_RIGHT, "Navigate" };
        hints[n++] = menuFaceHint(true, "Select");
        hints[n++] = menuFaceHint(false, "Back");
        if (const char* fav = skinPageTriangleLabel())
            hints[n++] = (ButtonHint){ BTN_ICON_TRIANGLE, PSP_CTRL_TRIANGLE, fav };

        hints[n++] = (ButtonHint){ BTN_ICON_SQUARE, PSP_CTRL_SQUARE, skinPagePoseLabel() };
        buttonHintsDraw(s, hints, n);
        return;
    }
    if (languagePageIsOpen()) {
        hints[n++] = (ButtonHint){ BTN_ICON_LEFT,  PSP_CTRL_LEFT,  "" };
        hints[n++] = (ButtonHint){ BTN_ICON_RIGHT, PSP_CTRL_RIGHT, "" };
        hints[n++] = (ButtonHint){ BTN_ICON_UP,    PSP_CTRL_UP,    "" };
        hints[n++] = (ButtonHint){ BTN_ICON_DOWN,  PSP_CTRL_DOWN,  "Navigate" };
        hints[n++] = menuFaceHint(true, "Select");
        hints[n++] = menuFaceHint(false, "Back");
        buttonHintsDraw(s, hints, n);
        return;
    }
    if (g_hostOptionsOpen) {
        hints[n++] = menuFaceHint(true, "Toggle");
        hints[n++] = menuFaceHint(false, "Back");
        buttonHintsDraw(s, hints, n);
        return;
    }
    const bool onOptions = optionsScreenUp(s);

    hints[n++] = menuFaceHint(true, onOptions ? "Toggle" : "Select");
    if (s.screen != SCREEN_TITLE)
        hints[n++] = menuFaceHint(false, "Back");

    if (s.screen == SCREEN_CREATE)
        hints[n++] = (ButtonHint){ BTN_ICON_TRIANGLE, PSP_CTRL_TRIANGLE, "Advanced" };
    if (onOptions) {
        hints[n++] = (ButtonHint){ BTN_ICON_LEFT,  PSP_CTRL_LEFT,  "" };
        hints[n++] = (ButtonHint){ BTN_ICON_RIGHT, PSP_CTRL_RIGHT, "Change" };
        hints[n++] = (ButtonHint){ menuShoulderIcon(false), PSP_CTRL_LTRIGGER, "" };
        hints[n++] = (ButtonHint){ menuShoulderIcon(true),  PSP_CTRL_RTRIGGER, "Group" };
    }
    buttonHintsDraw(s, hints, n);
}

#include "world/level/tile/tile_gui_hooks.h"
#include "client/gamemode/gamemode.h"
#include "world/item/crafting/recipe.h"
#include "client/gui/hud.h"

void guiOpenSignEditor(SignTileEntity* te) { if (te) signStartEdit(te); }
void guiOpenFurnace(FurnaceTileEntity* te) { if (te) furnaceOpen(te); }
void guiOpenChest(ChestTileEntity* te)     { if (te) chestOpen(te); }

bool chestGuiSuppressed() { return g_gameMode && g_gameMode->isCreative(); }
void guiOpenCrafting(bool stonecutter) {
    craftOpen(Recipe::SIZE_3X3, stonecutter ? CRAFT_STONECUTTER : CRAFT_WORKBENCH);
}
void guiChatMessage(const char* msg) { hudChatMessage(msg); }
