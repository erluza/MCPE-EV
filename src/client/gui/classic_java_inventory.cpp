#include "client/gui/classic_java_inventory.h"
#include "client/gui/hud.h"
#include "client/player/player.h"
#include "client/renderer/entity/player_model.h"
#include "gpu/gu.h"
#include "gpu/texture.h"
#include "gpu/sprite.h"
#include "gpu/font.h"
#include "gpu/gui_atlas.h"
#include "platform/audio/sound.h"
#include "platform/path.h"
#include "platform/time.h"
#include "world/level/level.h"
#include "world/level/world.h"
#include "world/entity/local_player.h"
#include "world/inventory/inventory.h"
#include "world/item/item.h"
#include "world/item/item_instance.h"
#include "world/item/armor_item.h"
#include "world/item/bucket_item.h"
#include "world/item/creative_items.h"
#include "world/entity/entity_types.h"
#include "world/item/crafting/recipe.h"
#include "world/item/crafting/recipes.h"

#include <pspgu.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

extern Level g_level;
extern World g_world;
extern bool  g_worldBuilt;
extern bool  g_craftOpen;
extern bool  g_uiParentIsInventory;

namespace {

const float CJ = 1.25f;

inline unsigned int cjRGBA(int r, int g, int b, int a = 255) {
    return ((unsigned int)(a & 255) << 24) |
           ((unsigned int)(b & 255) << 16) |
           ((unsigned int)(g & 255) << 8)  |
           (unsigned int)(r & 255);
}

enum CSlotKind {
    CSK_RESULT = 0,
    CSK_CRAFT,
    CSK_ARMOR,
    CSK_MAIN,
    CSK_HOTBAR,
    CSK_CREATIVE_GRID
};

struct CSlot {
    unsigned char kind;
    unsigned char index;
    float x, y;
};

enum CContext {
    CCTX_NONE = 0,
    CCTX_INVENTORY,
    CCTX_WORKBENCH,
    CCTX_CREATIVE
};

struct CState {
    int ctx;
    int gw, gh;
    ItemInstance grid[9];
    ItemInstance result;
    ItemInstance carried;
    CSlot slots[81];
    int slotCount;
    int sel;
    std::vector<ItemInstance> creativeList;
    int creativeFirstRow;
    float scroll;

