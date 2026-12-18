#include "client/gui/hud.h"
#include "gpu/gu.h"
#include "gpu/font.h"
#include "world/level/level.h"
#include "world/level/world.h"
#include "world/level/chunk/chunk.h"
#include "world/level/chunk/chunk_cache.h"
#include "world/entity/local_player.h"
#include "world/inventory/inventory.h"
#include "client/gamemode/gamemode.h"
#include "client/renderer/particle.h"
#include "client/player/player_state.h"

#include <pspgu.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <malloc.h>

extern World g_world;
extern Level g_level;
extern bool  g_worldBuilt;
extern int   g_showFps;
extern int   g_showCoords;
extern int   g_showExtendedInfo;

namespace {

const float kStatusSafeX = 12.0f;
const float kStatusSafeY = 12.0f;
const float kStatusFontH = 9.0f;
const float kStatusPadX  = 4.0f;
const float kStatusPadY  = 2.0f;

float drawStatusBox(MenuState& s, float y, const char* text) {
    const float w = (float)fontTextWidth(&s.font, text) + kStatusPadX * 2.0f;
    const float h = kStatusFontH + kStatusPadY * 2.0f;
    drawRect(kStatusSafeX, y, w, h, 0x70101010u);
    fontDrawText(&s.font, kStatusSafeX + kStatusPadX, y + kStatusPadY,
                 text, 0xFFFFFFFFu, 1.0f);
    return y + h;
}

const float kDebugLineSpacing = 10.0f;
const float kDebugPadX        = 4.0f;
const float kDebugPadY        = 3.0f;
const float kDebugBoxGap      = 2.0f;
const float kDebugTitleGap    = 3.0f;
const float kDebugSafeLeft    = 2.0f;
const float kDebugSafeTop     = 2.0f;
const float kDebugSafeRight   = 2.0f;

const unsigned int kDebugBoxColor      = 0x70101010u;
const unsigned int kDebugTitleBoxColor = 0x80101010u;
const unsigned int kDebugTextColor     = 0xFFFFFFFFu;

struct F3Box {
    const char* title;
    int lineCount;
    char lines[6][96];
};

void boxReset(F3Box& b, const char* title) {
    b.title = title;
    b.lineCount = 0;
}

void boxLine(F3Box& b, const char* fmt, ...) {
    if (b.lineCount >= 6) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b.lines[b.lineCount], sizeof(b.lines[0]), fmt, ap);
    va_end(ap);
    b.lineCount++;
}

float boxWidth(const MenuState& s, const F3Box& b) {
    int w = b.title ? fontTextWidth(&s.font, b.title) : 0;
    for (int i = 0; i < b.lineCount; i++) {
        const int lw = fontTextWidth(&s.font, b.lines[i]);
        if (lw > w) w = lw;
    }
    return (float)w + kDebugPadX * 2.0f;
}

float boxHeight(const F3Box& b) {
    const int lines = (b.title ? 1 : 0) + b.lineCount;
    return (float)lines * kDebugLineSpacing + kDebugPadY * 2.0f +
           (b.title ? kDebugTitleGap : 0.0f);
}

int floorDiv(int v, int d) {
    int q = v / d;
    if (v % d != 0 && ((v < 0) != (d < 0))) q--;
    return q;
}

void drawF3Box(MenuState& s, const F3Box& b, float x, float y, float w, float h) {
    drawRect(x, y, w, h, kDebugBoxColor);
    if (b.title)
        drawRect(x, y, w, kDebugPadY + kDebugLineSpacing, kDebugTitleBoxColor);

    float ty = y + kDebugPadY;
    if (b.title) {
        fontDrawTextShadow(&s.font, x + kDebugPadX, ty, b.title, kDebugTextColor, 1.0f);
        ty += kDebugLineSpacing + kDebugTitleGap;
    }
    for (int i = 0; i < b.lineCount; i++) {
        fontDrawTextShadow(&s.font, x + kDebugPadX, ty, b.lines[i], kDebugTextColor, 1.0f);
        ty += kDebugLineSpacing;
    }
}

