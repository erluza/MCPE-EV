
#include <pspctrl.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <cstdio>
#include <vector>

#include "client/player/player.h"
#include "client/gui/screens/screen.h"
#include "client/gui/hud.h"
#include "gpu/sprite.h"
#include "platform/audio/sound.h"
#include "world/item/item.h"
#include "world/level/level.h"
#include "world/level/tile/entity/furnace_tile_entity.h"
#include "world/entity/item_entity.h"
#include "world/entity/local_player.h"
#include "gpu/gui_atlas.h"
#include "network/mcpe_client.h"

extern Level g_level;

bool g_furnaceOpen = false;
static FurnaceTileEntity* s_furnace = nullptr;
static bool s_network = false;

static std::vector<int> s_list;
static int s_cursor = 0;
static int s_slotSel = 0;
static int s_focus = 0;

static HoldCharge  s_charge;

static void updateItems() {
    s_list.clear();

    for (int i = g_level.player->inventory->firstGridSlot();
         i < g_level.player->inventory->getContainerSize(); ++i) {
        ItemInstance* it = g_level.player->inventory->getItem(i);
        if (!it || it->isNull()) continue;
        if (FurnaceTileEntity::isFuel(*it) || FurnaceTileEntity::isFurnaceItem(*it))
            s_list.push_back(i);
    }
    if (s_cursor >= (int)s_list.size()) s_cursor = (int)s_list.size() - 1;
    if (s_cursor < 0) s_cursor = 0;
}

static bool allowedInSlot(const ItemInstance& it, int slot) {
    if (slot == FurnaceTileEntity::SLOT_FUEL)
        return FurnaceTileEntity::isFuel(it);
    if (slot == FurnaceTileEntity::SLOT_INGREDIENT)
        return FurnaceTileEntity::isFurnaceItem(it);
    return false;
}

static ItemInstance* furnaceItem(int slot) {
    if (s_network) return McpeNet::client().networkContainerItem(slot);
    return s_furnace ? &s_furnace->items[slot] : nullptr;
}

static void moveToFurnace(int invSlot, int n) {
    ItemInstance* src = g_level.player->inventory->getItem(invSlot);
    if (!src || src->isNull()) return;
    if (!s_furnace && !s_network) return;

    int slot = s_slotSel;
    if (!allowedInSlot(*src, slot)) {
        slot = (slot == FurnaceTileEntity::SLOT_FUEL) ? FurnaceTileEntity::SLOT_INGREDIENT
                                                      : FurnaceTileEntity::SLOT_FUEL;
        if (!allowedInSlot(*src, slot)) return;
    }
    ItemInstance* dstp = furnaceItem(slot);
    if (!dstp) return;
    if (n > src->count) n = src->count;
    int moved = 0;
    ItemInstance result;
    if (dstp->isNull()) {
        moved = n;
        result = ItemInstance(src->id, (short)moved, src->data);
    } else if (dstp->id == src->id && dstp->data == src->data) {
        int space = dstp->getMaxStackSize() - dstp->count;
        moved = n < space ? n : space;
        result = *dstp;
        result.count += moved;
    } else {
        return;
    }
    if (moved <= 0) return;
    if (s_network) {
        McpeNet::client().networkContainerSetLocalItem(slot, &result);
        McpeNet::client().sendContainerSetSlot(McpeNet::client().networkContainerId(), slot, result);
    } else {
        *dstp = result;
    }
    src->count -= moved;
    if (src->count <= 0) g_level.player->inventory->clearSlot(invSlot);
    soundPlay("random.click", 1.0f, 1.0f);
    updateItems();
}

static void takeSlot(int slot, int n = 0) {
    ItemInstance* itp = furnaceItem(slot);
    if (!itp || itp->isNull()) return;
    ItemInstance& it = *itp;
    if (n <= 0 || n > it.count) n = it.count;
    ItemInstance copy(it);
    copy.count = n;
    int before = copy.count;

    if (!g_level.player->inventory->add(copy)) {
        if (!copy.isNull()) g_level.player->drop(new ItemInstance(copy));
    }
    int moved = before - (copy.isNull() ? 0 : copy.count);
    if (moved <= 0) return;
    it.count -= moved;
    if (it.count <= 0) it.setNull();
    if (s_network) {
        ItemInstance remaining;
        if (!it.isNull()) remaining = it;
        McpeNet::client().networkContainerSetLocalItem(slot, it.isNull() ? nullptr : &it);
        McpeNet::client().sendContainerSetSlot(McpeNet::client().networkContainerId(), slot, remaining);
    }
    soundPlay("random.click", 1.0f, 1.0f);
    updateItems();
}

