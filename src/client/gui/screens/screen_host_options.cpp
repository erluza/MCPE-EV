#include <pspctrl.h>
#include <pspgu.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "client/gui/screens/screen.h"
#include "client/gui/screens/menu.h"
#include "client/gamemode/gamemode.h"
#include "world/level/level.h"
#include "world/entity/local_player.h"
#include "world/inventory/inventory.h"
#include "platform/audio/sound.h"

bool g_hostOptionsOpen = false;

namespace {

const int kRowCount = 5;

enum {
    HOST_ROW_SHOW_FPS = 0,
    HOST_ROW_SHOW_COORDS,
    HOST_ROW_F3_INFO,
    HOST_ROW_GAME_MODE,
    HOST_ROW_DONE,
};

int s_hostSel = 0;

bool hostIsCreative() {
    if (g_gameMode) return g_gameMode->isCreative();
    return g_level.player && g_level.player->inventory &&
           g_level.player->inventory->isCreative();
}

void hostClose() {
    optionsSave();
    g_hostOptionsOpen = false;
    soundPlay("random.click", 1.0f, 1.0f);
}

void hostToggleRow(MenuState& s, int row) {
    switch (row) {
        case HOST_ROW_SHOW_FPS:
            optionsSetShowFps(!optionsGetShowFps());
            soundPlay("random.click", 1.0f, 1.0f);
            break;
        case HOST_ROW_SHOW_COORDS:
            optionsSetShowCoords(!optionsGetShowCoords());
            soundPlay("random.click", 1.0f, 1.0f);
            break;
        case HOST_ROW_F3_INFO:
            optionsSetExtendedInfo(!optionsGetExtendedInfo());
            soundPlay("random.click", 1.0f, 1.0f);
            break;
        case HOST_ROW_GAME_MODE: {
            const bool creative = !hostIsCreative();
            gameModeSetCreative(creative);
            if (s.worldSelected >= 0 && s.worldSelected < s.worlds.count)
                s.worlds.gameModes[s.worldSelected] = creative ? 1 : 0;
            soundPlay("random.click", 1.0f, 1.0f);
            break;
        }
        case HOST_ROW_DONE:
            hostClose();
            break;
        default:
            break;
    }
}

struct HostOptionsScreen : Screen {
    void renderContent(MenuState& s) override;
    void handleInput(MenuState& s, unsigned int pressed, unsigned int held) override;
};

void HostOptionsScreen::handleInput(MenuState& s, unsigned int pressed, unsigned int) {
    if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_SELECT)) {
        hostClose();
        return;
    }

    if (pressed & PSP_CTRL_UP) {
        if (s_hostSel > 0) {
            s_hostSel--;
            soundPlay("random.click", 1.0f, 1.0f);
        }
    }
    if (pressed & PSP_CTRL_DOWN) {
        if (s_hostSel < kRowCount - 1) {
            s_hostSel++;
            soundPlay("random.click", 1.0f, 1.0f);
        }
    }

    const bool activate = (pressed & PSP_CTRL_CROSS) != 0;
    const bool adjust   = (pressed & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) != 0;
    if (activate || (adjust && s_hostSel != HOST_ROW_DONE))
        hostToggleRow(s, s_hostSel);
}