float drawExtendedInfo(MenuState& s, float fps, int chunkUpdates) {
    static F3Box fpsBox, leftBoxes[3], rightBoxes[4];

    boxReset(fpsBox, 0);
    boxLine(fpsBox, "FPS: %d", (int)(fps + 0.5f));

    float px = 0.0f, py = 0.0f, pz = 0.0f;
    int bx = 0, by = 0, bz = 0;
    int facing = 0;
    if (g_worldBuilt && g_level.player) {
        px = g_level.player->x;
        py = g_level.player->y - PLAYER_EYE;
        pz = g_level.player->z;
        bx = (int)floorf(px);
        by = (int)floorf(py);
        bz = (int)floorf(pz);
        const int raw = (int)floorf(g_level.player->yRot * 4.0f / 360.0f + 0.5f);
        facing = ((raw % 4) + 4) % 4;
    }

    boxReset(leftBoxes[0], "Position");
    boxLine(leftBoxes[0], "XYZ: %.3f / %.3f / %.3f", px, py, pz);
    boxLine(leftBoxes[0], "Block: %d %d %d", bx, by, bz);
    {
        const int cx = floorDiv(bx, 16);
        const int cy = floorDiv(by, 16);
        const int cz = floorDiv(bz, 16);
        const int rx = bx - cx * 16;
        const int ry = by - cy * 16;
        const int rz = bz - cz * 16;
        boxLine(leftBoxes[0], "Chunk: %d %d %d in [%d %d %d]", cx, cy, cz, rx, ry, rz);
    }
    {
        static const char* const kFacing[4] = { "south", "west", "north", "east" };
        boxLine(leftBoxes[0], "Facing: %s (f: %d)", kFacing[facing & 3], facing);
    }

    int resident = 0, busy = 0, dirty = 0;
    if (g_worldBuilt) {
        const int slots = g_world.slotN * g_world.slotN;
        for (int i = 0; i < slots; i++) {
            const LevelChunk* c = &g_world.slots[i];
            if (!c->resident) continue;
            resident++;
            if (worldSlotBusy(c)) busy++;
            const ChunkMesh* m = &g_world.chunks[i];
            if (!m->drawn) continue;
            for (int si = 0; si < N_SECTIONS; si++)
                if (m->sec[si].dirty) dirty++;
        }
    }
    int visibleChunks = 0, visibleSections = 0;
    if (g_worldBuilt)
        worldRenderDebugStats(&visibleChunks, &visibleSections);

    boxReset(leftBoxes[1], "Chunk Generation");
    boxLine(leftBoxes[1], "Resident: %d/%d", resident,
            g_worldBuilt ? g_world.slotN * g_world.slotN : 0);
    boxLine(leftBoxes[1], "Radius: %d",
            g_worldBuilt ? worldGetLoadRadius(&g_world) : 0);
    boxLine(leftBoxes[1], "Pending: %d", busy);
    boxLine(leftBoxes[1], "Stream: +%u/-%u", g_streamIn, g_streamOut);

    boxReset(leftBoxes[2], "Chunk Rendering");
    boxLine(leftBoxes[2], "C: %d/%d. S: %d", visibleChunks, resident, visibleSections);
    boxLine(leftBoxes[2], "Dirty: %d", dirty);

    boxReset(rightBoxes[0], 0);
    boxLine(rightBoxes[0], "MCPE-EV PS2 1A");

    boxReset(rightBoxes[1], "Memory");
    {
        const unsigned long long maxBytes = 32ULL * 1024ULL * 1024ULL;
        const struct mallinfo mi = mallinfo();
        unsigned long long used = (unsigned long long)(unsigned int)mi.uordblks;
        unsigned long long allocated = (unsigned long long)(unsigned int)mi.arena;
        if (allocated < used) allocated = used;
        const int usedPct = (int)((used * 100ULL + maxBytes / 2ULL) / maxBytes);
        const int allocPct = (int)((allocated * 100ULL + maxBytes / 2ULL) / maxBytes);
        boxLine(rightBoxes[1], "Used memory: %d%% (%uMB) of 32MB",
                usedPct, (unsigned int)(used / (1024ULL * 1024ULL)));
        boxLine(rightBoxes[1], "Allocated memory: %d%% (%uMB)",
                allocPct, (unsigned int)(allocated / (1024ULL * 1024ULL)));
    }

    boxReset(rightBoxes[2], "Performance Impactors");
    boxLine(rightBoxes[2], "Entities: %d. TileEntities: %d",
            (int)g_level.entities.size(), (int)g_level.tileEntities.size());
    boxLine(rightBoxes[2], "Particles: %d", particlesActiveCount());
    boxLine(rightBoxes[2], "Chunk updates: %d", chunkUpdates);

    boxReset(rightBoxes[3], "System Specs");
    boxLine(rightBoxes[3], "EE: Emotion Engine (R5900) @ 294 MHz");
    boxLine(rightBoxes[3], "GS: Graphics Synthesizer @ 147 MHz");
    boxLine(rightBoxes[3], "RAM: 32 MB RDRAM, VRAM: 4 MB");
    boxLine(rightBoxes[3], "Resolution: %d x %d", GU_SCR_WIDTH, GU_SCR_HEIGHT);

    struct Placed { const F3Box* box; float x, y, w, h; };
    Placed placed[8];
    int nPlaced = 0;

    const float fpsW = boxWidth(s, fpsBox);
    const float fpsH = boxHeight(fpsBox);
    placed[nPlaced++] = { &fpsBox, kDebugSafeLeft, kDebugSafeTop, fpsW, fpsH };
    const float columnTop = kDebugSafeTop + fpsH + kDebugBoxGap;

    float leftY = columnTop;
    for (int i = 0; i < 3; i++) {
        const float w = boxWidth(s, leftBoxes[i]);
        const float h = boxHeight(leftBoxes[i]);
        placed[nPlaced++] = { &leftBoxes[i], kDebugSafeLeft, leftY, w, h };
        leftY += h + kDebugBoxGap;
    }

    float rightY = columnTop;
    for (int i = 0; i < 4; i++) {
        const float w = boxWidth(s, rightBoxes[i]);
        const float h = boxHeight(rightBoxes[i]);
        float x = (float)GU_SCR_WIDTH - kDebugSafeRight - w;
        if (x < kDebugSafeLeft) x = kDebugSafeLeft;
        placed[nPlaced++] = { &rightBoxes[i], x, rightY, w, h };
        rightY += h + kDebugBoxGap;
    }

    for (int i = 0; i < nPlaced; i++)
        drawF3Box(s, *placed[i].box, placed[i].x, placed[i].y, placed[i].w, placed[i].h);

    float bottom = kDebugSafeTop + fpsH;
    if (leftY - kDebugBoxGap > bottom) bottom = leftY - kDebugBoxGap;
    if (rightY - kDebugBoxGap > bottom) bottom = rightY - kDebugBoxGap;
    return bottom;
}

} // namespace

float drawHeritageDebugOverlays(MenuState& s, float fps, int chunkUpdates) {
    if (!s.haveFont) return 0.0f;

    if (g_showExtendedInfo)
        return drawExtendedInfo(s, fps, chunkUpdates);

    float bottom = 0.0f;
    if (g_showFps) {
        char fpsBuf[48];
        snprintf(fpsBuf, sizeof(fpsBuf), "FPS: %d", (int)(fps + 0.5f));
        bottom = drawStatusBox(s, kStatusSafeY, fpsBuf);
    }
    if (g_showCoords && g_worldBuilt && g_level.player) {
        float y = kStatusSafeY;
        if (g_showFps) y = bottom + 2.0f;
        const int px = (int)floorf(g_level.player->x);
        const int py = (int)floorf(g_level.player->y - PLAYER_EYE);
        const int pz = (int)floorf(g_level.player->z);
        char posBuf[64];
        snprintf(posBuf, sizeof(posBuf), "Position: %d, %d, %d", px, py, pz);
        bottom = drawStatusBox(s, y, posBuf);
    }
    return bottom;
}