    CState() : ctx(CCTX_NONE), gw(0), gh(0), slotCount(0), sel(0),
               creativeFirstRow(0), scroll(0.0f) {}
};

CState s_state;

Texture s_texInv, s_texCraft, s_texAll, s_texCursor;
bool s_texInvTried = false, s_texCraftTried = false, s_texAllTried = false;
bool s_texCursorTried = false;
bool s_haveInvTex = false, s_haveCraftTex = false, s_haveAllTex = false;
bool s_haveCursorTex = false;

struct CView {
    float ox, oy;
    int ctx;
};

inline float jx(const CView& v, float lx) { return floorf(v.ox + lx * CJ + 0.5f); }
inline float jy(const CView& v, float ly) { return floorf(v.oy + ly * CJ + 0.5f); }
inline float jsize(float n) { return floorf(n * CJ + 0.5f); }

bool loadCJTex(Texture* out, const char* rel) {
    return textureLoad16(assetPath(rel), out, GU_PSM_4444) ||
           textureLoad16(rel, out, GU_PSM_4444);
}

void ensureTextures() {
    if (!s_texInvTried) {
        s_texInvTried = true;
        s_haveInvTex = loadCJTex(&s_texInv, "data/images/gui/java/inventory.png");
    }
    if (!s_texCraftTried) {
        s_texCraftTried = true;
        s_haveCraftTex = loadCJTex(&s_texCraft, "data/images/gui/java/crafting.png");
    }
    if (!s_texAllTried) {
        s_texAllTried = true;
        s_haveAllTex = loadCJTex(&s_texAll, "data/images/gui/java/allitems.png");
    }
    if (!s_texCursorTried) {
        s_texCursorTried = true;
        s_haveCursorTex = loadCJTex(&s_texCursor, "data/images/gui/java/cursor.png");
    }
}

void clearState() {
    s_state.ctx = CCTX_NONE;
    s_state.gw = s_state.gh = 0;
    for (int i = 0; i < 9; ++i) {
        s_state.grid[i].setNull();
    }
    s_state.result.setNull();
    s_state.carried.setNull();
    s_state.slotCount = 0;
    s_state.sel = 0;
    s_state.creativeFirstRow = 0;
    s_state.scroll = 0.0f;
}

void addSlot(CSlotKind kind, int index, float x, float y) {
    if (s_state.slotCount >= 81) return;
    CSlot& s = s_state.slots[s_state.slotCount++];
    s.kind = (unsigned char)kind;
    s.index = (unsigned char)index;
    s.x = x;
    s.y = y;
}

void buildSurvivalSlots() {
    s_state.slotCount = 0;
    addSlot(CSK_RESULT, 0, 144.0f, 36.0f);
    static const float gx[4] = { 88.0f, 106.0f, 88.0f, 106.0f };
    static const float gy[4] = { 26.0f, 26.0f, 44.0f, 44.0f };
    for (int i = 0; i < 4; ++i) addSlot(CSK_CRAFT, i, gx[i], gy[i]);
    for (int i = 0; i < 4; ++i) addSlot(CSK_ARMOR, i, 8.0f, 8.0f + i * 18.0f);
    for (int i = 0; i < 27; ++i)
        addSlot(CSK_MAIN, i, 8.0f + (i % 9) * 18.0f, 84.0f + (i / 9) * 18.0f);
    for (int i = 0; i < 9; ++i)
        addSlot(CSK_HOTBAR, i, 8.0f + i * 18.0f, 142.0f);
}

void buildWorkbenchSlots() {
    s_state.slotCount = 0;
    addSlot(CSK_RESULT, 0, 124.0f, 35.0f);
    for (int i = 0; i < 9; ++i)
        addSlot(CSK_CRAFT, i, 30.0f + (i % 3) * 18.0f, 17.0f + (i / 3) * 18.0f);
    for (int i = 0; i < 27; ++i)
        addSlot(CSK_MAIN, i, 8.0f + (i % 9) * 18.0f, 84.0f + (i / 9) * 18.0f);
    for (int i = 0; i < 9; ++i)
        addSlot(CSK_HOTBAR, i, 8.0f + i * 18.0f, 142.0f);
}

void pushCreative(short id, short aux) {
    if (id <= 0 || id >= 4096) return;
    Item* item = Item::items[id];
    if (!item) return;
    s_state.creativeList.push_back(ItemInstance(id, 1, aux));
}

void buildCreativeList() {
    s_state.creativeList.clear();
    s_state.creativeList.reserve(512);

    // Vanilla Java 1.2.5 ContainerCreative item order, mapped to this port's
    // block/item ids and metadata values.
    static const struct { short id; unsigned char aux; } kBlocks[] = {
        { BLOCK_COBBLESTONE, 0 }, { BLOCK_STONE, 0 },
        { BLOCK_ORE_DIAMOND, 0 }, { BLOCK_ORE_GOLD, 0 }, { BLOCK_ORE_IRON, 0 },
        { BLOCK_ORE_COAL, 0 }, { BLOCK_ORE_LAPIS, 0 }, { BLOCK_ORE_REDSTONE, 0 },
        { BLOCK_STONE_BRICKS, SB_NORMAL }, { BLOCK_STONE_BRICKS, SB_MOSSY },
        { BLOCK_STONE_BRICKS, SB_CRACKED },
        { BLOCK_CLAY, 0 }, { BLOCK_DIAMOND_BLOCK, 0 }, { BLOCK_GOLD_BLOCK, 0 },
        { BLOCK_IRON_BLOCK, 0 }, { BLOCK_BEDROCK, 0 }, { BLOCK_LAPIS_BLOCK, 0 },
        { BLOCK_COAL_BLOCK, 0 },
        { BLOCK_BRICKS, 0 }, { BLOCK_MOSSY_COBBLE, 0 },
        { BLOCK_COBBLE_WALL, WALL_COBBLE }, { BLOCK_COBBLE_WALL, WALL_MOSSY },
        { BLOCK_SLAB, DSLAB_STONE }, { BLOCK_SLAB, DSLAB_SAND },
        { BLOCK_WOOD_SLAB, PLANK_OAK }, { BLOCK_WOOD_SLAB, PLANK_SPRUCE },
        { BLOCK_WOOD_SLAB, PLANK_BIRCH }, { BLOCK_WOOD_SLAB, PLANK_JUNGLE },
        { BLOCK_SLAB, DSLAB_COBBLE }, { BLOCK_SLAB, DSLAB_BRICK },
        { BLOCK_SLAB, DSLAB_SMOOTHBRICK }, { BLOCK_SLAB, DSLAB_QUARTZ },
        { BLOCK_OBSIDIAN, 0 }, { BLOCK_GLOWING_OBSIDIAN, 0 },
        { BLOCK_NETHERRACK, 0 }, { BLOCK_GLOWSTONE, 0 },
        { BLOCK_QUARTZ_BLOCK, QZ_DEFAULT }, { BLOCK_QUARTZ_BLOCK, QZ_PILLAR },
        { BLOCK_QUARTZ_BLOCK, QZ_CHISELED },
        { BLOCK_LOG, LOG_OAK }, { BLOCK_LOG, LOG_SPRUCE }, { BLOCK_LOG, LOG_BIRCH },
        { BLOCK_LOG, LOG_JUNGLE },
        { BLOCK_LEAVES, LEAF_OAK }, { BLOCK_LEAVES, LEAF_SPRUCE },
        { BLOCK_LEAVES, LEAF_BIRCH }, { BLOCK_LEAVES, LEAF_JUNGLE },
        { BLOCK_DIRT, 0 }, { BLOCK_GRASS, 0 }, { BLOCK_SAND, 0 },
        { BLOCK_SANDSTONE, SS_DEFAULT }, { BLOCK_SANDSTONE, SS_CHISELED },
        { BLOCK_SANDSTONE, SS_SMOOTH },
        { BLOCK_GRAVEL, 0 }, { BLOCK_COBWEB, 0 }, { BLOCK_HAY_BLOCK, 0 },
        { BLOCK_PLANKS, PLANK_OAK }, { BLOCK_PLANKS, PLANK_SPRUCE },
        { BLOCK_PLANKS, PLANK_BIRCH }, { BLOCK_PLANKS, PLANK_JUNGLE },
        { BLOCK_SAPLING, LEAF_OAK }, { BLOCK_SAPLING, LEAF_SPRUCE },
        { BLOCK_SAPLING, LEAF_BIRCH }, { BLOCK_SAPLING, LEAF_JUNGLE },
        { BLOCK_TALLGRASS, TG_DEAD_SHRUB },
        { BLOCK_SPONGE, 0 }, { BLOCK_ICE, 0 }, { BLOCK_SNOW_BLOCK, 0 },
        { BLOCK_TOPSNOW, 0 },
        { BLOCK_FLOWER, 0 }, { BLOCK_ROSE, 0 },
        { BLOCK_MUSHROOM_BROWN, 0 }, { BLOCK_MUSHROOM_RED, 0 },
        { BLOCK_CACTUS, 0 }, { BLOCK_MELON, 0 }, { BLOCK_PUMPKIN, 0 },
        { BLOCK_PUMPKIN_LIT, 0 },
        { BLOCK_IRON_BARS, 0 }, { BLOCK_GLASS_PANE, 0 },
        { BLOCK_NETHER_BRICK, 0 }, { BLOCK_NETHER_REACTOR, 0 },
        { BLOCK_TALLGRASS, TG_TALL_GRASS }, { BLOCK_TALLGRASS, TG_FERN },
        { BLOCK_CHEST, 0 }, { BLOCK_CRAFTING_TABLE, 0 }, { BLOCK_STONECUTTER, 0 },
        { BLOCK_GLASS, 0 }, { BLOCK_TNT, 0 }, { BLOCK_BOOKSHELF, 0 },
        { BLOCK_WOOL, 0 }, { BLOCK_WOOL, 8 }, { BLOCK_WOOL, 7 }, { BLOCK_WOOL, 15 },
        { BLOCK_WOOL, 12 }, { BLOCK_WOOL, 14 }, { BLOCK_WOOL, 1 }, { BLOCK_WOOL, 4 },
        { BLOCK_WOOL, 5 }, { BLOCK_WOOL, 13 }, { BLOCK_WOOL, 9 }, { BLOCK_WOOL, 3 },
        { BLOCK_WOOL, 11 }, { BLOCK_WOOL, 10 }, { BLOCK_WOOL, 2 }, { BLOCK_WOOL, 6 },
        { BLOCK_CARPET, 0 }, { BLOCK_CARPET, 8 }, { BLOCK_CARPET, 7 }, { BLOCK_CARPET, 15 },
        { BLOCK_CARPET, 12 }, { BLOCK_CARPET, 14 }, { BLOCK_CARPET, 1 }, { BLOCK_CARPET, 4 },
        { BLOCK_CARPET, 5 }, { BLOCK_CARPET, 13 }, { BLOCK_CARPET, 9 }, { BLOCK_CARPET, 3 },
        { BLOCK_CARPET, 11 }, { BLOCK_CARPET, 10 }, { BLOCK_CARPET, 2 }, { BLOCK_CARPET, 6 },
        { BLOCK_FURNACE, 0 }, { BLOCK_FENCE, 0 }, { BLOCK_FENCE_GATE, 0 },
        { BLOCK_LADDER, 0 }, { BLOCK_RAIL, 0 }, { BLOCK_GOLDEN_RAIL, 0 },
        { BLOCK_TORCH, 0 },
        { BLOCK_STAIRS_PLANKS, 0 }, { BLOCK_STAIRS_COBBLESTONE, 0 },
        { BLOCK_STAIRS_BRICK, 0 }, { BLOCK_STAIRS_STONE_BRICK, 0 },
        { BLOCK_STAIRS_NETHER_BRICK, 0 }, { BLOCK_STAIRS_SANDSTONE, 0 },
        { BLOCK_STAIRS_QUARTZ, 0 }, { BLOCK_STAIRS_SPRUCE, 0 },
        { BLOCK_STAIRS_BIRCH, 0 }, { BLOCK_STAIRS_JUNGLE, 0 },
        { BLOCK_TRAPDOOR, 0 },
    };
    for (std::size_t i = 0; i < sizeof(kBlocks) / sizeof(kBlocks[0]); ++i)
        pushCreative(kBlocks[i].id, kBlocks[i].aux);

    for (int id = 256; id < 512; ++id) {
        if (id == ITEM_SPAWN_EGG) continue;
        if (id == 326) { pushCreative(ITEM_BUCKET, BLOCK_WATER); continue; }
        if (id == 327) { pushCreative(ITEM_BUCKET, BLOCK_LAVA); continue; }
        if (id == 335) { pushCreative(ITEM_BUCKET, BUCKET_MILK); continue; }
        Item* item = Item::items[id];
        if (!item) continue;
        pushCreative((short)id, 0);
    }

    for (short aux = 1; aux < 16; ++aux)
        pushCreative(ITEM_BONEMEAL, aux);

    static const short kEggs[] = {
        EntityTypes::IdChicken, EntityTypes::IdCow, EntityTypes::IdPig,
        EntityTypes::IdSheep, EntityTypes::IdZombie, EntityTypes::IdCreeper,
        EntityTypes::IdSkeleton, EntityTypes::IdSpider, EntityTypes::IdPigZombie,
    };
    for (std::size_t i = 0; i < sizeof(kEggs) / sizeof(kEggs[0]); ++i)
        pushCreative(ITEM_SPAWN_EGG, kEggs[i]);
}

void buildCreativeSlots() {
    s_state.slotCount = 0;
    for (int i = 0; i < 72; ++i) {
        addSlot(CSK_CREATIVE_GRID, i, 8.0f + (i % 8) * 18.0f,
                18.0f + (i / 8) * 18.0f);
    }
    for (int i = 0; i < 9; ++i)
        addSlot(CSK_HOTBAR, i, 8.0f + i * 18.0f, 184.0f);
}

int internalGridSlot(Inventory* inv, int gridIndex) {
    return inv->firstGridSlot() + gridIndex;
}

// Re-pack the player inventory into the 36 distinct slots used by the
// vanilla Java container: 27 main slots (0..26), 8 linked hotbar slots
// (27..34), and the ninth hotbar slot (35).
void prepareInventory() {
    if (!g_level.player || !g_level.player->inventory) return;
    Inventory* inv = g_level.player->inventory;
    const int G = inv->firstGridSlot();

    bool canonical = true;
    for (int i = 0; i < Inventory::HOTBAR; ++i) {
        if (inv->getLinkedSlot(i) != G + 27 + i) { canonical = false; break; }
    }
    if (canonical) return;

    ItemInstance gridSnap[36];
    bool gridUsed[36];
    for (int g = 0; g < 36; ++g) {
        ItemInstance* it = inv->gridItem(g);
        if (it && !it->isNull()) {
            gridSnap[g] = *it;
            gridUsed[g] = true;
        } else {
            gridSnap[g].setNull();
            gridUsed[g] = false;
        }
    }

    ItemInstance hot[8];
    bool hotUsed[8];
    bool consumed[36];
    for (int g = 0; g < 36; ++g) consumed[g] = false;
    for (int i = 0; i < 8; ++i) {
        hot[i].setNull();
        hotUsed[i] = false;
        int link = inv->getLinkedSlot(i);
        int g = link - G;
        if (g >= 0 && g < 36 && gridUsed[g] && !consumed[g]) {
            hot[i] = gridSnap[g];
            hotUsed[i] = true;
            consumed[g] = true;
        }
    }

    int rem[36];
    int remN = 0;
    for (int g = 0; g < 36; ++g)
        if (gridUsed[g] && !consumed[g]) rem[remN++] = g;

    ItemInstance hot8;
    hot8.setNull();
    bool hot8Used = false;
    int hot8Pos = -1;
    for (int i = 0; i < remN; ++i) {
        if (rem[i] == 35) { hot8Pos = i; break; }
    }
    if (hot8Pos < 0 && remN > 0) hot8Pos = remN - 1;
    if (hot8Pos >= 0) {
        hot8 = gridSnap[rem[hot8Pos]];
        hot8Used = true;
        for (int i = hot8Pos; i + 1 < remN; ++i) rem[i] = rem[i + 1];
        --remN;
    }

    inv->clearInventory();
    for (int i = 0; i < Inventory::HOTBAR; ++i) inv->linkSlot(i, -1);

    for (int i = 0; i < 27; ++i) {
        if (i < remN) {
            ItemInstance it = gridSnap[rem[i]];
            inv->setItem(G + i, &it);
        }
    }
    for (int i = 0; i < 8; ++i) {
        inv->linkSlot(i, G + 27 + i);
        if (hotUsed[i]) {
            ItemInstance it = hot[i];
            inv->setItem(G + 27 + i, &it);
        }
    }
    if (hot8Used) inv->setItem(G + 35, &hot8);
}

ItemInstance* slotPtr(const CSlot& slot) {
    if (!g_level.player) return 0;
    Inventory* inv = g_level.player->inventory;
    switch (slot.kind) {
        case CSK_CRAFT:
            return (slot.index < 9 && !s_state.grid[slot.index].isNull())
                ? &s_state.grid[slot.index] : 0;
        case CSK_ARMOR:
            return g_level.player->getArmor(slot.index);
        case CSK_MAIN:
            return (slot.index < 27) ? inv->gridItem(slot.index) : 0;
        case CSK_HOTBAR: {
            int g = (slot.index < 8) ? (27 + slot.index) : 35;
            return inv->gridItem(g);
        }
        default:
            return 0;
    }
}

ItemInstance slotCopy(const CSlot& slot) {
    if (slot.kind == CSK_RESULT) {
        return s_state.result.isNull() ? ItemInstance() : s_state.result;
    }
    ItemInstance* p = slotPtr(slot);
    if (p && !p->isNull()) return *p;
    return ItemInstance();
}

void setSlot(const CSlot& slot, const ItemInstance& value) {
    if (!g_level.player) return;
    ItemInstance val = value;
    if (val.count <= 0) val.setNull();
    Inventory* inv = g_level.player->inventory;
    switch (slot.kind) {
        case CSK_CRAFT:
            if (slot.index < 9) s_state.grid[slot.index] = val.isNull() ? ItemInstance() : val;
            break;
        case CSK_ARMOR:
            g_level.player->setArmor(slot.index, val.isNull() ? 0 : &val);
            break;
        case CSK_MAIN:
            if (slot.index < 27)
                inv->setItem(internalGridSlot(inv, slot.index), val.isNull() ? 0 : &val);
            break;
        case CSK_HOTBAR: {
            int g = (slot.index < 8) ? (27 + slot.index) : 35;
            inv->setItem(internalGridSlot(inv, g), val.isNull() ? 0 : &val);
            break;
        }
        default:
            break;
    }
}

int stackMax(const ItemInstance& it) {
    if (it.isNull()) return 64;
    int m = it.getMaxStackSize();
    if (m < 1) m = 1;
    if (m > 64) m = 64;
    return m;
}

int slotLimit(const CSlot& slot, const ItemInstance& it) {
    (void)it;
    if (slot.kind == CSK_ARMOR) return 1;
    if (slot.kind == CSK_RESULT) return 0;
    return 64;
}

bool canPlaceInSlot(const CSlot& slot, const ItemInstance& it) {
    if (it.isNull()) return false;
    if (slot.kind == CSK_RESULT) return false;
    if (slot.kind == CSK_ARMOR) {
        if (slot.index == 0 && it.id == BLOCK_PUMPKIN) return true;
        Item* item = it.getItem();
        if (!item || !item->isArmor()) return false;
        return ((ArmorItem*)item)->getSlot() == slot.index;
    }
    return slot.kind == CSK_CRAFT || slot.kind == CSK_MAIN || slot.kind == CSK_HOTBAR;
}

bool sameStack(const ItemInstance& a, const ItemInstance& b) {
    return a.id == b.id && a.data == b.data;
}

bool findCraftResult(ItemInstance& out) {
    const int cells = s_state.gw * s_state.gh;
    if (cells <= 0) return false;

    int occupied = 0;
    const ItemInstance* first = 0;
    const ItemInstance* second = 0;
    for (int i = 0; i < cells; ++i) {
        if (s_state.grid[i].isNull()) continue;
        if (occupied == 0) first = &s_state.grid[i];
        else if (occupied == 1) second = &s_state.grid[i];
        ++occupied;
    }
    if (occupied == 2 && first && second &&
        first->id == second->id && first->count == 1 && second->count == 1) {
        Item* item = first->getItem();
        if (item && item->maxDamage > 0) {
            int m = item->maxDamage;
            int remaining = (m - first->data) + (m - second->data) + m * 10 / 100;
            int dmg = m - remaining;
            if (dmg < 0) dmg = 0;
            if (dmg > m) dmg = m;
            out = ItemInstance(first->id, 1, (short)dmg);
            return true;
        }
    }

    const std::vector<Recipe*>& recipes = Recipes::getInstance()->getRecipes();
    for (unsigned int i = 0; i < recipes.size(); ++i) {
        Recipe* r = recipes[i];
        if (!r) continue;
        if (!r->matchesGrid(s_state.grid, s_state.gw, s_state.gh)) continue;
        ItemInstance res = r->getResultItem();
        if (!res.isNull()) {
            out = res;
            return true;
        }
    }
    return false;
}

void recomputeResult() {
    if (s_state.ctx != CCTX_INVENTORY && s_state.ctx != CCTX_WORKBENCH) {
        s_state.result.setNull();
        return;
    }
    ItemInstance res;
    if (findCraftResult(res)) s_state.result = res;
    else s_state.result.setNull();
}

void mergeIntoSlot(ItemInstance& stack, const CSlot& target) {
    if (stack.isNull()) return;
    if (!canPlaceInSlot(target, stack)) return;
    ItemInstance* dst = slotPtr(target);
    int limit = slotLimit(target, stack);
    if (!dst || dst->isNull()) {
        int lim = stackMax(stack);
        if (lim > limit) lim = limit;
        if (lim < 1) return;
        int take = stack.count < lim ? stack.count : lim;
        if (take <= 0) return;
        ItemInstance put(stack.id, (short)take, stack.data);
        setSlot(target, put);
        stack.count = (short)(stack.count - take);
        if (stack.count <= 0) stack.setNull();
        return;
    }
    if (!sameStack(*dst, stack)) return;
    int maxStack = stackMax(*dst);
    int lim = maxStack < limit ? maxStack : limit;
    int space = lim - dst->count;
    if (space <= 0) return;
    int take = stack.count < space ? stack.count : space;
    dst->count = (short)(dst->count + take);
    stack.count = (short)(stack.count - take);
    if (stack.count <= 0) stack.setNull();
}

void mergeStackRange(ItemInstance& stack, int startSlot, int endSlot, bool reverse) {
    if (stack.isNull()) return;
    const int step = reverse ? -1 : 1;
    const int first = reverse ? endSlot - 1 : startSlot;
    const int last  = reverse ? startSlot : endSlot - 1;

    // Pass 1: top up existing compatible stacks.
    for (int i = first; reverse ? (i >= last) : (i <= last); i += step) {
        if (stack.isNull()) return;
        if (i < 0 || i >= s_state.slotCount) continue;
        const CSlot& sl = s_state.slots[i];
        if (!canPlaceInSlot(sl, stack)) continue;
        ItemInstance* dst = slotPtr(sl);
        if (!dst || dst->isNull()) continue;
        if (!sameStack(*dst, stack)) continue;
        if (stackMax(*dst) <= 1) continue;
        int limit = slotLimit(sl, stack);
        int maxStack = stackMax(*dst);
        int lim = maxStack < limit ? maxStack : limit;
        int space = lim - dst->count;
        if (space <= 0) continue;
        int take = stack.count < space ? stack.count : space;
        dst->count = (short)(dst->count + take);
        stack.count = (short)(stack.count - take);
        if (stack.count <= 0) { stack.setNull(); return; }
    }

    // Pass 2: fill empty slots.
    for (int i = first; reverse ? (i >= last) : (i <= last); i += step) {
        if (stack.isNull()) return;
        if (i < 0 || i >= s_state.slotCount) continue;
        const CSlot& sl = s_state.slots[i];
        if (!canPlaceInSlot(sl, stack)) continue;
        ItemInstance* dst = slotPtr(sl);
        if (dst && !dst->isNull()) continue;
        int limit = slotLimit(sl, stack);
        int lim = stackMax(stack);
        if (lim > limit) lim = limit;
        if (lim < 1) continue;
        int take = stack.count < lim ? stack.count : lim;
        ItemInstance put(stack.id, (short)take, stack.data);
        setSlot(sl, put);
        stack.count = (short)(stack.count - take);
        if (stack.count <= 0) stack.setNull();
    }
}

void addToInventoryOrDrop(ItemInstance& stack) {
    if (stack.isNull()) return;
    if (s_state.ctx == CCTX_INVENTORY) mergeStackRange(stack, 9, 45, false);
    else if (s_state.ctx == CCTX_WORKBENCH) mergeStackRange(stack, 10, 46, false);
    if (!stack.isNull() && g_level.player) {
        g_level.player->drop(new ItemInstance(stack));
        stack.setNull();
    }
}

void consumeIngredientsOnce() {
    if (s_state.ctx != CCTX_INVENTORY && s_state.ctx != CCTX_WORKBENCH) return;
    const int cells = s_state.gw * s_state.gh;
    for (int i = 0; i < cells; ++i) {
        ItemInstance& ing = s_state.grid[i];
        if (ing.isNull()) continue;
        if (ing.id == ITEM_BUCKET && ing.data == BUCKET_MILK) {
            ing.count = (short)(ing.count - 1);
            bool emptied = (ing.count <= 0);
            if (emptied) ing.setNull();
            ItemInstance bucket(ITEM_BUCKET, 1, BUCKET_EMPTY);
            ItemInstance before = bucket;
            if (!bucket.isNull()) {
                if (s_state.ctx == CCTX_INVENTORY) mergeStackRange(bucket, 9, 45, false);
                else mergeStackRange(bucket, 10, 46, false);
                if (!bucket.isNull()) {
                    if (emptied) {
                        s_state.grid[i] = bucket;
                        bucket.setNull();
                    } else {
                        g_level.player->drop(new ItemInstance(bucket));
                        bucket.setNull();
                    }
                }
            }
            (void)before;
            continue;
        }
        ing.count = (short)(ing.count - 1);
        if (ing.count <= 0) ing.setNull();
    }
    recomputeResult();
}

int spaceForStackInRange(const ItemInstance& stack, int startSlot, int endSlot, bool reverse) {
    if (stack.isNull()) return 0;
    const int maxStack = stackMax(stack);
    int total = 0;
    const int step = reverse ? -1 : 1;
    const int first = reverse ? endSlot - 1 : startSlot;
    const int last  = reverse ? startSlot : endSlot - 1;
    for (int i = first; reverse ? (i >= last) : (i <= last); i += step) {
        if (i < 0 || i >= s_state.slotCount) continue;
        const CSlot& sl = s_state.slots[i];
        if (!canPlaceInSlot(sl, stack)) continue;
        ItemInstance* dst = slotPtr(sl);
        int lim = slotLimit(sl, stack);
        if (lim > maxStack) lim = maxStack;
        if (!dst || dst->isNull()) {
            total += lim;
        } else if (sameStack(*dst, stack)) {
            int space = lim - dst->count;
            if (space > 0) total += space;
        }
        if (total >= stack.count) return total;
    }
    return total;
}

bool resultToInventory() {
    recomputeResult();
    if (s_state.result.isNull()) return false;
    int start = (s_state.ctx == CCTX_WORKBENCH) ? 10 : 9;
    int end   = (s_state.ctx == CCTX_WORKBENCH) ? 46 : 45;
    int room = spaceForStackInRange(s_state.result, start, end, true);
    if (room < s_state.result.count) return false;
    ItemInstance stack = s_state.result;
    mergeStackRange(stack, start, end, true);
    if (!stack.isNull()) return false;
    consumeIngredientsOnce();
    return true;
}

void handleResultClick(int button, bool shift) {
    if (s_state.ctx != CCTX_INVENTORY && s_state.ctx != CCTX_WORKBENCH) return;
    recomputeResult();
    if (s_state.result.isNull()) return;
    if (shift) {
        resultToInventory();
        return;
    }
    if (s_state.carried.isNull()) {
        s_state.carried = s_state.result;
        consumeIngredientsOnce();
        return;
    }
    if (sameStack(s_state.carried, s_state.result)) {
        int maxStack = stackMax(s_state.result);
        if (s_state.carried.count + s_state.result.count <= maxStack) {
            s_state.carried.count = (short)(s_state.carried.count + s_state.result.count);
            consumeIngredientsOnce();
        }
    }
}

void creativeClick(const CSlot& sl, int button, bool shift);

void quickMoveSlot(int slotIndex) {
    if (slotIndex < 0 || slotIndex >= s_state.slotCount) return;
    const CSlot& sl = s_state.slots[slotIndex];

    if (s_state.ctx == CCTX_CREATIVE) {
        if (sl.kind == CSK_CREATIVE_GRID) {
            creativeClick(sl, 0, true);
        }
        return;
    }
    if (sl.kind == CSK_RESULT) {
        resultToInventory();
        return;
    }

    ItemInstance stack = slotCopy(sl);
    if (stack.isNull()) return;

    if (s_state.ctx == CCTX_INVENTORY) {
        if (sl.kind == CSK_MAIN) {
            mergeStackRange(stack, 36, 45, false);
        } else if (sl.kind == CSK_HOTBAR) {
            mergeStackRange(stack, 9, 36, false);
        } else if (sl.kind == CSK_ARMOR || sl.kind == CSK_CRAFT) {
            mergeStackRange(stack, 9, 45, false);
        }
    } else if (s_state.ctx == CCTX_WORKBENCH) {
        if (sl.kind == CSK_MAIN) {
            mergeStackRange(stack, 37, 46, false);
        } else if (sl.kind == CSK_HOTBAR) {
            mergeStackRange(stack, 10, 37, false);
        } else if (sl.kind == CSK_CRAFT) {
            mergeStackRange(stack, 10, 46, false);
        }
    }

    setSlot(sl, stack);
    if (sl.kind == CSK_CRAFT) recomputeResult();
}

void normalSlotClick(const CSlot& sl, int button) {
    if (sl.kind == CSK_RESULT || sl.kind == CSK_CREATIVE_GRID) return;
    ItemInstance cur = slotCopy(sl);
    ItemInstance& carried = s_state.carried;

    if (cur.isNull()) {
        if (carried.isNull() || !canPlaceInSlot(sl, carried)) return;
        int lim = slotLimit(sl, carried);
        int maxStack = stackMax(carried);
        if (lim > maxStack) lim = maxStack;
        int amount = (button != 0) ? 1 : carried.count;
        if (amount > lim) amount = lim;
        if (amount <= 0) return;
        ItemInstance piece(carried.id, (short)amount, carried.data);
        setSlot(sl, piece);
        carried.count = (short)(carried.count - amount);
        if (carried.count <= 0) carried.setNull();
        if (sl.kind == CSK_CRAFT) recomputeResult();
        return;
    }

    if (carried.isNull()) {
        int amount = (button != 0) ? (cur.count + 1) / 2 : cur.count;
        if (amount > cur.count) amount = cur.count;
        if (amount <= 0) return;
        ItemInstance piece(cur.id, (short)amount, cur.data);
        carried = piece;
        cur.count = (short)(cur.count - amount);
        if (cur.count <= 0) cur.setNull();
        setSlot(sl, cur);
        if (sl.kind == CSK_CRAFT) recomputeResult();
        return;
    }

    if (!canPlaceInSlot(sl, carried)) return;

    if (sameStack(cur, carried) && stackMax(cur) > 1) {
        int lim = stackMax(cur);
        int slLim = slotLimit(sl, cur);
        if (slLim < lim) lim = slLim;
        int space = lim - cur.count;
        if (space > 0) {
            int amount = (button != 0) ? 1 : carried.count;
            if (amount > space) amount = space;
            if (amount > 0) {
                cur.count = (short)(cur.count + amount);
                carried.count = (short)(carried.count - amount);
                if (carried.count <= 0) carried.setNull();
                setSlot(sl, cur);
                if (sl.kind == CSK_CRAFT) recomputeResult();
            }
        }
        return;
    }

    int lim = slotLimit(sl, carried);
    if (carried.count <= lim) {
        setSlot(sl, carried);
        carried = cur;
        if (sl.kind == CSK_CRAFT) recomputeResult();
    }
}

const ItemInstance* creativeDisplayItem(int slotIndex) {
    int row = slotIndex / 8;
    int col = slotIndex % 8;
    int itemIndex = (s_state.creativeFirstRow + row) * 8 + col;
    if (itemIndex < 0 || itemIndex >= (int)s_state.creativeList.size()) return 0;
    return &s_state.creativeList[itemIndex];
}

int creativeMaxFirstRow() {
    int totalRows = ((int)s_state.creativeList.size() + 7) / 8;
    return totalRows > 9 ? totalRows - 9 : 0;
}

void creativeScrollRows(int dir) {
    int maxFirst = creativeMaxFirstRow();
    int target = s_state.creativeFirstRow + dir;
    if (target < 0) target = 0;
    if (target > maxFirst) target = maxFirst;
    if (target == s_state.creativeFirstRow) return;
    s_state.creativeFirstRow = target;
    s_state.scroll = maxFirst > 0 ? (float)target / (float)maxFirst : 0.0f;
}

void creativeClick(const CSlot& sl, int button, bool shift) {
    const ItemInstance* listedPtr = creativeDisplayItem(sl.index);
    ItemInstance listed;
    if (listedPtr) listed = *listedPtr; else listed.setNull();
    ItemInstance& held = s_state.carried;

    if (!held.isNull() && !listed.isNull() && held.id == listed.id) {
        int maxStack = stackMax(held);
        if (button == 0) {
            if (shift) held.count = (short)maxStack;
            else if (held.count < maxStack) held.count = (short)(held.count + 1);
        } else if (button == 1) {
            if (held.count <= 1) held.setNull();
            else held.count = (short)(held.count - 1);
        }
        return;
    }
    if (!held.isNull()) {
        held.setNull();
        return;
    }
    if (listed.isNull()) {
        held.setNull();
        return;
    }
    held = listed;
    if (shift) held.count = (short)stackMax(held);
}

void clickSlot(int slotIndex, int button, bool shift) {
    if (slotIndex < 0 || slotIndex >= s_state.slotCount) return;
    const CSlot& sl = s_state.slots[slotIndex];

    if (s_state.ctx == CCTX_CREATIVE) {
        if (sl.kind == CSK_CREATIVE_GRID) {
            creativeClick(sl, button, shift);
            return;
        }
        if (sl.kind == CSK_HOTBAR) {
            if (shift) return;
            normalSlotClick(sl, button);
            return;
        }
    }

    if (sl.kind == CSK_RESULT) {
        handleResultClick(button, shift);
        return;
    }
    if (shift) {
        quickMoveSlot(slotIndex);
        return;
    }
    normalSlotClick(sl, button);
}

int pickSlotDirection(int current, int dx, int dy) {
    if (current < 0 || current >= s_state.slotCount) return current;
    const CSlot& cur = s_state.slots[current];
    int originX = (int)lroundf(cur.x + 8.0f);
    int originY = (int)lroundf(cur.y + 8.0f);
    int forward = -1, forwardScore = 0;
    int wrapped = -1, wrappedScore = 0;

    for (int i = 0; i < s_state.slotCount; ++i) {
        if (i == current) continue;
        const CSlot& t = s_state.slots[i];
        int x = (int)lroundf(t.x + 8.0f);
        int y = (int)lroundf(t.y + 8.0f);
        int along = (x - originX) * dx + (y - originY) * dy;
        int perp = dx != 0 ? abs(y - originY) : abs(x - originX);
        if (along > 0) {
            int score = along + perp * 4;
            if (forward < 0 || score < forwardScore) {
                forward = i; forwardScore = score;
            }
        } else {
            int score = (x * dx + y * dy) + perp * 4;
            if (wrapped < 0 || score < wrappedScore) {
                wrapped = i; wrappedScore = score;
            }
        }
    }
    return forward >= 0 ? forward : (wrapped >= 0 ? wrapped : current);
}

void moveSelection(int dx, int dy) {
    int old = s_state.sel;
    if (s_state.ctx == CCTX_CREATIVE && s_state.sel < 72) {
        int col = s_state.sel % 8;
        int row = s_state.sel / 8;
        if (dx != 0) {
            int nc = col + dx;
            if (nc >= 0 && nc < 8) s_state.sel = row * 8 + nc;
        } else if (dy < 0) {
            if (row > 0) s_state.sel = (row - 1) * 8 + col;
            else creativeScrollRows(-1);
        } else if (dy > 0) {
            if (row < 8) s_state.sel = (row + 1) * 8 + col;
            else s_state.sel = 72 + col;
        }
    } else {
        s_state.sel = pickSlotDirection(s_state.sel, dx, dy);
    }
    if (s_state.sel != old) soundPlay("random.click", 0.6f, 1.0f);
}

void initInventoryState() {
    if (!g_level.player || !g_level.player->inventory) return;
    prepareInventory();
    clearState();
    bool creative = g_level.player->inventory->isCreative();
    if (creative) {
        s_state.ctx = CCTX_CREATIVE;
        buildCreativeList();
        buildCreativeSlots();
        s_state.creativeFirstRow = 0;
        s_state.scroll = 0.0f;
    } else {
        s_state.ctx = CCTX_INVENTORY;
        s_state.gw = 2;
        s_state.gh = 2;
        for (int i = 0; i < 4; ++i) s_state.grid[i].setNull();
        buildSurvivalSlots();
    }
    s_state.sel = 0;
    recomputeResult();
}

void ensureInventoryState() {
    if (!g_level.player) return;
    if (g_invOpen) {
        bool creative = g_level.player->inventory->isCreative();
        int want = creative ? CCTX_CREATIVE : CCTX_INVENTORY;
        if (s_state.ctx != want) initInventoryState();
    }
}

void ensureWorkbenchState() {
    if (!g_level.player) return;
    if (g_craftOpen && s_state.ctx != CCTX_WORKBENCH) classicJavaWorkbenchOpen();
}

void dropStack(ItemInstance& stack, bool dropItems) {
    if (stack.isNull()) return;
    if (dropItems && g_worldBuilt && g_level.player) {
        g_level.player->drop(new ItemInstance(stack));
    }
    stack.setNull();
}

void closeCurrent(bool dropItems) {
    if (s_state.ctx != CCTX_NONE) {
        dropStack(s_state.carried, dropItems);
        if (s_state.ctx == CCTX_INVENTORY || s_state.ctx == CCTX_WORKBENCH) {
            int cells = s_state.gw * s_state.gh;
            for (int i = 0; i < cells; ++i) dropStack(s_state.grid[i], dropItems);
        }
    }
    clearState();
}

bool consumeDirection(unsigned int pressed, unsigned int held,
                      const SceCtrlData& pad, int& dx, int& dy) {
    dx = 0; dy = 0;
    static float nextRepeat = 0.0f;
    static float lastMove = 0.0f;
    float now = nowSeconds();

    if (pressed & PSP_CTRL_LEFT) dx = -1;
    else if (pressed & PSP_CTRL_RIGHT) dx = 1;
    else if (pressed & PSP_CTRL_UP) dy = -1;
    else if (pressed & PSP_CTRL_DOWN) dy = 1;
    if (dx || dy) {
        nextRepeat = now + 0.25f;
        return true;
    }

    unsigned int heldDir = held & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_UP | PSP_CTRL_DOWN);
    if (heldDir && now >= nextRepeat) {
        if (held & PSP_CTRL_LEFT) dx = -1;
        else if (held & PSP_CTRL_RIGHT) dx = 1;
        else if (held & PSP_CTRL_UP) dy = -1;
        else if (held & PSP_CTRL_DOWN) dy = 1;
        nextRepeat = now + 0.09f;
        return true;
    }