int furnaceTargetSlotForCursor() {
    if (s_focus != 0 || s_list.empty()) return -1;
    ItemInstance* src = g_level.player->inventory->getItem(s_list[s_cursor]);
    if (!src || src->isNull()) return -1;
    if (allowedInSlot(*src, s_slotSel)) return s_slotSel;
    int other = (s_slotSel == FurnaceTileEntity::SLOT_FUEL)
              ? FurnaceTileEntity::SLOT_INGREDIENT : FurnaceTileEntity::SLOT_FUEL;
    return allowedInSlot(*src, other) ? other : -1;
}
bool furnaceFocusIsSlots() { return s_focus != 0; }

static int s_fx, s_fy, s_fz;
static bool furnaceGone() {
    if (s_network)
        return !McpeNet::client().hasNetworkContainer() ||
               McpeNet::client().networkContainerType() != mcpe::CONTAINER_FURNACE;
    return g_level.getTileEntity(s_fx, s_fy, s_fz) != s_furnace;
}

void furnaceOpen(FurnaceTileEntity* fe) {
    s_network = false;
    s_furnace = fe;
    s_fx = fe->x; s_fy = fe->y; s_fz = fe->z;
    updateItems();
    s_cursor = 0; s_slotSel = FurnaceTileEntity::SLOT_INGREDIENT;
    s_focus = s_list.empty() ? 1 : 0;
    g_furnaceOpen = true;
    soundPlay("random.click", 1.0f, 1.0f);
}

void furnaceOpenNetwork() {
    s_network = true;
    s_furnace = nullptr;
    updateItems();
    s_cursor = 0; s_slotSel = FurnaceTileEntity::SLOT_INGREDIENT;
    s_focus = s_list.empty() ? 1 : 0;
    g_furnaceOpen = true;
    soundPlay("random.click", 1.0f, 1.0f);
}
struct FurnaceScreen : ContainerScreen {
    void renderContent(MenuState& s);
    void handleInput(MenuState& s, unsigned int pressed, unsigned int held);
};