void HostOptionsScreen::renderContent(MenuState& s) {
    if (!s.haveGui || !s.haveFont) return;

    Font& font = s.font;
    sceGuDisable(GU_DEPTH_TEST);

    const float barBtnH = MENU_BAR_H;
    {
        const float lb = 4.0f * MENU_PX + menuBarButtonW(s, "Back");
        drawMenuHeader(s, "Host Options", 0.0f, VW, MENU_BAR_H, MENU_BAR_TEXT, lb, VW - lb);
    }
    {
        const float bw = menuBarButtonW(s, "Back");
        menuBarButton(s, 4.0f * MENU_PX, bw, "Back", false);
    }

    const float kRowH = 16.0f;
    const float itemsX = 10.0f;
    const float itemsW = VW - itemsX - 6.0f;
    const float paneY0 = barBtnH + 3.0f;
    const float togW = TOGGLE_CELL_W;
    const float togH = TOGGLE_CELL_H;
    const float kWidgetMargin = 6.0f;

    for (int i = 0; i <= HOST_ROW_GAME_MODE; i++) {
        const float rY = paneY0 + i * kRowH;
        const bool hovered = (s_hostSel == i);
        const unsigned int labelCol = hovered ? 0xFFFFFFFFu : 0xFFBBBBBBu;

        if (i <= HOST_ROW_F3_INFO) {
            const char* label = "";
            bool on = false;
            if (i == HOST_ROW_SHOW_FPS) {
                label = "Show FPS";
                on = optionsGetShowFps();
            } else if (i == HOST_ROW_SHOW_COORDS) {
                label = "Show Coordinates";
                on = optionsGetShowCoords();
            } else {
                label = "F3 Extended Info";
                on = optionsGetExtendedInfo();
            }

            const float widgetX = itemsX + itemsW - togW - kWidgetMargin;
            const float labelMax = (widgetX - itemsX) - 4.0f;
            fontDrawTextClipped(&font, itemsX * UI_SCALE,
                                (rY + (kRowH - 8.0f) / 2.0f) * UI_SCALE,
                                label, labelCol, UI_SCALE, labelMax);
            guiOptionSwitch(s, widgetX, rY + (kRowH - togH) / 2.0f,
                            togW, togH, on, hovered, WHITE, 2.0f);
        } else {
            const char* valTxt = hostIsCreative() ? "Creative" : "Survival";
            const char* btnTxt = "Switch";
            const float btnW = fontTextWidth(&font, btnTxt) + 10.0f;
            const float widgetX = itemsX + itemsW - btnW - kWidgetMargin;
            const float valW = fontTextWidth(&font, valTxt);
            float labelMax = (widgetX - itemsX) - (valW + 8.0f);
            if (labelMax < 8.0f) labelMax = 8.0f;

            fontDrawTextClipped(&font, itemsX * UI_SCALE,
                                (rY + (kRowH - 8.0f) / 2.0f) * UI_SCALE,
                                "Game Mode", labelCol, UI_SCALE, labelMax);
            const float bh = kRowH - 2.0f;
            const float by = rY + 1.0f;
            guiTButton(s, widgetX, by, btnW, bh, hovered, MENU_BEVEL);
            guiTButtonLabel(s, widgetX, by, btnW, bh, btnTxt, hovered, true);
            fontDrawTextShadow(&font, (widgetX - 4.0f) * UI_SCALE - valW * UI_SCALE,
                               (rY + (kRowH - 8.0f) / 2.0f) * UI_SCALE, valTxt,
                               hovered ? 0xFFFFFFFFu : 0xFFBBBBBBu, UI_SCALE);
        }
    }

    {
        const float rY = paneY0 + HOST_ROW_DONE * kRowH;
        const bool hovered = (s_hostSel == HOST_ROW_DONE);
        const float btnW = 120.0f;
        const float btnH = kRowH - 2.0f;
        const float btnX = floorf((VW - btnW) * 0.5f);
        const float by = rY + 1.0f;
        guiTButton(s, btnX, by, btnW, btnH, hovered, MENU_BEVEL);
        guiTButtonLabel(s, btnX, by, btnW, btnH, "Done", hovered, true);
    }

    sceGuEnable(GU_DEPTH_TEST);
}

HostOptionsScreen s_hostOptionsScreen;

} // namespace

Screen& hostOptionsScreen() { return s_hostOptionsScreen; }

void hostOptionsOpen() {
    g_hostOptionsOpen = true;
    s_hostSel = HOST_ROW_SHOW_FPS;
}