    int ax = (int)pad.Lx - 128;
    int ay = (int)pad.Ly - 128;
    int aax = ax < 0 ? -ax : ax;
    int aay = ay < 0 ? -ay : ay;
    if (aax < 48 && aay < 48) { lastMove = 0.0f; return false; }
    if (lastMove > 0.0f && now - lastMove < 0.14f) return false;
    lastMove = now;
    if (aay >= aax) dy = ay < 0 ? -1 : 1;
    else dx = ax < 0 ? -1 : 1;
    return true;
}

CView viewFor(int ctx) {
    CView v;
    v.ctx = ctx;
    int ySize = (ctx == CCTX_CREATIVE) ? 208 : 166;
    float w = floorf(176.0f * CJ + 0.5f);
    float h = floorf((float)ySize * CJ + 0.5f);
    v.ox = floorf((480.0f - w) * 0.5f);
    v.oy = floorf((272.0f - h) * 0.5f);
    return v;
}

void drawClassicItem(MenuState& s, const ItemInstance& it, float lx, float ly,
                     const CView& v, bool showCount) {
    if (it.isNull()) return;
    float px = jx(v, lx);
    float py = jy(v, ly);
    float sz = 16.0f * CJ;
    drawBlockIcon(it.id, (unsigned char)(it.data < 0 ? 0 : it.data), px, py, sz, WHITE);

    if (showCount && it.count > 1) {
        char buf[12];
        snprintf(buf, sizeof(buf), "%d", (int)it.count);
        int tw = fontTextWidth(&s.font, buf);
        float tx = px + 17.0f * CJ - tw * CJ;
        float ty = py + 9.0f * CJ;
        fontDrawTextShadow(&s.font, tx, ty, buf, WHITE, CJ);
    }

    Item* item = it.getItem();
    if (item && item->maxDamage > 0 && it.data > 0) {
        int m = item->maxDamage;
        if (it.data <= m) {
            int p = (int)floorf(13.0f - (float)it.data * 13.0f / (float)m + 0.5f);
            int cc = (int)floorf(255.0f - (float)it.data * 255.0f / (float)m + 0.5f);
            if (p < 0) p = 0; else if (p > 13) p = 13;
            if (cc < 0) cc = 0; else if (cc > 255) cc = 255;
            unsigned int ca = 0xFF000000u | ((unsigned)cc << 8) | (unsigned)(255 - cc);
            unsigned int cb = 0xFF000000u | ((unsigned)(255 / 4) << 8) | (unsigned)((255 - cc) / 4);
            float bx = px + 2.0f * CJ;
            float by = py + 13.0f * CJ;
            guiFill(bx, by, 13.0f * CJ, 2.0f * CJ, 0xFF000000u);
            guiFill(bx, by, 12.0f * CJ, 1.0f * CJ, cb);
            guiFill(bx, by, (float)p * CJ, 1.0f * CJ, ca);
        }
    }
}