void FurnaceScreen::handleInput(MenuState& s, unsigned int pressed, unsigned int held) {
    (void)s;
    if ((!s_furnace && !s_network) || !g_level.player) { g_furnaceOpen = false; return; }

    if (furnaceGone()) {
        s_furnace = nullptr; s_network = false; g_furnaceOpen = false; return;
    }

    if (!s_network && !s_furnace->stillValid(g_level.player)) {
        s_furnace = nullptr; g_furnaceOpen = false; return;
    }
    const int cols = 3;
    const int n = (int)s_list.size();
    int before = s_focus * 1000 + s_cursor + s_slotSel * 100;

    if (s_focus == 0) {
        if ((pressed & PSP_CTRL_LEFT) && s_cursor % cols > 0) s_cursor--;
        if (pressed & PSP_CTRL_RIGHT) {
            if (s_cursor % cols < cols - 1 && s_cursor + 1 < n) s_cursor++;
            else s_focus = 1;
        }
        if ((pressed & PSP_CTRL_UP)   && s_cursor >= cols)    s_cursor -= cols;
        if ((pressed & PSP_CTRL_DOWN) && s_cursor + cols < n) s_cursor += cols;

        ItemInstance* src = (n > 0) ? g_level.player->inventory->getItem(s_list[s_cursor]) : nullptr;
        int count = (src && !src->isNull()) ? src->count : 0;
        if (g_level.player->inventory->isCreative()) {

            if ((pressed & PSP_CTRL_CROSS) && n > 0) moveToFurnace(s_list[s_cursor], 1);
        } else if (int move = holdChargeUpdate(s_charge, s_cursor, count,
                                               (held & PSP_CTRL_CROSS) != 0)) {
            moveToFurnace(s_list[s_cursor], move);
        }

        if (n > 0 && count > 0) {
            if (pressed & PSP_CTRL_TRIANGLE) {
                moveToFurnace(s_list[s_cursor], count);
                s_charge.reset();
            } else if (pressed & PSP_CTRL_SQUARE) {
                moveToFurnace(s_list[s_cursor], (count + 1) / 2);
                s_charge.reset();
            }
        }
    } else {
        s_charge.reset();

        if (pressed & PSP_CTRL_UP) {
            if (s_slotSel == FurnaceTileEntity::SLOT_FUEL) s_slotSel = FurnaceTileEntity::SLOT_INGREDIENT;
        }
        if (pressed & PSP_CTRL_DOWN) {
            if (s_slotSel == FurnaceTileEntity::SLOT_INGREDIENT) s_slotSel = FurnaceTileEntity::SLOT_FUEL;
        }
        if (pressed & PSP_CTRL_RIGHT) s_slotSel = FurnaceTileEntity::SLOT_RESULT;
        if (pressed & PSP_CTRL_LEFT) {
            if (s_slotSel == FurnaceTileEntity::SLOT_RESULT) s_slotSel = FurnaceTileEntity::SLOT_INGREDIENT;
            else if (!s_list.empty()) s_focus = 0;
        }
        if (pressed & PSP_CTRL_CROSS)    takeSlot(s_slotSel, 1);
        if (pressed & PSP_CTRL_TRIANGLE) takeSlot(s_slotSel);
        if (pressed & PSP_CTRL_SQUARE) {
            ItemInstance* sci = furnaceItem(s_slotSel);
            int c = sci ? sci->count : 0;
            if (c > 0) takeSlot(s_slotSel, (c + 1) / 2);
        }
    }

    if (before != s_focus * 1000 + s_cursor + s_slotSel * 100)
        soundPlay("random.click", 1.0f, 1.0f);

    if (pressed & PSP_CTRL_CIRCLE) {
        if (s_network) {
            McpeNet::client().networkContainerCloseRequest();
            s_network = false;
        }
        g_furnaceOpen = false;
        s_furnace = nullptr;
        soundPlay("random.click", 1.0f, 1.0f);
    }
}

static void drawFurnaceSlot(MenuState& s, int slot, float gx, float gy) {
    drawNinePatch(s, GA_SS_SLOT_X, GA_SS_SLOT_Y, 8, 8, 2, gx, gy, 20, 20);
    ItemInstance* it = furnaceItem(slot);
    if (it && !it->isNull()) {

        drawGuiItem(s.font, *it, G(gx + 2), G(gy + 2), G(16), 0xFFFFFFFFu, s.haveFont);
    }
}

