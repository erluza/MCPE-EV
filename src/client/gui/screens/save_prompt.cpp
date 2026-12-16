#include "client/gui/screens/save_prompt.h"

#include <pspctrl.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <psppower.h>
#include <cstdio>
#include <cstring>

#include "gpu/gu.h"
#include "platform/path.h"

namespace {

static inline unsigned int rgbCol(int r, int g, int b) {
    return 0xFF000000u | ((unsigned int)(b & 0xFF) << 16) |
           ((unsigned int)(g & 0xFF) << 8) | (unsigned int)(r & 0xFF);
}

struct SavePromptStrings {
    const char* eyebrow;
    const char* title;
    const char* subtitle;
    const char* noMassNote;
    const char* mcLabel;
    const char* mcDesc;
    const char* massLabel;
    const char* massDesc;
    const char* noneLabel;
    const char* noneDesc;
    const char* hint;
    const char* langToggle;
};

static const SavePromptStrings kSavePromptEn = {
    "SAVE LOCATION",
    "Where do you want to save your worlds?",
    "World saves are small, about 400KB each",
    "(USB drive not detected)",
    "MEMORY CARD",
    "Save to the PS2 memory card",
    "USB DRIVE",
    "Save to the USB drive",
    "DON'T SAVE",
    "Play without saving progress",
    "LEFT/RIGHT Choose   X Confirm   START Skip",
    "SELECT: ESPANOL"
};

static const SavePromptStrings kSavePromptEs = {
    "UBICACION DE GUARDADO",
    "Donde quieres guardar tus mundos?",
    "Los mundos ocupan poco, unos 400KB cada uno",
    "(Pendrive no detectado)",
    "MEMORY CARD",
    "Guardar en la memory card del PS2",
    "PENDRIVE USB",
    "Guardar en el pendrive USB",
    "NO GUARDAR",
    "Jugar sin guardar el progreso",
    "IZQ/DER Elegir   X Confirmar   START Omitir",
    "SELECT: ENGLISH"
};

static void drawTextCentered(Font& font, bool haveFont, float cx, float y,
                             const char* text, float scale, unsigned int color) {
    if (!haveFont || !text) return;
    float w = (float)fontTextWidth(&font, text) * scale;
    fontDrawTextShadow(&font, cx - w * 0.5f, y, text, color, scale);
}

static void drawTextRight(Font& font, bool haveFont, float rightX, float y,
                          const char* text, float scale, unsigned int color) {
    if (!haveFont || !text) return;
    float w = (float)fontTextWidth(&font, text) * scale;
    fontDrawTextShadow(&font, rightX - w, y, text, color, scale);
}

static float fitScale(Font& font, bool haveFont, const char* text,
                      float desired, float maxWidth) {
    if (!haveFont || !text || desired <= 0.0f || maxWidth <= 0.0f) return desired;
    float unit = (float)fontTextWidth(&font, text);
    if (unit <= 0.0f) return desired;
    float fit = maxWidth / unit;
    return fit < desired ? fit : desired;
}

static unsigned int s_promptPrevButtons = 0;

static unsigned int readPressed() {
    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    sceCtrlReadBufferPositive(&pad, 1);
    unsigned int cur = pad.Buttons;
    unsigned int pressed = cur & ~s_promptPrevButtons;
    s_promptPrevButtons = cur;
    return pressed;
}

static void resetPressed() {
    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    sceCtrlReadBufferPositive(&pad, 1);
    s_promptPrevButtons = pad.Buttons;
}

int showLocationPrompt(MenuState& s, bool hasMass) {
    const float W = 480.0f, H = 272.0f;
    const float PX = 20.0f, PY = 14.0f, PW = W - 40.0f, PH = H - 28.0f;
    const float B = 3.0f;
    const float ACCENT_H = 4.0f;

    const unsigned int C_PANEL   = rgbCol(16, 19, 26);
    const unsigned int C_ACCENT  = rgbCol(90, 170, 255);
    const unsigned int C_BORD    = rgbCol(46, 50, 60);
    const unsigned int C_SEL     = rgbCol(255, 196, 40);
    const unsigned int C_WHITE   = rgbCol(240, 242, 246);
    const unsigned int C_LGRAY   = rgbCol(146, 152, 166);
    const unsigned int C_MC_ACC  = rgbCol(46, 204, 113);
    const unsigned int C_MC_FILL = rgbCol(26, 46, 36);
    const unsigned int C_MC_SEL  = rgbCol(30, 92, 58);
    const unsigned int C_US_ACC  = rgbCol(66, 158, 235);
    const unsigned int C_US_FILL = rgbCol(22, 38, 52);
    const unsigned int C_US_SEL  = rgbCol(26, 76, 110);
    const unsigned int C_NO_ACC  = rgbCol(200, 90, 90);
    const unsigned int C_NO_FILL = rgbCol(44, 28, 28);
    const unsigned int C_NO_SEL  = rgbCol(96, 42, 42);

    const float ES = 1.0f;
    const float TTS = 2.0f;
    const float NS = 1.25f;
    const float LS = 1.5f;
    const float HS = 1.0f;

    const int BTN_COUNT = hasMass ? 3 : 2;
    const float CARD_H = 76.0f;
    const float CARD_GAP = 12.0f;
    const float innerX0 = PX + 20.0f, innerX1 = PX + PW - 20.0f;
    const float innerW = innerX1 - innerX0;
    const float cardW = hasMass ? (innerW - 2.0f * CARD_GAP) / 3.0f
                                : (innerW - CARD_GAP) / 2.0f;
    const float cardY = 124.0f;
    float cardX0[3];
    cardX0[0] = innerX0;
    cardX0[1] = innerX0 + cardW + CARD_GAP;
    cardX0[2] = cardX0[1] + cardW + CARD_GAP;

    const int SEL_MC = 0;
    const int SEL_MASS = 1;
    const int SEL_NONE = hasMass ? 2 : 1;
    int sel = SEL_MC;
    int lang = 0;
    bool done = false;
    resetPressed();

    while (true) {
        scePowerTick(0);
        unsigned int pressed = readPressed();
        if (pressed & (PSP_CTRL_LEFT | PSP_CTRL_L1)) {
            if (sel > 0) sel--;
        }
        if (pressed & (PSP_CTRL_RIGHT | PSP_CTRL_R1)) {
            if (sel < BTN_COUNT - 1) sel++;
        }
        if (pressed & PSP_CTRL_SELECT) lang ^= 1;
        if (pressed & PSP_CTRL_CROSS) done = true;
        if (pressed & PSP_CTRL_START) done = true;
        if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE)) {
            sel = SEL_NONE;
            done = true;
        }
        if (done) break;