void drawClassicSlots(MenuState& s, const CView& v) {
    if (!g_level.player) return;
    for (int i = 0; i < s_state.slotCount; ++i) {
        const CSlot& sl = s_state.slots[i];
        if (sl.kind == CSK_ARMOR) {
            ItemInstance* worn = g_level.player->getArmor(sl.index);
            if (!worn || worn->isNull()) {
                if (s.haveGui) {
                    static const struct { float x, y, w, h; } kGhost[4] = {
                        { GA_SLOT_HELMET }, { GA_SLOT_CHESTPLATE },
                        { GA_SLOT_LEGGINGS }, { GA_SLOT_BOOTS }
                    };
                    if (sl.index < 4) {
                        float px = jx(v, sl.x);
                        float py = jy(v, sl.y);
                        textureBind(&s.guiAtlas);
                        spriteDraw(&s.guiAtlas, px, py, 16.0f * CJ, 16.0f * CJ,
                                   kGhost[sl.index].x, kGhost[sl.index].y,
                                   kGhost[sl.index].w, kGhost[sl.index].h, WHITE);
                    }
                }
            }
            continue;
        }
        if (sl.kind == CSK_CREATIVE_GRID) {
            const ItemInstance* it = creativeDisplayItem(sl.index);
            if (it) drawClassicItem(s, *it, sl.x, sl.y, v, false);
            continue;
        }
        if (sl.kind == CSK_RESULT) {
            if (!s_state.result.isNull())
                drawClassicItem(s, s_state.result, sl.x, sl.y, v, true);
            continue;
        }
        ItemInstance it = slotCopy(sl);
        if (!it.isNull()) drawClassicItem(s, it, sl.x, sl.y, v, true);
    }
}

