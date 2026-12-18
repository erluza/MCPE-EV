#include <pspctrl.h>
#include <pspgu.h>
#include <cstdio>
#include <cstring>

#include "client/gui/screens/menu.h"
#include "client/gui/screens/screen.h"
#include "client/gui/hud.h"
#include "client/gui/gen_screen.h"
#include "client/renderer/render.h"
#include "network/mcpe_client.h"
#include "gpu/sprite.h"

struct ConnectingScreen : Screen {
    void renderContent(MenuState& s);
    void handleInput(MenuState& s, unsigned int pressed, unsigned int held);
};

void ConnectingScreen::handleInput(MenuState& s, unsigned int pressed, unsigned int held)
{
    (void)held;
    mcpe::Client& net = McpeNet::client();
    net.updateConnecting();

    if (net.takeCancelComplete())
    {
        net.resetToIdle();
        s.screen = SCREEN_JOIN;
        return;
    }

    if (net.takeStartGameRequest())
    {
        gameBeginOnlineLoad();
        s.screen = SCREEN_GAME;
        return;
    }

    if (pressed & PSP_CTRL_CIRCLE)
    {
        if (net.isConnectingPhase())
            net.cancelConnect();
        else if (net.hasFailed())
        {
            net.resetToIdle();
            s.screen = SCREEN_JOIN;
        }
        return;
    }

    if (net.hasFailed() && (pressed & (PSP_CTRL_CROSS | PSP_CTRL_START)))
    {
        net.resetToIdle();
        s.screen = SCREEN_JOIN;
    }
}

void ConnectingScreen::renderContent(MenuState& s)
{
    mcpe::Client& net = McpeNet::client();
    sceGuDisable(GU_DEPTH_TEST);

    if (s.haveBg) drawDirtBackground(s);

    const char* title = "Connecting";
    const char* status = net.statusText();
    if (net.hasFailed())
    {
        title = "Connection failed";
        status = net.errorText();
    }

    char titleBuf[96];
    if (!net.hasFailed())
        snprintf(titleBuf, sizeof(titleBuf), "Connecting to %s", net.serverDisplayName());
    else
        snprintf(titleBuf, sizeof(titleBuf), "%s", title);
    title = titleBuf;

    if (s.haveFont)
    {
        const float cy = VH / 2.0f;
        float tw = fontTextWidth(&s.font, title) * UI_SCALE;
        fontDrawTextShadow(&s.font, (VW * UI_SCALE - tw) / 2.0f,
                           (cy - 4.0f - 16.0f) * UI_SCALE,
                           title, 0xFFFFFFFFu, UI_SCALE);

        if (net.hasFailed())
        {
            fontDrawTextWrapped(&s.font, 16.0f * UI_SCALE,
                                (cy - 4.0f + 2.0f) * UI_SCALE,
                                status && *status ? status : "Could not connect.",
                                0xFFFF8080u, UI_SCALE, VW * UI_SCALE - 32.0f * UI_SCALE);
            const char* hint = "Press X or O to go back";
            float hw = fontTextWidth(&s.font, hint) * UI_SCALE;
            fontDrawTextShadow(&s.font, (VW * UI_SCALE - hw) / 2.0f,
                               (cy + 30.0f) * UI_SCALE, hint, 0xFFE0E0E0u, UI_SCALE);
        }
        else
        {
            float sw = fontTextWidth(&s.font, status ? status : "") * UI_SCALE;
            fontDrawTextShadow(&s.font, (VW * UI_SCALE - sw) / 2.0f,
                               (cy - 4.0f + 8.0f) * UI_SCALE,
                               status ? status : "", 0xFFFFFFFFu, UI_SCALE);

            const float barW = 100.0f, barH = 2.0f;
            float barX = VW / 2.0f - barW / 2.0f, barY = cy + 16.0f;
            drawRect(barX * UI_SCALE, barY * UI_SCALE, barW * UI_SCALE, barH * UI_SCALE,
                     0xFF808080u);
            drawRect(barX * UI_SCALE, barY * UI_SCALE, barW * 0.35f * UI_SCALE, barH * UI_SCALE,
                     0xFF80FF80u);

            const char* hint = "O: Cancel";
            float hw = fontTextWidth(&s.font, hint) * UI_SCALE;
            fontDrawTextShadow(&s.font, (VW * UI_SCALE - hw) / 2.0f,
                               (VH - 18.0f) * UI_SCALE, hint, 0xFFB0B0B0u, UI_SCALE);
        }
    }

    sceGuEnable(GU_DEPTH_TEST);
}

static ConnectingScreen s_connectingScreen;
Screen& connectingScreen() { return s_connectingScreen; }