        if (!guStartFrame(0xFF101014u)) continue;
        guOrtho();
        sceGuDisable(GU_DEPTH_TEST);

        drawDirtBackground(s);
        drawRect(0.0f, 0.0f, W, H, 0x70000000u);

        const SavePromptStrings* T = (lang == 0) ? &kSavePromptEn : &kSavePromptEs;
        const Font& font = s.font;
        const bool haveFont = s.haveFont;
        const float cx = PX + PW * 0.5f;

        // Soft drop shadow + bordered dark panel.
        drawRect(PX - 6.0f, PY - 6.0f, PW + 12.0f, PH + 12.0f, 0x30000000u);
        drawRect(PX - B, PY - B, PW + 2.0f * B, PH + 2.0f * B, C_BORD);
        drawRect(PX, PY, PW, PH, C_PANEL);
        drawRect(PX, PY, PW, ACCENT_H, C_ACCENT);

        const float maxTextW = PW - 40.0f;
        float ty = PY + ACCENT_H + 8.0f;
        drawTextCentered(const_cast<Font&>(font), haveFont, cx, ty, T->eyebrow, ES, C_ACCENT);
        drawTextRight(const_cast<Font&>(font), haveFont, PX + PW - 4.0f, ty,
                      T->langToggle, ES, C_LGRAY);
        ty += 8.0f * ES + 8.0f;