void drawClassicHighlightAndCarried(MenuState& s, const CView& v) {
    if (s_state.sel < 0 || s_state.sel >= s_state.slotCount) return;
    const CSlot& sl = s_state.slots[s_state.sel];
    float px = jx(v, sl.x);
    float py = jy(v, sl.y);
    guiFill(px, py, 16.0f * CJ, 16.0f * CJ, 0x80FFFFFFu);
    if (!s_state.carried.isNull()) {
        drawClassicItem(s, s_state.carried, sl.x, sl.y, v, true);
    }
    if (s_haveCursorTex) {
        textureBind(&s_texCursor);
        spriteDraw(&s_texCursor, jx(v, sl.x - 2.0f), jy(v, sl.y - 2.0f),
                   20.0f * CJ, 20.0f * CJ, 0.0f, 0.0f, 32.0f, 32.0f, WHITE);
    }
}

void drawClassicTooltip(MenuState& s, const CView& v) {
    if (!s_state.carried.isNull()) return;
    if (s_state.sel < 0 || s_state.sel >= s_state.slotCount) return;
    const CSlot& sl = s_state.slots[s_state.sel];
    ItemInstance it;
    if (sl.kind == CSK_CREATIVE_GRID) {
        const ItemInstance* p = creativeDisplayItem(sl.index);
        if (p) it = *p;
    } else {
        it = slotCopy(sl);
    }
    if (it.isNull()) return;

    const char* name = getBlockName(it.id, (unsigned char)(it.data < 0 ? 0 : it.data));
    if (!name || !name[0]) return;
    float tw = (float)fontTextWidth(&s.font, name) * CJ;
    float th = 8.0f * CJ;

    float tx = v.ox + (sl.x + 22.0f) * CJ;
    float ty = v.oy + (sl.y - 10.0f) * CJ;
    float padB = 3.0f * CJ;
    if (tx + tw + padB > 476.0f) tx = 476.0f - (tw + padB);
    if (tx - padB < 4.0f) tx = 4.0f + padB;
    if (ty + th + padB > 268.0f) ty = 268.0f - (th + padB);
    if (ty - padB * 1.5f < 4.0f) ty = 4.0f + padB * 1.5f;

    (void)padB;
    unsigned int bg = cjRGBA(16, 0, 16, 0xf0);
    unsigned int borderTop = cjRGBA(80, 0, 255, 0x50);
    unsigned int borderBot = cjRGBA(40, 0, 127, 0x50);
    const float sc = CJ;
    // GuiContainer vanilla tooltip box: 3px chamfered dark background with a
    // thin purple gradient border.
    guiFill(tx - 3.0f * sc, ty - 4.0f * sc, tw + 6.0f * sc, sc, bg);
    guiFill(tx - 3.0f * sc, ty + th + 3.0f * sc, tw + 6.0f * sc, sc, bg);
    guiFill(tx - 3.0f * sc, ty - 3.0f * sc, tw + 6.0f * sc, th + 6.0f * sc, bg);
    guiFill(tx - 4.0f * sc, ty - 3.0f * sc, sc, th + 6.0f * sc, bg);
    guiFill(tx + tw + 3.0f * sc, ty - 3.0f * sc, sc, th + 6.0f * sc, bg);

    guiFillGradient(tx - 3.0f * sc, ty - 2.0f * sc, sc, th + 4.0f * sc,
                    borderTop, borderBot);
    guiFillGradient(tx + tw + 2.0f * sc, ty - 2.0f * sc, sc, th + 4.0f * sc,
                    borderTop, borderBot);
    guiFill(tx - 3.0f * sc, ty - 3.0f * sc, tw + 6.0f * sc, sc, borderTop);
    guiFill(tx - 3.0f * sc, ty + th + 2.0f * sc, tw + 6.0f * sc, sc, borderBot);

    fontDrawTextShadow(&s.font, tx, ty, name, WHITE, CJ);
}