void FurnaceScreen::renderContent(MenuState& s) {
    Font& font = s.font; bool haveFont = s.haveFont;
    if ((!s_furnace && !s_network) || !g_level.player) return;
    if (furnaceGone()) return;

    sceGuDisable(GU_DEPTH_TEST);

    drawHeaderTitle(s, "Furnace");

    const float paneX = 12.0f, paneY = 32.0f;
    const float ItemSize = 32.0f;
    const int   cols = 3;
    const float paneW = cols * ItemSize, paneH = 3 * ItemSize;
    drawNinePatch(s, GA_SS_PANE_X, GA_SS_PANE_Y, 8, 8, 2, paneX - 2, paneY - 2, paneW + 4, paneH + 4);

    const int n = (int)s_list.size();
    int firstRow = s_cursor / cols - 1; if (firstRow < 0) firstRow = 0;
    sceGuScissor((int)G(paneX), (int)G(paneY), (int)G(paneW), (int)G(paneH));
    for (int i = 0; i < n; ++i) {
        int row = i / cols - firstRow;
        if (row < 0 || row > 2) continue;
        float cx = paneX + (i % cols) * ItemSize;
        float cy = paneY + row * ItemSize;
        if (s.haveGui) {
            textureBind(&s.guiAtlas);
            spriteDraw(&s.guiAtlas, G(cx), G(cy), G(ItemSize), G(ItemSize), GA_SLOT_BG, WHITE);
        }
        ItemInstance* it = g_level.player->inventory->getItem(s_list[i]);
        if (it && !it->isNull()) {
            drawGuiItem(font, *it, G(cx + 8), G(cy + 8), G(16), WHITE, haveFont);
        }
    }
    sceGuScissor(0, 0, 480, 272);
    if (s.haveGui && n > 0) {
        float cx = paneX + (s_cursor % cols) * ItemSize;
        float cy = paneY + (s_cursor / cols - firstRow) * ItemSize;
        unsigned int tint = (s_focus == 0) ? WHITE : 0xFF808080u;
        textureBind(&s.guiAtlas);
        spriteDraw(&s.guiAtlas, G(cx - 2), G(cy - 2), G(ItemSize + 4), G(ItemSize + 5), GA_SEL_FRAME, tint);

        if (s_focus == 0 && s_charge.share > 0.0f) {
            float bw = ItemSize - 8.0f;
            guiFill(G(cx + 4), G(cy + ItemSize - 7), G(bw),              G(4), 0xFF404040u);
            guiFill(G(cx + 4), G(cy + ItemSize - 7), G(bw * s_charge.share), G(4), 0xFF00FF00u);
        }
    }
    if (n == 0 && haveFont)
        fontDrawTextShadow(&font, G(paneX), G(paneY + 40), "Nothing to smelt", 0xFFB0B0B0u, UI_SCALE);

    const float sx = 136.0f;
    const float ingY = 34.0f, fuelY = 82.0f, resX = 192.0f, resY = 58.0f;
    drawFurnaceSlot(s, FurnaceTileEntity::SLOT_INGREDIENT, sx, ingY);
    drawFurnaceSlot(s, FurnaceTileEntity::SLOT_FUEL,       sx, fuelY);
    drawFurnaceSlot(s, FurnaceTileEntity::SLOT_RESULT,     resX, resY);

    if (s.haveGui) {
        const float fx = 138.0f, fy = 60.0f;
        const float ax = 163.0f, ay = 61.0f;
        textureBind(&s.guiAtlas);

        spriteDraw(&s.guiAtlas, G(fx), G(fy), G(16), G(16), GA_SS_FLAME_X, GA_SS_FLAME_Y, 16, 16, WHITE);
        int lit = 0;
        if (s_network) {
            int litTime = McpeNet::client().networkContainerData(1);
            int litDur = McpeNet::client().networkContainerData(2);
            if (litDur <= 0) litDur = FurnaceTileEntity::BURN_INTERVAL;
            lit = litTime * 16 / litDur;
            if (lit < 0) lit = 0;
            if (lit > 16) lit = 16;
        } else {
            lit = s_furnace->getLitProgress(16);
        }
        if (lit > 0)
            spriteDraw(&s.guiAtlas, G(fx), G(fy + 16 - lit), G(16), G((float)lit),
                       GA_SS_FLAME_X + 16.0f, GA_SS_FLAME_Y + 16 - lit, 16, lit, WHITE);

        spriteDraw(&s.guiAtlas, G(ax), G(ay), G(22), G(15), GA_SS_ARROW_X, GA_SS_ARROW_Y, 22, 15, WHITE);
        int cook = 0;
        if (s_network) {
            int tc = McpeNet::client().networkContainerData(0);
            cook = tc * 22 / FurnaceTileEntity::BURN_INTERVAL;
            if (cook < 0) cook = 0;
            if (cook > 22) cook = 22;
        } else {
            cook = s_furnace->getBurnProgress(22);
        }
        if (cook > 0)
            spriteDraw(&s.guiAtlas, G(ax), G(ay), G((float)cook), G(15),
                       GA_SS_ARROW_X, GA_SS_ARROW_Y + 16.0f, cook, 15, WHITE);
    }

    if (s.haveGui) {
        float bx = (s_slotSel == FurnaceTileEntity::SLOT_RESULT) ? resX : sx;
        float by = (s_slotSel == FurnaceTileEntity::SLOT_RESULT) ? resY
                 : (s_slotSel == FurnaceTileEntity::SLOT_FUEL)   ? fuelY : ingY;
        unsigned int tint = (s_focus == 1) ? WHITE : 0xFF808080u;
        textureBind(&s.guiAtlas);
        spriteDraw(&s.guiAtlas, G(bx - 2), G(by - 2), G(24), G(25), GA_SEL_FRAME, tint);
    }

    sceGuEnable(GU_DEPTH_TEST);
}

static FurnaceScreen s_furnaceScreen;
Screen& furnaceScreen() { return s_furnaceScreen; }