        float titleScale = fitScale(const_cast<Font&>(font), haveFont, T->title, TTS, maxTextW);
        drawTextCentered(const_cast<Font&>(font), haveFont, cx, ty, T->title, titleScale, C_WHITE);
        ty += 8.0f * titleScale + 7.0f;

        float subScale = fitScale(const_cast<Font&>(font), haveFont, T->subtitle, NS, maxTextW);
        drawTextCentered(const_cast<Font&>(font), haveFont, cx, ty, T->subtitle, subScale, C_LGRAY);
        ty += 8.0f * subScale + 5.0f;

        if (!hasMass) {
            float noteScale = fitScale(const_cast<Font&>(font), haveFont, T->noMassNote, NS, maxTextW);
            drawTextCentered(const_cast<Font&>(font), haveFont, cx, ty, T->noMassNote, noteScale, C_LGRAY);
        }

        struct CardStyle {
            unsigned int accent, fill, fillSel;
            const char* label;
        };
        CardStyle cards[3];
        cards[0] = { C_MC_ACC, C_MC_FILL, C_MC_SEL, T->mcLabel };
        if (hasMass) {
            cards[1] = { C_US_ACC, C_US_FILL, C_US_SEL, T->massLabel };
            cards[2] = { C_NO_ACC, C_NO_FILL, C_NO_SEL, T->noneLabel };
        } else {
            cards[1] = { C_NO_ACC, C_NO_FILL, C_NO_SEL, T->noneLabel };
        }

        const float maxCardTextW = cardW - 16.0f;
        for (int i = 0; i < BTN_COUNT; i++) {
            bool selected = (i == sel);
            float x0 = cardX0[i];
            float x1 = x0 + cardW;
            drawRect(x0 - B, cardY - B, cardW + 2.0f * B, CARD_H + 2.0f * B,
                     selected ? C_SEL : C_BORD);
            drawRect(x0, cardY, cardW, CARD_H, selected ? cards[i].fillSel : cards[i].fill);
            float barW = selected ? 6.0f : 4.0f;
            drawRect(x0, cardY, barW, CARD_H, cards[i].accent);
            float labelScale = fitScale(const_cast<Font&>(font), haveFont,
                                        cards[i].label, LS, maxCardTextW);
            float labelY = cardY + (CARD_H - 8.0f * labelScale) * 0.5f;
            drawTextCentered(const_cast<Font&>(font), haveFont,
                             (x0 + x1) * 0.5f, labelY, cards[i].label, labelScale, C_WHITE);
        }

        const char* helperText = T->noneDesc;
        unsigned int helperColor = C_NO_ACC;
        if (sel == SEL_MC) {
            helperText = T->mcDesc;
            helperColor = C_MC_ACC;
        } else if (hasMass && sel == SEL_MASS) {
            helperText = T->massDesc;
            helperColor = C_US_ACC;
        }
        float helperScale = fitScale(const_cast<Font&>(font), haveFont, helperText, HS, maxTextW);
        float helperY = cardY + CARD_H + 9.0f;
        drawTextCentered(const_cast<Font&>(font), haveFont, cx, helperY,
                         helperText, helperScale, helperColor);

        float sepY = helperY + 8.0f * helperScale + 9.0f;
        drawRect(innerX0, sepY, innerW, 1.0f, C_BORD);
        float hintScale = fitScale(const_cast<Font&>(font), haveFont, T->hint, ES, maxTextW);
        drawTextCentered(const_cast<Font&>(font), haveFont, cx, sepY + 9.0f,
                         T->hint, hintScale, C_LGRAY);