void drawPanelFor(const CView& v, Texture* tex, bool haveTex,
                  int ySize, const char* label1, float l1x, float l1y,
                  const char* label2 = 0, float l2x = 0.0f, float l2y = 0.0f) {
    (void)haveTex;
    float w = 176.0f * CJ;
    float h = (float)ySize * CJ;
    guiFillGradient(0.0f, 0.0f, 480.0f, 272.0f, 0xC0101010u, 0xD0101010u);
    if (tex && tex->data) {
        textureBind(tex);
        spriteDraw(tex, v.ox, v.oy, w, h, 0.0f, 0.0f,
                   (float)176, (float)ySize, WHITE);
    } else {
        guiFill(v.ox, v.oy, w, h, 0xFFC6C6C6u);
    }
    (void)label1; (void)l1x; (void)l1y;
    (void)label2; (void)l2x; (void)l2y;
}

void drawPanelLabels(MenuState& s, const CView& v,
                     const char* label1, float l1x, float l1y,
                     const char* label2 = 0, float l2x = 0.0f, float l2y = 0.0f) {
    if (!s.haveFont) return;
    if (label1 && label1[0])
        fontDrawText(&s.font, jx(v, l1x), jy(v, l1y), label1, 0xFF404040u, CJ);
    if (label2 && label2[0])
        fontDrawText(&s.font, jx(v, l2x), jy(v, l2y), label2, 0xFF404040u, CJ);
}

void drawCreativeScrollbar(const CView& v) {
    if (!s_haveAllTex) return;
    int maxFirst = creativeMaxFirstRow();
    float scroll = maxFirst > 0 ? (float)s_state.creativeFirstRow / (float)maxFirst : 0.0f;
    int ky = 17 + (int)(145.0f * scroll);
    textureBind(&s_texAll);
    spriteDraw(&s_texAll, jx(v, 154.0f), jy(v, (float)ky),
               16.0f * CJ, 16.0f * CJ, 0.0f, 208.0f, 16.0f, 16.0f, WHITE);
}

void drawInventoryView(MenuState& s, const CView& v) {
    if (!g_level.player) return;
    bool creative = (s_state.ctx == CCTX_CREATIVE);
    int ySize = creative ? 208 : 166;

    if (creative) {
        drawPanelFor(v, &s_texAll, s_haveAllTex, ySize, 0, 0, 0);
    } else if (s_state.ctx == CCTX_WORKBENCH) {
        drawPanelFor(v, &s_texCraft, s_haveCraftTex, ySize, 0, 0, 0);
    } else {
        drawPanelFor(v, &s_texInv, s_haveInvTex, ySize, 0, 0, 0);
        // 3D player preview inside the black rectangle of inventory.png.
        float boxX = jx(v, 26.0f);
        float boxY = jy(v, 8.0f);
        float boxW = jsize(52.0f);
        float boxH = jsize(70.0f);
        playerModelRenderWornPreview(boxX, boxY, boxW, boxH, 0.0f);
        sceGuDisable(GU_DEPTH_TEST);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    }

    drawClassicSlots(s, v);

    if (creative) drawCreativeScrollbar(v);

    drawClassicHighlightAndCarried(s, v);

    if (creative) {
        drawPanelLabels(s, v, "Item Selection", 8.0f, 6.0f);
    } else if (s_state.ctx == CCTX_WORKBENCH) {
        drawPanelLabels(s, v, "Crafting", 28.0f, 6.0f, "Inventory", 8.0f, 72.0f);
    } else {
        drawPanelLabels(s, v, "Crafting", 86.0f, 16.0f);
    }

    drawClassicTooltip(s, v);
}

} // namespace