        sceGuEnable(GU_DEPTH_TEST);
        guEndFrame();
    }

    // Clear held state so the next menu does not receive a stale edge.
    resetPressed();
    if (sel == SEL_MC) return PS2_SAVE_TARGET_MC0;
    if (hasMass && sel == SEL_MASS) return PS2_SAVE_TARGET_MASS;
    return PS2_SAVE_TARGET_NONE;
}

bool showFormatPrompt(MenuState& s) {
    const float W = 480.0f, H = 272.0f;
    const float PX = 60.0f, PY = 56.0f, PW = W - 120.0f, PH = 160.0f;
    const float B = 3.0f;
    const float TITLE_H = 34.0f;

    const unsigned int C_PANEL = rgbCol(8, 20, 58);
    const unsigned int C_WARN  = rgbCol(160, 80, 0);
    const unsigned int C_BORD  = rgbCol(80, 80, 80);
    const unsigned int C_SEL   = rgbCol(255, 220, 0);
    const unsigned int C_WHITE = rgbCol(255, 255, 255);
    const unsigned int C_LGRAY = rgbCol(180, 180, 180);
    const unsigned int C_YELLOW = rgbCol(255, 220, 0);
    const unsigned int C_YESON = rgbCol(130, 20, 20);
    const unsigned int C_YESOF = rgbCol(50, 10, 10);
    const unsigned int C_NOON  = rgbCol(0, 110, 40);
    const unsigned int C_NOOF  = rgbCol(10, 40, 15);

    const float BTN_W = 100.0f, BTN_H = 34.0f;
    const float BTN_Y = PY + PH - BTN_H - 12.0f;
    const float BYX = PX + PW * 0.25f - BTN_W * 0.5f;
    const float BNX = PX + PW * 0.75f - BTN_W * 0.5f;

    int sel = 1; // default NO (safe)
    bool done = false;
    resetPressed();
    while (!done) {
        scePowerTick(0);
        unsigned int pressed = readPressed();
        if (pressed & (PSP_CTRL_LEFT | PSP_CTRL_L1)) sel = 0;
        if (pressed & (PSP_CTRL_RIGHT | PSP_CTRL_R1)) sel = 1;
        if (pressed & PSP_CTRL_CROSS) done = true;
        if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE | PSP_CTRL_START)) {
            sel = 1;
            done = true;
        }
        if (done) break;

        if (!guStartFrame(0xFF101014u)) continue;
        guOrtho();
        sceGuDisable(GU_DEPTH_TEST);
        drawDirtBackground(s);
        drawRect(0.0f, 0.0f, W, H, 0x70000000u);
        drawRect(PX - B, PY - B, PW + 2.0f * B, PH + 2.0f * B, C_BORD);
        drawRect(PX, PY, PW, PH, C_PANEL);
        drawRect(PX, PY, PW, TITLE_H, C_WARN);

        Font& font = s.font;
        bool haveFont = s.haveFont;
        drawTextCentered(font, haveFont, PX + PW * 0.5f, PY + 9.0f,
                         "FORMAT MEMORY CARD", 1.5f, C_WHITE);
        float tx = PX + 18.0f, ty = PY + TITLE_H + 12.0f;
        if (haveFont) {
            fontDrawTextShadow(&font, tx, ty, "Memory Card is not formatted.", C_WHITE, 1.0f);
            ty += 13.0f;
            fontDrawTextShadow(&font, tx, ty, "Do you want to format it?", C_WHITE, 1.0f);
            ty += 17.0f;
            fontDrawTextShadow(&font, tx, ty, "La Memory Card no esta formateada.", C_LGRAY, 1.0f);
            ty += 13.0f;
            fontDrawTextShadow(&font, tx, ty, "Quieres formatearla?", C_LGRAY, 1.0f);
            ty += 16.0f;
        }
        drawTextCentered(font, haveFont, PX + PW * 0.5f, ty,
                         "WARNING: erases all data!", 1.0f, C_YELLOW);
        drawTextCentered(font, haveFont, PX + PW * 0.5f, PY + PH - 12.0f,
                         "X:Confirm  O/Start:Cancel", 1.0f, C_LGRAY);

        bool onYes = (sel == 0);
        drawRect(BYX - B, BTN_Y - B, BTN_W + 2.0f * B, BTN_H + 2.0f * B,
                 onYes ? C_SEL : C_BORD);
        drawRect(BYX, BTN_Y, BTN_W, BTN_H, onYes ? C_YESON : C_YESOF);
        drawTextCentered(font, haveFont, BYX + BTN_W * 0.5f, BTN_Y + 11.0f,
                         "YES", 1.5f, C_WHITE);
        bool onNo = (sel == 1);
        drawRect(BNX - B, BTN_Y - B, BTN_W + 2.0f * B, BTN_H + 2.0f * B,
                 onNo ? C_SEL : C_BORD);
        drawRect(BNX, BTN_Y, BTN_W, BTN_H, onNo ? C_NOON : C_NOOF);
        drawTextCentered(font, haveFont, BNX + BTN_W * 0.5f, BTN_Y + 11.0f,
                         "NO", 1.5f, C_WHITE);

        sceGuEnable(GU_DEPTH_TEST);
        guEndFrame();
    }
    resetPressed();
    return sel == 0;
}

void showFormattingScreen(MenuState& s) {
    if (!guStartFrame(0xFF101014u)) return;
    guOrtho();
    sceGuDisable(GU_DEPTH_TEST);
    drawDirtBackground(s);
    drawRect(0.0f, 0.0f, 480.0f, 272.0f, 0x70000000u);
    drawRect(80.0f, 90.0f, 320.0f, 100.0f, rgbCol(80, 80, 80));
    drawRect(83.0f, 93.0f, 314.0f, 94.0f, rgbCol(8, 20, 58));
    drawRect(83.0f, 93.0f, 314.0f, 28.0f, rgbCol(160, 80, 0));
    Font& font = s.font;
    bool haveFont = s.haveFont;
    drawTextCentered(font, haveFont, 240.0f, 101.0f, "FORMATTING", 1.5f, rgbCol(255, 255, 255));
    drawTextCentered(font, haveFont, 240.0f, 138.0f, "Formatting Memory Card", 1.0f, rgbCol(255, 255, 255));
    drawTextCentered(font, haveFont, 240.0f, 154.0f, "...", 1.0f, rgbCol(180, 180, 180));
    sceGuEnable(GU_DEPTH_TEST);
    guEndFrame();
}

} // namespace

int ps2RunSaveSetupPrompt(MenuState& s) {
    bool hasMass = ps2MassStorageAvailable();
    int target = showLocationPrompt(s, hasMass);

    if (target == PS2_SAVE_TARGET_MC0) {
        if (ps2IsMemoryCardReady(0, 0)) {
            printf("[MCPE-PS2] MC free KB=%d\n", ps2GetMemoryCardFreeKB(0, 0));
            fflush(stdout);
        }
        if (!ps2IsMemoryCardReady(0, 0)) {
            if (showFormatPrompt(s)) {
                showFormattingScreen(s);
                ps2FormatMemoryCard(0, 0);
                for (int i = 0; i < 20 && !ps2IsMemoryCardReady(0, 0); i++)
                    sceKernelDelayThread(50000);
            }
            if (!ps2IsMemoryCardReady(0, 0)) {
                if (hasMass) target = PS2_SAVE_TARGET_MASS;
                else target = PS2_SAVE_TARGET_NONE;
            }
        }
    }
    if (target == PS2_SAVE_TARGET_MASS && !hasMass) target = PS2_SAVE_TARGET_NONE;
    return target;
}