void classicInventoryPrepare() {
    prepareInventory();
}

void classicJavaOptionChanged(int) {
    if (g_classicJavaMenu && g_worldBuilt && g_level.player)
        prepareInventory();
}

bool classicJavaCraftingIsOpen() {
    return g_craftOpen && s_state.ctx == CCTX_WORKBENCH;
}

void classicJavaWorkbenchOpen() {
    if (!g_level.player) return;
    prepareInventory();
    clearState();
    s_state.ctx = CCTX_WORKBENCH;
    s_state.gw = 3;
    s_state.gh = 3;
    for (int i = 0; i < 9; ++i) s_state.grid[i].setNull();
    buildWorkbenchSlots();
    s_state.sel = 0;
    recomputeResult();
}

void classicJavaCloseAll(bool dropItems) {
    closeCurrent(dropItems);
}

static void prepareCJDrawState() {
    sceGuDisable(GU_DEPTH_TEST);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuEnable(GU_ALPHA_TEST);
    sceGuAlphaFunc(GU_GREATER, 0, 0xff);
    sceGuScissor(0, 0, 480, 272);
}

void classicJavaInventoryDraw(MenuState& s) {
    ensureInventoryState();
    if (s_state.ctx != CCTX_INVENTORY && s_state.ctx != CCTX_CREATIVE) return;
    ensureTextures();
    prepareCJDrawState();
    drawInventoryView(s, viewFor(s_state.ctx));
}

void classicJavaCraftingDraw(MenuState& s) {
    ensureWorkbenchState();
    if (s_state.ctx != CCTX_WORKBENCH) return;
    ensureTextures();
    prepareCJDrawState();
    drawInventoryView(s, viewFor(CCTX_WORKBENCH));
}

void classicJavaInventoryInput(MenuState& s, unsigned int pressed, unsigned int held,
                               const SceCtrlData& pad) {
    (void)s;
    ensureInventoryState();
    if (s_state.ctx != CCTX_INVENTORY && s_state.ctx != CCTX_CREATIVE) return;

    if (pressed & PSP_CTRL_CIRCLE) {
        closeCurrent(true);
        g_invOpen = false;
        soundPlay("random.click", 1.0f, 1.0f);
        return;
    }

    if (s_state.ctx == CCTX_CREATIVE) {
        if (pressed & PSP_CTRL_LTRIGGER) creativeScrollRows(-1);
        if (pressed & PSP_CTRL_RTRIGGER) creativeScrollRows(1);
        static float lastStickScroll = 0.0f;
        int ry = (int)pad.Ry - 128;
        if (ry < -48 || ry > 48) {
            float now = nowSeconds();
            if (lastStickScroll <= 0.0f || now - lastStickScroll > 0.12f) {
                lastStickScroll = now;
                creativeScrollRows(ry < 0 ? -1 : 1);
            }
        } else {
            lastStickScroll = 0.0f;
        }
    }

    if ((pressed & PSP_CTRL_CROSS) || (pressed & PSP_CTRL_SQUARE) ||
        (pressed & PSP_CTRL_TRIANGLE)) {
        int button = (pressed & PSP_CTRL_SQUARE) ? 1 : 0;
        bool shift = (pressed & PSP_CTRL_TRIANGLE) != 0;
        clickSlot(s_state.sel, button, shift);
        soundPlay("random.click", 1.0f, 1.0f);
    }

    int dx = 0, dy = 0;
    if (consumeDirection(pressed, held, pad, dx, dy)) moveSelection(dx, dy);
}

void classicJavaCraftingInput(MenuState& s, unsigned int pressed, unsigned int held,
                              const SceCtrlData& pad) {
    (void)s;
    ensureWorkbenchState();
    if (s_state.ctx != CCTX_WORKBENCH) return;

    if (pressed & PSP_CTRL_CIRCLE) {
        closeCurrent(true);
        g_craftOpen = false;
        g_uiParentIsInventory = false;
        soundPlay("random.click", 1.0f, 1.0f);
        return;
    }

    if ((pressed & PSP_CTRL_CROSS) || (pressed & PSP_CTRL_SQUARE) ||
        (pressed & PSP_CTRL_TRIANGLE)) {
        int button = (pressed & PSP_CTRL_SQUARE) ? 1 : 0;
        bool shift = (pressed & PSP_CTRL_TRIANGLE) != 0;
        clickSlot(s_state.sel, button, shift);
        soundPlay("random.click", 1.0f, 1.0f);
    }

    int dx = 0, dy = 0;
    if (consumeDirection(pressed, held, pad, dx, dy)) moveSelection(dx, dy);
}
