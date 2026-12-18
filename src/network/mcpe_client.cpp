#include "network/mcpe_client.h"

#include "platform/network.h"
#include "platform/compat/pspkernel.h"
#include "client/gui/hud.h"
#include "client/player/player_state.h"
#include "client/renderer/particle.h"

#include "world/level/world.h"
#include "world/level/level.h"
#include "world/level/chunk/chunk.h"
#include "world/entity/entity.h"
#include "world/entity/entity_types.h"
#include "world/entity/entity_factory.h"
#include "world/entity/mob.h"
#include "world/entity/mob_factory.h"
#include "world/entity/local_player.h"
#include "world/entity/remote_player.h"
#include "world/entity/item_entity.h"
#include "world/entity/painting.h"
#include "world/entity/falling_tile.h"
#include "world/entity/animal/sheep.h"
#include "world/entity/monster/creeper.h"
#include "world/level/tile/entity/tile_entity.h"
#include "world/level/tile/entity/sign_tile_entity.h"
#include "world/item/armor_item.h"
#include "world/inventory/inventory.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern World g_world;
extern Level g_level;

extern bool g_chestOpen;
extern bool g_furnaceOpen;
extern void chestOpenNetwork();
extern void furnaceOpenNetwork();

namespace mcpe {

namespace {

const std::size_t kChunkRequestWindow = 4;
const uint64_t kLoginTimeoutMs = 15000;
const uint64_t kStartTimeoutMs = 20000;

} // namespace

Client& Client::instance()
{
    static Client s_client;
    return s_client;
}

Client::Client()
    : state_(SESSION_IDLE),
      connectInitDone_(false),
      port_(19132),
      stateStartMs_(0),
      startPending_(false),
      cancelComplete_(false),
      seed_(0),
      gameType_(0),
      localEntityId_(0),
      localOwnerGuid_(0),
      spawnX_(0.0f), spawnFeetY_(64.0f), spawnZ_(0.0f),
      chunkCacheWidth_(16),
      adventureFlags_(0),
      gotOwnServerPosition_(false),
      chunkRequestsStarted_(false),
      requestCount_(0),
      requestNext_(0),
      requestInFlight_(0),
      chunksLoaded_(0),
      chunkUpdatesApplied_(false),
      levelReadyForEntities_(false),
      localInit_(false),
      lastSentX_(0), lastSentY_(0), lastSentZ_(0),
      lastSentYaw_(0), lastSentPitch_(0),
      lastSentItemId_(-2), lastSentItemAux_(-2), lastSentSlot_(-2),
      lastArmorHash_(-1),
      sneakingLast_(false),
      sessionLost_(false),
      pendingDisconnect_(false)
{
    host_[0] = displayName_[0] = username_[0] = '\0';
    status_[0] = error_[0] = sessionLostReason_[0] = '\0';
    memset(chunkLoaded_, 0, sizeof(chunkLoaded_));
    memset(dirtySectionMask_, 0, sizeof(dirtySectionMask_));
}

void Client::setStatus(const char* s)
{
    std::snprintf(status_, sizeof(status_), "%s", s ? s : "");
}

void Client::fail(const char* msg, bool disconnectPeer)
{
    std::snprintf(error_, sizeof(error_), "%s", msg ? msg : "Connection failed");
    printf("[NET] failed: %s\n", error_); fflush(stdout);
    if (disconnectPeer) rak_.disconnect(false);
    state_ = SESSION_FAILED;
    setStatus("Connection failed");
}

bool Client::beginConnect(const char* host, uint16_t port,
                          const char* displayName, const char* username)
{
    rak_.disconnect(false);
    state_ = SESSION_CONNECTING;
    connectInitDone_ = false;
    cancelComplete_ = false;
    startPending_ = false;
    sessionLost_ = false;
    pendingDisconnect_ = false;
    container_ = ContainerState();
    levelReadyForEntities_ = false;
    error_[0] = '\0';
    std::snprintf(host_, sizeof(host_), "%s", host ? host : "");
    port_ = port ? port : 19132;
    std::snprintf(displayName_, sizeof(displayName_), "%s", displayName ? displayName : "Server");
    std::snprintf(username_, sizeof(username_), "%s",
                  (username && *username) ? username : "Player");
    if (username_[0] == '\0') std::snprintf(username_, sizeof(username_), "Player");
    setStatus("Starting network...");
    return true;
}

void Client::cancelConnect()
{
    if (state_ == SESSION_CONNECTING || state_ == SESSION_AUTHENTICATING ||
        state_ == SESSION_STARTING || state_ == SESSION_FAILED)
    {
        rak_.disconnect(false);
        state_ = SESSION_IDLE;
        cancelComplete_ = true;
        setStatus("");
    }
}

void Client::updateConnecting()
{
    if (state_ == SESSION_CONNECTING)
    {
        // Keep the PS2 EE main thread as the sole caller of SIF-backed IOP
        // services (pairing with libpad/file I/O avoids RPC re-entrancy).
        if (!connectInitDone_)
        {
            setStatus("Starting network...");
            if (!Network::initialize())
            {
                fail("Network initialization failed", false);
                return;
            }
            connectInitDone_ = true;
            setStatus("Connecting...");
            return;
        }
        if (!rak_.connect(host_, port_, 8000))
        {
            const char* e = rak_.lastError();
            char msg[160];
            std::snprintf(msg, sizeof(msg), "%.120s",
                          (e && *e) ? e : "Connection failed");
            fail(msg, false);
            return;
        }
        localOwnerGuid_ = rak_.clientGuid();
        state_ = SESSION_AUTHENTICATING;
        stateStartMs_ = Network::nowMs();
        setStatus("Logging in...");
        std::vector<uint8_t> login = buildLogin(username_, 9, 9, true);
        sendPacket(login);
        return;
    }

    if (state_ == SESSION_AUTHENTICATING || state_ == SESSION_STARTING)
    {
        pumpInbox();
        if (state_ != SESSION_AUTHENTICATING && state_ != SESSION_STARTING)
            return;
        if (!rak_.isConnected())
        {
            fail("Connection lost", false);
            return;
        }
        uint64_t timeout = (state_ == SESSION_AUTHENTICATING) ? kLoginTimeoutMs : kStartTimeoutMs;
        if (Network::nowMs() - stateStartMs_ > timeout)
        {
            fail(state_ == SESSION_AUTHENTICATING ? "Server did not answer login"
                                                  : "Server did not start the game", true);
            return;
        }
    }
}

bool Client::takeStartGameRequest()
{
    if (!startPending_) return false;
    startPending_ = false;
    return true;
}

bool Client::takeCancelComplete()
{
    if (!cancelComplete_) return false;
    cancelComplete_ = false;
    return true;
}

void Client::resetToIdle()
{
    rak_.disconnect(false);
    state_ = SESSION_IDLE;
    connectInitDone_ = false;
    cancelComplete_ = false;
    startPending_ = false;
    sessionLost_ = false;
    pendingDisconnect_ = false;
    container_ = ContainerState();
    levelReadyForEntities_ = false;
    setStatus("");
    error_[0] = '\0';
}

void Client::disconnect(bool notifyPeer, const char* reason)
{
    if (rak_.isConnected() || notifyPeer)
        rak_.disconnect(notifyPeer);
    if (state_ != SESSION_IDLE)
    {
        if (reason && *reason)
        {
            std::snprintf(sessionLostReason_, sizeof(sessionLostReason_), "%s", reason);
            sessionLost_ = true;
        }
    }
    state_ = SESSION_IDLE;
    connectInitDone_ = false;
    startPending_ = false;
    pendingDisconnect_ = false;
    container_.open = false;
    container_.items.clear();
    levelReadyForEntities_ = false;
    chunksLoaded_ = 0;
    requestNext_ = requestInFlight_ = 0;
    chunkRequestsStarted_ = false;
    localInit_ = false;
    gotOwnServerPosition_ = false;
    setStatus("");
}

void Client::onWorldReleased()
{
    g_level.isClientSide = false;
    container_ = ContainerState();
    levelReadyForEntities_ = false;
    localInit_ = false;
    gotOwnServerPosition_ = false;
    if (state_ == SESSION_GENERATING || state_ == SESSION_LOADING_CHUNKS ||
        state_ == SESSION_PLAYING)
    {
        rak_.disconnect(true);
        state_ = SESSION_IDLE;
    }
    pendingDisconnect_ = false;
    sessionLost_ = false;
}

bool Client::takeSessionLost(char* reasonOut, int cap)
{
    if (!sessionLost_) return false;
    sessionLost_ = false;
    if (reasonOut && cap > 0)
    {
        std::snprintf(reasonOut, (std::size_t)cap, "%s",
                      sessionLostReason_[0] ? sessionLostReason_ : "Disconnected from server");
    }
    return true;
}

void Client::sendPacket(std::vector<uint8_t>& packet)
{
    if (packet.empty()) return;
    if (state_ == SESSION_IDLE || state_ == SESSION_FAILED ||
        state_ == SESSION_CONNECTING)
        return;
    rak_.send(packet.data(), packet.size(), net::Reliability::ReliableOrdered);
}

void Client::pumpInbox()
{
    std::vector<uint8_t> msg;
    for (;;)
    {
        if (!rak_.receive(msg, 0)) break;
        if (msg.empty()) continue;
        handlePacket(msg);
        if (state_ == SESSION_FAILED || state_ == SESSION_IDLE) break;
    }
    if ((state_ == SESSION_GENERATING || state_ == SESSION_LOADING_CHUNKS ||
         state_ == SESSION_PLAYING) && !rak_.isConnected() && !pendingDisconnect_)
    {
        pendingDisconnect_ = true;
        sessionLost_ = true;
        std::snprintf(sessionLostReason_, sizeof(sessionLostReason_), "%s",
                      "Connection lost");
    }
    // The EE render loop never blocks (the PSP vblank wait is a stub), so
    // lower-priority NETMAN/lwIP worker threads would be starved unless the
    // main thread yields briefly here.  This lets RX packets reach our socket.
    Network::sleepMs(2);
}

void Client::pump()
{
    if (state_ != SESSION_GENERATING && state_ != SESSION_LOADING_CHUNKS &&
        state_ != SESSION_PLAYING)
        return;
    pumpInbox();
}

void Client::handleLoginStatus(Reader& r)
{
    LoginStatusPacketData pkt;
    if (!parseLoginStatus(r, pkt)) return;
    if (pkt.status == LOGIN_SUCCESS)
    {
        if (state_ == SESSION_AUTHENTICATING)
        {
            state_ = SESSION_STARTING;
            stateStartMs_ = Network::nowMs();
            setStatus("Joining world...");
        }
        return;
    }
    const char* msg = "Could not connect";
    switch (pkt.status)
    {
        case LOGIN_FAILED_CLIENT_OLD: msg = "Outdated client! Please update."; break;
        case LOGIN_FAILED_SERVER_OLD: msg = "Outdated server!"; break;
        case LOGIN_FAILED_TAKEN_NICKNAME: msg = "That nickname is already in use."; break;
        case LOGIN_FAILED_BANNED: msg = "You are banned from this server."; break;
        default: break;
    }
    fail(msg, true);
}

void Client::handleStartGame(Reader& r)
{
    StartGamePacketData pkt;
    if (!parseStartGame(r, pkt))
    {
        fail("Malformed start game packet", true);
        return;
    }
    if (pkt.chunkCacheWidth != 0 && pkt.chunkCacheWidth != 16)
    {
        fail("Incompatible server: world size must be 16", true);
        return;
    }
    seed_ = pkt.seed;
    gameType_ = (pkt.gameType == 1) ? 1 : 0;
    localEntityId_ = pkt.entityId;
    spawnX_ = pkt.x;
    spawnFeetY_ = pkt.y;
    spawnZ_ = pkt.z;
    chunkCacheWidth_ = 16;
    adventureFlags_ = 0;
    gotOwnServerPosition_ = false;
    localInit_ = false;
    lastSentItemId_ = -2;
    lastSentItemAux_ = -2;
    lastSentSlot_ = -2;
    lastArmorHash_ = -1;
    chunkRequestsStarted_ = false;
    requestCount_ = requestNext_ = requestInFlight_ = 0;
    chunksLoaded_ = 0;
    chunkUpdatesApplied_ = false;
    memset(chunkLoaded_, 0, sizeof(chunkLoaded_));
    memset(dirtySectionMask_, 0, sizeof(dirtySectionMask_));
    container_ = ContainerState();
    levelReadyForEntities_ = false;
    sessionLost_ = false;
    pendingDisconnect_ = false;
    state_ = SESSION_GENERATING;
    stateStartMs_ = Network::nowMs();
    startPending_ = true;
    setStatus("Generating terrain...");
}

void Client::arrangeChunkOrder()
{
    struct Entry { int x, z, d2; };
    Entry entries[256];
    int n = 0;
    int px = 8, pz = 8;
    if (g_level.player)
    {
        px = ((int)std::floor(g_level.player->x)) >> 4;
        pz = ((int)std::floor(g_level.player->z)) >> 4;
    }
    for (int z = 0; z < 16; ++z)
        for (int x = 0; x < 16; ++x)
        {
            Entry e = { x, z, (x - px) * (x - px) + (z - pz) * (z - pz) };
            entries[n++] = e;
        }
    // Simple selection sort; 256 entries is cheap on EE and avoids lambda
    // template bloat.
    for (int i = 0; i < n; ++i)
    {
        int best = i;
        for (int j = i + 1; j < n; ++j)
            if (entries[j].d2 < entries[best].d2) best = j;
        if (best != i) { Entry t = entries[i]; entries[i] = entries[best]; entries[best] = t; }
    }
    for (int i = 0; i < n; ++i)
    {
        requestOrderX_[i] = entries[i].x;
        requestOrderZ_[i] = entries[i].z;
    }
    requestCount_ = n;
}

void Client::onLocalLevelReady()
{
    if (state_ != SESSION_GENERATING) return;
    state_ = SESSION_LOADING_CHUNKS;
    stateStartMs_ = Network::nowMs();
    levelReadyForEntities_ = true;
    std::vector<uint8_t> ready = buildReady(READY_CLIENT_GENERATION);
    sendPacket(ready);
    arrangeChunkOrder();
    requestNext_ = 0;
    requestInFlight_ = 0;
    chunkRequestsStarted_ = true;
    setStatus("Loading terrain...");
    requestMoreChunks();
}

void Client::requestMoreChunks()
{
    if (!chunkRequestsStarted_) return;
    while (requestNext_ < requestCount_ &&
           requestInFlight_ < (int)kChunkRequestWindow)
    {
        int cx = requestOrderX_[requestNext_];
        int cz = requestOrderZ_[requestNext_];
        requestNext_++;
        requestInFlight_++;
        std::vector<uint8_t> req = buildRequestChunk(cx, cz);
        sendPacket(req);
    }
}

void Client::markChunkSectionDirty(int cx, int cz, uint8_t sectionMask)
{
    if ((unsigned int)cx >= WORLD_CHUNKS_X || (unsigned int)cz >= WORLD_CHUNKS_Z)
        return;
    int slot = worldSlotIndex(&g_world, cx, cz);
    if (slot < 0 || slot >= BS_SECTIONS / N_SECTIONS) return;
    dirtySectionMask_[slot] |= sectionMask;
    ChunkMesh* mesh = &g_world.chunks[slot];
    for (int set = 0; set < N_SECTIONS; ++set)
        if (sectionMask & (1u << set))
            mesh->sec[set].dirty = true;
}

void Client::applyChunkPayload(int cx, int cz, const uint8_t* data, std::size_t len)
{
    if (!data || len == 0) return;
    if (!worldChunkReady(&g_world, cx, cz)) return;

    Reader r(data, len);
    const int setSize = 16;
    unsigned char col[WORLD_H];
    unsigned char coldata[WORLD_DATA_PAGE];
    uint8_t chunkDirty = 0;

    for (int i = 0; i < 256; ++i)
    {
        if (!r.ok()) break;
        uint8_t updateBits = r.readU8();
        if (!r.ok()) break;
        if (updateBits == 0) continue;

        int colX = i % 16;
        int colZ = i / 16;
        int wx = cx * 16 + colX;
        int wz = cz * 16 + colZ;

        blockColumnGet(&g_world, wx, wz, col);
        worldDataColumnGet(&g_world, wx, wz, coldata);

        for (int set = 0; set < N_SECTIONS; ++set)
        {
            if (!(updateBits & (1u << set))) continue;
            unsigned char blockBuf[16];
            unsigned char dataBuf[8];
            if (!r.readAlignedBytes(blockBuf, setSize)) { r.skipAligned(0); break; }
            if (!r.readAlignedBytes(dataBuf, setSize / 2)) break;
            std::memcpy(col + set * 16, blockBuf, 16);
            std::memcpy(coldata + set * 8, dataBuf, 8);
        }
        if (!r.ok()) break;

        blockColumnPut(&g_world, wx, wz, col);
        worldDataColumnPut(&g_world, wx, wz, coldata);
        chunkDirty |= updateBits;
    }

    if (chunkDirty)
    {
        chunkUpdatesApplied_ = true;
        markChunkSectionDirty(cx, cz, chunkDirty);
    }
}

void Client::handleChunkData(Reader& r)
{
    ChunkDataPacketData pkt;
    if (!parseChunkData(r, pkt)) return;
    if (pkt.x < 0 || pkt.x >= 16 || pkt.z < 0 || pkt.z >= 16) return;
    applyChunkPayload(pkt.x, pkt.z, pkt.data, pkt.len);
    int idx = pkt.x * 16 + pkt.z;
    if (!chunkLoaded_[idx])
    {
        chunkLoaded_[idx] = true;
        chunksLoaded_++;
        if (requestInFlight_ > 0) requestInFlight_--;
        if (chunksLoaded_ < 256)
        {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "Loading terrain... %d%%",
                          chunksLoaded_ * 100 / 256);
            setStatus(buf);
            requestMoreChunks();
        }
        else
        {
            setStatus("Finishing terrain...");
        }
    }
}

void Client::onOnlineWorldReady()
{
    if (state_ != SESSION_LOADING_CHUNKS && state_ != SESSION_GENERATING) return;

    if (chunkUpdatesApplied_)
    {
        worldInitLight(&g_world);
        for (int slot = 0; slot < WORLD_CHUNKS_X * WORLD_CHUNKS_Z; ++slot)
        {
            uint32_t mask = dirtySectionMask_[slot];
            if (!mask) continue;
            for (int set = 0; set < N_SECTIONS; ++set)
                if (mask & (1u << set))
                    g_world.chunks[slot].sec[set].dirty = true;
        }
    }
    g_world.lightReady = true;

    std::vector<uint8_t> ready = buildReady(READY_REQUESTED_CHUNKS);
    sendPacket(ready);
    state_ = SESSION_PLAYING;
    levelReadyForEntities_ = true;
    localInit_ = false;
    lastSentItemId_ = -2;
    lastSentItemAux_ = -2;
    lastSentSlot_ = -2;
    lastArmorHash_ = -1;
    setStatus("Playing");
}

void Client::applyLocalHealth(int newHealth, bool playHurt)
{
    LocalPlayer* p = g_level.player;
    if (!p) return;
    if (newHealth < 0) newHealth = 0;
    if (newHealth > p->getMaxHealth()) newHealth = p->getMaxHealth();
    if (newHealth == p->health) return;
    if (newHealth > p->health)
    {
        p->health = newHealth;
        return;
    }
    int dmg = p->health - newHealth;
    p->lastHurt = dmg;
    p->lastHealth = p->health;
    p->health = newHealth;
    p->invulnerableTime = p->invulnerableDuration;
    p->hurtTime = p->hurtDuration = 10;
    p->hurtDir = 0.0f;
    if (playHurt)
        g_level.playSound(p, "random.hurt", 0.5f, 1.0f);
}

void Client::setLocalPlayerPosition(float x, float feetY, float z, float yaw, float pitch)
{
    LocalPlayer* p = g_level.player;
    if (!p) return;
    p->x = x;
    p->y = feetY + PLAYER_EYE;
    p->z = z;
    p->yRot = p->yRotO = yaw;
    p->xRot = p->xRotO = pitch;
    p->xd = p->yd = p->zd = 0.0f;
    p->fallDistance = 0.0f;
    p->ySlideOffset = 0.0f;
    p->onGround = true;
    p->setPos(p->x, p->y, p->z);
    p->xo = p->xOld = p->x;
    p->yo = p->yOld = p->y;
    p->zo = p->zOld = p->z;
    if (p->level) p->level->relinkIfMoved(p);
}

void Client::applyEntityDataListToEntity(Entity* e, const EntityDataList& data)
{
    if (!e) return;
    for (std::size_t i = 0; i < data.size(); ++i)
    {
        const EntityDataValue& v = data[i];
        if (v.id == 0)
        {
            int flags = v.i;
            e->onFire = (flags & (1 << 0)) ? 20 : 0;
            e->sneaking = (flags & (1 << 1)) != 0;
        }
        else if (v.id == 16)
        {
            int tid = e->getEntityTypeId();
            if (tid == EntityTypes::IdSheep)
            {
                Sheep* s = (Sheep*)e;
                s->setColor(v.i & 0x0F);
                if (s->isSheared() != ((v.i & 0x10) != 0))
                    s->setSheared((v.i & 0x10) != 0);
            }
            else if (tid == EntityTypes::IdCreeper)
            {
                Creeper* c = (Creeper*)e;
                c->setSwellDir(v.i);
            }
        }
    }
}

void Client::applyEntityData(int entityId, const EntityDataList& data)
{
    if (entityId == 0) return;
    if (entityId == localEntityId_ && g_level.player == g_level.getEntity(entityId))
    {
        // Local player flags are predicted locally; ignore echoed server flags.
        return;
    }
    Entity* e = g_level.getEntity(entityId);
    if (e && e != g_level.player) applyEntityDataListToEntity(e, data);
}

int Client::mapInventorySlotToWire(int localSlot) const
{
    if (!g_level.player || !g_level.player->inventory) return -1;
    int first = g_level.player->inventory->firstGridSlot(); // 8 locally
    int n = g_level.player->inventory->getContainerSize();
    if (localSlot < first || localSlot >= n) return -1;
    // Wire inventory has 9 selection slots so storage begins at 9, not 8.
    return localSlot + 1;
}

int Client::mapWireSlotToLocal(int wireSlot) const
{
    if (!g_level.player || !g_level.player->inventory) return -1;
    if (wireSlot < 9) return -1;
    int local = wireSlot - 1;
    int first = g_level.player->inventory->firstGridSlot();
    int n = g_level.player->inventory->getContainerSize();
    if (local < first || local >= n) return -1;
    return local;
}

void Client::applyServerInventory(const SendInventoryPacketData& pkt)
{
    LocalPlayer* p = g_level.player;
    if (!p || !p->inventory) return;
    Inventory* inv = p->inventory;
    int first = inv->firstGridSlot();
    int grid = inv->gridSize();

    inv->clearInventory();
    for (int i = 0; i < inv->numLinkedSlots; ++i) inv->linkSlot(i, -1, false);

    int n = (int)pkt.items.size();
    int count = pkt.numItems;
    if (count < 0) count = 0;
    if (count > grid) count = grid;
    if (n < count) count = n;
    for (int i = 0; i < count; ++i)
    {
        const ItemInstance& it = pkt.items[i];
        if (it.isNull()) inv->setItem(first + i, 0);
        else {
            ItemInstance copy(it);
            inv->setItem(first + i, &copy);
        }
    }
    // Armor follows the inventory items in the packet.
    for (int i = 0; i < 4; ++i)
    {
        int idx = pkt.numItems + i;
        if (idx >= 0 && idx < n)
        {
            const ItemInstance& it = pkt.items[idx];
            if (it.isNull()) p->setArmor(i, 0);
            else { ItemInstance copy(it); p->setArmor(i, &copy); }
        }
    }
    // Linked selection slots (wire storage indices 9..44).
    int links = (int)pkt.linkedSlots.size();
    if (links > inv->numLinkedSlots) links = inv->numLinkedSlots;
    for (int i = 0; i < links; ++i)
    {
        int w = pkt.linkedSlots[i];
        int local = (w >= 0) ? mapWireSlotToLocal(w) : -1;
        inv->linkSlot(i, local, false);
    }
    if (inv->selected < 0 || inv->selected >= inv->numLinkedSlots) inv->selected = 0;
    lastSentItemId_ = -2;
    lastArmorHash_ = -1;
}

int Client::armorHash() const
{
    LocalPlayer* p = g_level.player;
    if (!p) return 0;
    int h = 17;
    for (int i = 0; i < Player::NUM_ARMOR; ++i)
    {
        const ItemInstance* it = p->getArmor(i);
        h = h * 31 + (it ? it->id * 3 + it->data : 0);
    }
    return h;
}

int Client::networkContainerData(int id) const
{
    if (id < 0 || id >= 8) return 0;
    return container_.data[id];
}

ItemInstance* Client::networkContainerItem(int i)
{
    if (i < 0 || i >= (int)container_.items.size()) return 0;
    return &container_.items[i];
}

void Client::networkContainerSetLocalItem(int i, const ItemInstance* item)
{
    if (i < 0) return;
    if (i >= (int)container_.items.size()) container_.items.resize((std::size_t)i + 1);
    if (!item || item->isNull()) container_.items[i].setNull();
    else container_.items[i] = *item;
}

void Client::networkContainerCloseRequest()
{
    if (!container_.open) return;
    uint8_t id = container_.containerId;
    std::vector<uint8_t> pkt = buildContainerClose(id);
    sendPacket(pkt);
    container_.open = false;
}

void Client::sendContainerClose(uint8_t containerId)
{
    std::vector<uint8_t> pkt = buildContainerClose(containerId);
    sendPacket(pkt);
    if (container_.open && container_.containerId == containerId)
        container_.open = false;
}

void Client::sendContainerSetSlot(uint8_t containerId, int slot, const ItemInstance& item)
{
    if (slot < 0 || slot > 32767) return;
    std::vector<uint8_t> pkt = buildContainerSetSlot(containerId, (int16_t)slot, item);
    sendPacket(pkt);
}

void Client::sendContainerAck(uint8_t containerId, int16_t uid, bool accepted)
{
    std::vector<uint8_t> pkt = buildContainerAck(containerId, uid, accepted);
    sendPacket(pkt);
}

void Client::sendHealthDamage(int damage)
{
    if (!isPlaying() || damage <= 0) return;
    std::vector<uint8_t> pkt = buildSetHealthModify(-64 + damage);
    sendPacket(pkt);
}

void Client::sendSetEntityDataFlag(uint8_t id, int8_t value)
{
    if (!isPlaying()) return;
    std::vector<uint8_t> pkt = buildSetEntityDataFlag(localEntityId_, id, value);
    sendPacket(pkt);
}

void Client::setSneakingFlag(bool sneaking)
{
    if (!isPlaying()) return;
    if (sneaking == sneakingLast_) return;
    sneakingLast_ = sneaking;
    // MCPE 0.6.1's original server does not hand-parse this packet, but keep
    // the hook for compatible servers.
    (void)sneaking;
}

void Client::setUsingItemFlag(bool usingItem)
{
    (void)usingItem;
}

void Client::sendWantCreate(int itemId, int count, int aux)
{
    if (!isPlaying()) return;
    std::vector<uint8_t> pkt = buildWantCreateItem(localEntityId_, itemId, count, aux);
    sendPacket(pkt);
}

void Client::sendRemoveBlock(int x, int y, int z)
{
    if (!isPlaying()) return;
    std::vector<uint8_t> pkt = buildRemoveBlock(localEntityId_, x, y, z);
    sendPacket(pkt);
}

void Client::sendPlaceBlock(int x, int y, int z, int face, int blockId, int blockData)
{
    if (!isPlaying()) return;
    std::vector<uint8_t> pkt = buildPlaceBlock(localEntityId_, x, y, z, face, blockId, blockData);
    sendPacket(pkt);
}

static void playerBoundingBoxFloats(const LocalPlayer* p,
                                    float& x0, float& y0, float& z0,
                                    float& x1, float& y1, float& z1)
{
    if (!p) { x0 = y0 = z0 = x1 = y1 = z1 = 0.0f; return; }
    x0 = p->bb.x0; y0 = p->bb.y0; z0 = p->bb.z0;
    x1 = p->bb.x1; y1 = p->bb.y1; z1 = p->bb.z1;
}

void Client::sendUseItemOnBlock(int x, int y, int z, int face,
                                float clickX, float clickY, float clickZ,
                                const ItemInstance* item)
{
    if (!isPlaying()) return;
    LocalPlayer* p = g_level.player;
    if (!p) return;
    float x0, y0, z0, x1, y1, z1;
    playerBoundingBoxFloats(p, x0, y0, z0, x1, y1, z1);
    int itemId = item ? item->id : 0;
    int itemData = item ? item->data : 0;
    std::vector<uint8_t> pkt = buildUseItem(x, y, z, face, itemId, itemData,
                                            p->entityId, clickX, clickY, clickZ,
                                            p->x, p->y, p->z,
                                            x0, y0, z0, x1, y1, z1);
    sendPacket(pkt);
}

void Client::sendUseItemNoTarget(const ItemInstance* item,
                                 float aimX, float aimY, float aimZ)
{
    if (!isPlaying()) return;
    LocalPlayer* p = g_level.player;
    if (!p) return;
    float x0, y0, z0, x1, y1, z1;
    playerBoundingBoxFloats(p, x0, y0, z0, x1, y1, z1);
    int itemId = item ? item->id : 0;
    int itemData = item ? item->data : 0;
    std::vector<uint8_t> pkt = buildUseItemNoTarget(itemId, itemData, p->entityId,
                                                     aimX, aimY, aimZ,
                                                     p->x, p->y, p->z,
                                                     x0, y0, z0, x1, y1, z1);
    sendPacket(pkt);
}

void Client::sendInteract(int action, int targetId)
{
    if (!isPlaying()) return;
    std::vector<uint8_t> pkt = buildInteract((int8_t)action, localEntityId_, targetId);
    sendPacket(pkt);
}

void Client::sendDropItem(const ItemInstance& item)
{
    if (!isPlaying()) return;
    std::vector<uint8_t> pkt = buildDropItem(localEntityId_, item);
    sendPacket(pkt);
}

void Client::sendSwing()
{
    if (!isPlaying()) return;
    std::vector<uint8_t> pkt = buildAnimate(1, localEntityId_);
    sendPacket(pkt);
}

void Client::sendChat(const char* message)
{
    if (!isPlaying() || !message || !*message) return;
    char clean[128];
    std::size_t n = 0;
    for (const char* p = message; *p && n < sizeof(clean) - 1; ++p)
    {
        char c = *p;
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        if ((unsigned char)c < 0x20) continue;
        clean[n++] = c;
    }
    clean[n] = '\0';
    if (!clean[0]) return;
    std::vector<uint8_t> pkt = buildMessage(clean);
    sendPacket(pkt);
}

void Client::sendSignUpdate(int x, int y, int z, const std::string lines[4])
{
    if (!isPlaying()) return;
    std::vector<uint8_t> pkt = buildSignUpdate(x, y, z, lines);
    sendPacket(pkt);
}

void Client::sendRespawn()
{
    if (!isPlaying()) return;
    LocalPlayer* p = g_level.player;
    if (!p) return;
    std::vector<uint8_t> pkt = buildRespawn(p->entityId, p->x,
                                            p->y - p->heightOffset, p->z);
    sendPacket(pkt);
}

void Client::sendPlayerAction(int action)
{
    if (!isPlaying()) return;
    LocalPlayer* p = g_level.player;
    if (!p) return;
    std::vector<uint8_t> pkt = buildPlayerAction(action, 0, 0, 0, 0, p->entityId);
    sendPacket(pkt);
}

void Client::tickLocalPlayer()
{
    if (!isPlaying()) return;
    LocalPlayer* p = g_level.player;
    if (!p || !p->inventory) return;

    float yaw = p->yRot;
    float pitch = p->xRot;
    float feetY = p->y - p->heightOffset;
    if (!localInit_ ||
        std::fabs(p->x - lastSentX_) > 0.1f ||
        std::fabs(p->y - lastSentY_) > 0.01f ||
        std::fabs(p->z - lastSentZ_) > 0.1f ||
        std::fabs(yaw - lastSentYaw_) > 1.0f ||
        std::fabs(pitch - lastSentPitch_) > 1.0f)
    {
        std::vector<uint8_t> pkt = buildMovePlayer(p->entityId, p->x, feetY, p->z, yaw, pitch);
        sendPacket(pkt);
        lastSentX_ = p->x;
        lastSentY_ = p->y;
        lastSentZ_ = p->z;
        lastSentYaw_ = yaw;
        lastSentPitch_ = pitch;
    }

    ItemInstance* sel = p->inventory->getSelected();
    int id = (sel && !sel->isNull()) ? sel->id : 0;
    int aux = (sel && !sel->isNull()) ? sel->data : 0;
    int selected = p->inventory->selected;
    if (!localInit_ || id != lastSentItemId_ || aux != lastSentItemAux_ ||
        selected != lastSentSlot_)
    {
        int wireSlot = 255;
        if (id != 0)
        {
            int first = p->inventory->firstGridSlot();
            int n = p->inventory->getContainerSize();
            int local = -1;
            for (int s = first; s < n; ++s)
            {
                ItemInstance* it = p->inventory->getItem(s);
                if (it && !it->isNull() && it->id == id && it->data == aux)
                {
                    local = s; break;
                }
            }
            if (local >= 0)
            {
                int mapped = mapInventorySlotToWire(local);
                if (mapped >= 0 && mapped <= 255) wireSlot = mapped;
            }
        }
        std::vector<uint8_t> pkt = buildPlayerEquipment(p->entityId, id, aux,
                                                        selected, wireSlot);
        sendPacket(pkt);
        lastSentItemId_ = id;
        lastSentItemAux_ = aux;
        lastSentSlot_ = selected;
    }

    int ah = armorHash();
    if (!localInit_ || ah != lastArmorHash_)
    {
        std::vector<uint8_t> pkt = buildPlayerArmorEquipment(p->entityId, p->armor);
        sendPacket(pkt);
        lastArmorHash_ = ah;
    }

    localInit_ = true;
}

void Client::applyRemoteBlock(int x, int y, int z, int blockId, int blockData)
{
    if (y < 0 || y >= WORLD_H) return;
    int cx = x >> 4, cz = z >> 4;
    if (!worldChunkReady(&g_world, cx, cz)) return;
    int id = blockId & 0xFF;
    if (id < 0 || id >= 256) return;
    worldSetBlockAndData(&g_world, x, y, z, (unsigned char)id,
                         (unsigned char)(blockData & 0x0F));
    worldUpdateLights(&g_world);
    worldRebuildAroundNow(&g_world, x, y, z);
}

void Client::handlePacket(const std::vector<uint8_t>& msg)
{
    if (msg.empty()) return;
    Reader r(msg.data(), msg.size());
    uint8_t pid = r.readU8();
    if (!r.ok()) return;

    switch (pid)
    {
        case ID_LOGIN_STATUS:
            handleLoginStatus(r);
            break;

        case ID_START_GAME:
            if (state_ == SESSION_AUTHENTICATING || state_ == SESSION_STARTING)
                handleStartGame(r);
            break;

        case ID_READY:
            // Server never sends Ready to clients in 0.6.1.
            break;

        case ID_MESSAGE:
        {
            MessagePacketData pkt;
            if (parseMessage(r, pkt)) hudChatMessage(pkt.message.c_str());
            break;
        }
        case ID_CHAT:
        {
            ChatPacketData pkt;
            if (parseChat(r, pkt)) hudChatMessage(pkt.message.c_str());
            break;
        }
        case ID_SET_TIME:
        {
            SetTimePacketData pkt;
            if (parseSetTime(r, pkt))
            {
                g_world.dayTime = (long)pkt.time;
                worldUpdateSkyDarken(&g_world);
            }
            break;
        }
        case ID_ADVENTURE_SETTINGS:
        {
            AdventureSettingsPacketData pkt;
            if (parseAdventureSettings(r, pkt)) adventureFlags_ = pkt.flags;
            break;
        }
        case ID_CHUNK_DATA:
            if (state_ == SESSION_LOADING_CHUNKS || state_ == SESSION_PLAYING)
                handleChunkData(r);
            break;

        case ID_ADD_PLAYER:
        {
            if (!levelReadyForEntities_) break;
            AddPlayerPacketData pkt;
            if (!parseAddPlayer(r, pkt)) break;
            if (pkt.entityId == localEntityId_) break;
            Entity* existing = g_level.getEntity(pkt.entityId);
            if (existing && existing != g_level.player)
            {
                // Refresh existing remote player's identity/transform.
                if (existing->isPlayer())
                {
                    RemotePlayer* rp = (RemotePlayer*)existing;
                    rp->ownerGuid = pkt.ownerGuid;
                    std::snprintf(rp->name, sizeof(rp->name), "%s", pkt.name.c_str());
                    rp->applyNetworkTransform(pkt.x, pkt.y, pkt.z, pkt.yRot, pkt.xRot, true);
                    rp->setCarriedItem((short)pkt.carriedItemId, (short)pkt.carriedItemAux);
                    applyEntityDataListToEntity(rp, pkt.entityData);
                }
                break;
            }
            if (!Entity::hasFreeSlot() && Entity::freeSlots() <= 0) break;
            RemotePlayer* rp = new RemotePlayer(&g_level);
            rp->entityId = pkt.entityId;
            rp->ownerGuid = pkt.ownerGuid;
            std::snprintf(rp->name, sizeof(rp->name), "%s", pkt.name.c_str());
            rp->health = rp->getMaxHealth();
            rp->setCarriedItem((short)pkt.carriedItemId, (short)pkt.carriedItemAux);
            rp->applyNetworkTransform(pkt.x, pkt.y, pkt.z, pkt.yRot, pkt.xRot, true);
            applyEntityDataListToEntity(rp, pkt.entityData);
            g_level.addEntity(rp);
            if (pkt.name[0])
            {
                char line[96];
                std::snprintf(line, sizeof(line), "%s joined the game", pkt.name.c_str());
                hudChatMessage(line);
            }
            break;
        }
        case ID_REMOVE_PLAYER:
        {
            if (!levelReadyForEntities_) break;
            RemovePlayerPacketData pkt;
            if (!parseRemovePlayer(r, pkt)) break;
            Entity* e = g_level.getEntity(pkt.entityId);
            if (e && e != g_level.player && e->isPlayer()) e->remove();
            break;
        }
        case ID_ADD_MOB:
        {
            if (!levelReadyForEntities_) break;
            AddMobPacketData pkt;
            if (!parseAddMob(r, pkt)) break;
            if (pkt.type <= 0 || g_level.getEntity(pkt.entityId)) break;
            if (Entity::freeSlots() <= 0) break;
            Mob* mob = MobFactory::createMob(pkt.type, &g_level, 0);
            if (!mob) break;
            mob->entityId = pkt.entityId;
            mob->moveTo(pkt.x, pkt.y, pkt.z, pkt.yRot, pkt.xRot);
            applyEntityDataListToEntity(mob, pkt.entityData);
            g_level.addEntity(mob);
            break;
        }
        case ID_ADD_ENTITY:
        {
            if (!levelReadyForEntities_) break;
            AddEntityPacketData pkt;
            if (!parseAddEntity(r, pkt)) break;
            if (g_level.getEntity(pkt.entityId)) break;
            if (Entity::freeSlots() <= 0) break;
            Entity* e = EntityFactory::createEntity(pkt.type, &g_level);
            if (!e) break;
            e->entityId = pkt.entityId;
            e->setPos(pkt.x, pkt.y, pkt.z);
            e->xOld = e->xo = e->x;
            e->yOld = e->yo = e->y;
            e->zOld = e->zo = e->z;
            if (pkt.type == EntityTypes::IdFallingTile && e->getEntityTypeId() == EntityTypes::IdFallingTile)
            {
                int data = -pkt.data;
                FallingTile* ft = (FallingTile*)e;
                ft->tile = data & 0xFF;
                ft->data = data >> 16;
            }
            if (pkt.hasMotion) e->lerpMotion(pkt.xd, pkt.yd, pkt.zd);
            g_level.addEntity(e);
            break;
        }
        case ID_REMOVE_ENTITY:
        {
            if (!levelReadyForEntities_) break;
            int32_t id = r.readI32();
            if (!r.ok() || id == localEntityId_) break;
            Entity* e = g_level.getEntity(id);
            if (e && e != g_level.player) e->remove();
            break;
        }
        case ID_ADD_ITEM_ENTITY:
        {
            if (!levelReadyForEntities_) break;
            AddItemEntityPacketData pkt;
            if (!parseAddItemEntity(r, pkt)) break;
            if (g_level.getEntity(pkt.id)) break;
            if (Entity::freeSlots() <= 0) break;
            ItemInstance item(pkt.itemId, (short)pkt.itemCount, pkt.auxValue);
            ItemEntity* e = new ItemEntity(&g_level, pkt.x, pkt.y, pkt.z, item);
            e->entityId = pkt.id;
            e->xd = pkt.xa; e->yd = pkt.ya; e->zd = pkt.za;
            g_level.addEntity(e);
            break;
        }
        case ID_TAKE_ITEM_ENTITY:
        {
            if (!levelReadyForEntities_) break;
            TakeItemEntityPacketData pkt;
            if (!parseTakeItemEntity(r, pkt)) break;
            Entity* item = g_level.getEntity(pkt.itemId);
            if (item && item->isItemEntity())
            {
                if (pkt.playerId == localEntityId_ && g_level.player)
                {
                    ItemInstance it = ((ItemEntity*)item)->item;
                    if (!it.isNull() && !g_level.player->inventory->isCreative())
                    {
                        ItemInstance copy(it);
                        if (!g_level.player->inventory->add(copy)) {
                            if (!copy.isNull())
                                g_level.player->drop(new ItemInstance(copy), false);
                        }
                        lastSentItemId_ = -2;
                    }
                }
                g_level.playSound(item, "random.pop", 0.2f, 2.0f);
                item->remove();
            }
            break;
        }
        case ID_TAKE_ITEM:
        {
            TakeItemPacketData pkt;
            if (!parseTakeItem(r, pkt)) break;
            LocalPlayer* p = g_level.player;
            if (!p) break;
            ItemInstance item((short)pkt.itemId, (short)pkt.count, (short)pkt.auxValue);
            if (!item.isNull())
            {
                if (!p->inventory->add(item))
                {
                    ItemInstance overflow(item);
                    p->drop(new ItemInstance(overflow), false);
                }
            }
            lastSentItemId_ = -2;
            break;
        }
        case ID_REMOVE_ITEM:
        {
            TakeItemPacketData pkt;
            if (!parseTakeItem(r, pkt)) break;
            LocalPlayer* p = g_level.player;
            if (!p) break;
            ItemInstance item((short)pkt.itemId, (short)pkt.count, (short)pkt.auxValue);
            p->inventory->removeResource(item);
            lastSentItemId_ = -2;
            break;
        }
        case ID_ADD_PAINTING:
        {
            if (!levelReadyForEntities_) break;
            AddPaintingPacketData pkt;
            if (!parseAddPainting(r, pkt)) break;
            if (g_level.getEntity(pkt.entityId)) break;
            if (Entity::freeSlots() <= 0) break;
            Painting* e = new Painting(&g_level, pkt.xTile, pkt.yTile, pkt.zTile,
                                       pkt.dir, pkt.motive.c_str());
            e->entityId = pkt.entityId;
            g_level.addEntity(e);
            break;
        }
        case ID_MOVE_PLAYER:
        {
            if (!levelReadyForEntities_) break;
            MovePlayerPacketData pkt;
            if (!parseMovePlayer(r, pkt)) break;
            if (pkt.entityId == localEntityId_)
            {
                if (!gotOwnServerPosition_)
                {
                    gotOwnServerPosition_ = true;
                    setLocalPlayerPosition(pkt.x, pkt.y, pkt.z, pkt.yRot, pkt.xRot);
                }
                break;
            }
            Entity* e = g_level.getEntity(pkt.entityId);
            if (e && e->isPlayer() && e != g_level.player)
            {
                RemotePlayer* rp = (RemotePlayer*)e;
                rp->applyNetworkTransform(pkt.x, pkt.y, pkt.z, pkt.yRot, pkt.xRot, false);
            }
            break;
        }
        case ID_MOVE_ENTITY:
        case ID_MOVE_ENTITY_POSROT:
        {
            if (!levelReadyForEntities_) break;
            MoveEntityPacketData pkt;
            if (!parseMoveEntity(r, pkt, true)) break;
            Entity* e = g_level.getEntity(pkt.entityId);
            if (e && e != g_level.player)
                e->lerpTo(pkt.x, pkt.y, pkt.z,
                          pkt.hasRot ? pkt.yRot : e->yRot,
                          pkt.hasRot ? pkt.xRot : e->xRot, 3);
            break;
        }
        case ID_UPDATE_BLOCK:
        {
            UpdateBlockPacketData pkt;
            if (!parseUpdateBlock(r, pkt)) break;
            applyRemoteBlock(pkt.x, (int)pkt.y, pkt.z, pkt.blockId, pkt.blockData);
            break;
        }
        case ID_EXPLODE:
        {
            ExplodePacketData pkt;
            if (!parseExplode(r, pkt)) break;
            g_level.playSound(pkt.x, pkt.y, pkt.z, "random.explode", 4.0f, 0.7f);
            particlesExplosion(&g_world, pkt.x, pkt.y, pkt.z);
            for (std::size_t i = 0; i < pkt.tiles.size(); ++i)
            {
                const ExplodePacketData::Tile& t = pkt.tiles[i];
                if (t.y < 0 || t.y >= WORLD_H) continue;
                if (!worldChunkReady(&g_world, t.x >> 4, t.z >> 4)) continue;
                worldSetBlockAndData(&g_world, t.x, t.y, t.z, BLOCK_AIR, 0);
            }
            if (!pkt.tiles.empty())
            {
                int bx0 = pkt.tiles[0].x, bx1 = bx0, bz0 = pkt.tiles[0].z, bz1 = bz0;
                for (std::size_t i = 1; i < pkt.tiles.size(); ++i)
                {
                    int x = pkt.tiles[i].x, z = pkt.tiles[i].z;
                    if (x < bx0) bx0 = x;
                    if (x > bx1) bx1 = x;
                    if (z < bz0) bz0 = z;
                    if (z > bz1) bz1 = z;
                }
                worldUpdateLights(&g_world);
                worldRebuildRegionNow(&g_world, bx0 - 1, 0, bz0 - 1, bx1 + 1, WORLD_H - 1, bz1 + 1);
            }
            break;
        }
        case ID_LEVEL_EVENT:
        {
            LevelEventPacketData pkt;
            if (!parseLevelEvent(r, pkt)) break;
            switch (pkt.eventId)
            {
                case 1000: g_level.playSound(pkt.x + 0.5f, pkt.y + 0.5f, pkt.z + 0.5f,
                                             "random.click", 0.5f, 1.0f); break;
                case 1002: g_level.playSound(pkt.x + 0.5f, pkt.y + 0.5f, pkt.z + 0.5f,
                                             "random.bow", 0.5f, 1.0f); break;
                case 1003: g_level.playSound(pkt.x + 0.5f, pkt.y + 0.5f, pkt.z + 0.5f,
                                             "random.door_open", 0.5f, 1.0f); break;
                case 1004: g_level.playSound(pkt.x + 0.5f, pkt.y + 0.5f, pkt.z + 0.5f,
                                             "random.fizz", 0.5f, 1.0f); break;
                case 2001:
                {
                    int id = pkt.data & 0xFF;
                    if (id >= 0 && id < 256)
                        particlesDestroyBlock(&g_world, pkt.x, pkt.y, pkt.z,
                                              (unsigned char)id, 0);
                    break;
                }
                default: break;
            }
            break;
        }
        case ID_TILE_EVENT:
        {
            TileEventPacketData pkt;
            (void)parseTileEvent(r, pkt);
            break;
        }
        case ID_ENTITY_EVENT:
        {
            EntityEventPacketData pkt;
            if (!parseEntityEvent(r, pkt)) break;
            Entity* e = g_level.getEntity(pkt.entityId);
            if (!e) break;
            if (pkt.eventId == 2)
            {
                if (e->isMob()) ((Mob*)e)->animateHurt();
            }
            else if (pkt.eventId == 3)
            {
                if (e != g_level.player && e->isMob())
                {
                    Mob* m = (Mob*)e;
                    if (m->deathTime <= 0) m->deathTime = 1;
                }
            }
            e->handleEntityEvent((char)pkt.eventId);
            break;
        }
        case ID_PLAYER_EQUIPMENT:
        {
            PlayerEquipmentPacketData pkt;
            if (!parsePlayerEquipment(r, pkt)) break;
            if (pkt.entityId == localEntityId_) break;
            Entity* e = g_level.getEntity(pkt.entityId);
            if (e && e->isPlayer() && e != g_level.player)
            {
                RemotePlayer* rp = (RemotePlayer*)e;
                rp->setCarriedItem((short)pkt.itemId, (short)pkt.itemAuxValue);
            }
            break;
        }
        case ID_PLAYER_ARMOR:
        {
            PlayerArmorEquipmentPacketData pkt;
            if (!parsePlayerArmorEquipment(r, pkt)) break;
            if (pkt.entityId == localEntityId_) break;
            Entity* e = g_level.getEntity(pkt.entityId);
            if (e && e->isPlayer() && e != g_level.player)
            {
                Player* pl = (Player*)e;
                int8_t vals[4] = { pkt.head, pkt.torso, pkt.legs, pkt.feet };
                for (int i = 0; i < 4; ++i)
                {
                    if (vals[i] < 0) pl->setArmor(i, 0);
                    else
                    {
                        ItemInstance it((short)(256 + (int)(uint8_t)vals[i]), 1, 0);
                        pl->setArmor(i, &it);
                    }
                }
            }
            break;
        }
        case ID_INTERACT:
        {
            InteractPacketData pkt;
            if (!parseInteract(r, pkt)) break;
            Entity* src = g_level.getEntity(pkt.sourceId);
            Entity* tgt = g_level.getEntity(pkt.targetId);
            if (src && src->isPlayer() && src != g_level.player)
                ((Player*)src)->swing();
            if (tgt && tgt->isMob() && tgt != g_level.player)
            {
                if (pkt.action == 2) ((Mob*)tgt)->animateHurt();
            }
            break;
        }
        case ID_ANIMATE:
        {
            AnimatePacketData pkt;
            if (!parseAnimate(r, pkt)) break;
            if (pkt.entityId == localEntityId_) break;
            Entity* e = g_level.getEntity(pkt.entityId);
            if (e && e->isPlayer() && e != g_level.player)
            {
                if (pkt.action == 1) ((Player*)e)->swing();
            }
            break;
        }
        case ID_SET_ENTITY_DATA:
        {
            SetEntityDataPacketData pkt;
            if (!parseSetEntityData(r, pkt)) break;
            applyEntityData(pkt.id, pkt.entityData);
            break;
        }
        case ID_SET_ENTITY_MOTION:
        {
            SetEntityMotionPacketData pkt;
            if (!parseSetEntityMotion(r, pkt)) break;
            if (pkt.id == localEntityId_) break;
            Entity* e = g_level.getEntity(pkt.id);
            if (e && e != g_level.player) e->lerpMotion(pkt.xd, pkt.yd, pkt.zd);
            break;
        }
        case ID_SET_HEALTH:
        {
            SetHealthPacketData pkt;
            if (!parseSetHealth(r, pkt)) break;
            if (pkt.health >= 0) applyLocalHealth((int)pkt.health, true);
            break;
        }
        case ID_SET_SPAWN_POSITION:
        {
            SetSpawnPositionPacketData pkt;
            if (!parseSetSpawnPosition(r, pkt)) break;
            g_level.setSpawnPos(pkt.x, (int)pkt.y, pkt.z);
            if (g_level.player)
                g_level.player->setRespawnPosition(pkt.x, (int)pkt.y, pkt.z);
            break;
        }
        case ID_RESPAWN:
        {
            RespawnPacketData pkt;
            if (!parseRespawn(r, pkt)) break;
            if (pkt.entityId == localEntityId_)
            {
                setLocalPlayerPosition(pkt.x, pkt.y, pkt.z,
                                       g_level.player ? g_level.player->yRot : 0.0f,
                                       g_level.player ? g_level.player->xRot : 0.0f);
            }
            else
            {
                Entity* e = g_level.getEntity(pkt.entityId);
                if (e && e->isPlayer() && e != g_level.player)
                    ((RemotePlayer*)e)->applyNetworkTransform(pkt.x, pkt.y, pkt.z,
                                                             e->yRot, e->xRot, true);
            }
            break;
        }
        case ID_SEND_INVENTORY:
        {
            SendInventoryPacketData pkt;
            if (!parseSendInventory(r, pkt)) break;
            if (pkt.entityId == localEntityId_) applyServerInventory(pkt);
            break;
        }
        case ID_DROP_ITEM:
        {
            // Server->client variant is unused in 0.6.1.
            DropItemPacketData pkt;
            (void)parseDropItem(r, pkt);
            break;
        }
        case ID_CONTAINER_OPEN:
        {
            ContainerOpenPacketData pkt;
            if (!parseContainerOpen(r, pkt)) break;
            container_.open = true;
            container_.containerId = pkt.containerId;
            container_.type = pkt.type;
            container_.size = pkt.size;
            container_.title = pkt.title;
            container_.items.assign((std::size_t)pkt.size, ItemInstance());
            for (int i = 0; i < 8; ++i) container_.data[i] = 0;
            if (pkt.type == CONTAINER_CHEST) chestOpenNetwork();
            else if (pkt.type == CONTAINER_FURNACE) furnaceOpenNetwork();
            break;
        }
        case ID_CONTAINER_CLOSE:
        {
            ContainerClosePacketData pkt;
            if (!parseContainerClose(r, pkt)) break;
            if (container_.open && pkt.containerId == container_.containerId)
            {
                container_.open = false;
                container_.items.clear();
                g_chestOpen = false;
                g_furnaceOpen = false;
            }
            break;
        }
        case ID_CONTAINER_SET_CONTENT:
        {
            ContainerSetContentPacketData pkt;
            if (!parseContainerSetContent(r, pkt)) break;
            if (pkt.containerId == 0)
            {
                LocalPlayer* p = g_level.player;
                if (p && p->inventory)
                {
                    int first = p->inventory->firstGridSlot();
                    int grid = p->inventory->gridSize();
                    for (int i = 0; i < (int)pkt.items.size() && i < grid; ++i)
                    {
                        if (pkt.items[i].isNull()) p->inventory->setItem(first + i, 0);
                        else { ItemInstance copy(pkt.items[i]);
                               p->inventory->setItem(first + i, &copy); }
                    }
                    lastSentItemId_ = -2;
                }
            }
            else if (container_.open && pkt.containerId == container_.containerId)
            {
                container_.items = pkt.items;
                if ((int)container_.items.size() > 0 && container_.size == 0)
                    container_.size = (uint8_t)std::min((int)container_.items.size(), 255);
            }
            break;
        }
        case ID_CONTAINER_SET_SLOT:
        {
            ContainerSetSlotPacketData pkt;
            if (!parseContainerSetSlot(r, pkt)) break;
            if (container_.open && pkt.containerId == container_.containerId)
            {
                if (pkt.slot >= 0)
                {
                    if (pkt.slot >= (int)container_.items.size())
                        container_.items.resize((std::size_t)pkt.slot + 1);
                    if (pkt.item.isNull()) container_.items[pkt.slot].setNull();
                    else container_.items[pkt.slot] = pkt.item;
                }
            }
            break;
        }
        case ID_CONTAINER_SET_DATA:
        {
            ContainerSetDataPacketData pkt;
            if (!parseContainerSetData(r, pkt)) break;
            if (container_.open && pkt.containerId == container_.containerId)
            {
                if (pkt.id >= 0 && pkt.id < 8) container_.data[pkt.id] = pkt.value;
            }
            break;
        }
        case ID_CONTAINER_ACK:
        {
            ContainerAckPacketData pkt;
            (void)parseContainerAck(r, pkt);
            break;
        }
        case ID_SIGN_UPDATE:
        {
            SignUpdatePacketData pkt;
            if (!parseSignUpdate(r, pkt)) break;
            TileEntity* te = g_level.getTileEntity(pkt.x, pkt.y, pkt.z);
            if (te && te->type == TE_SIGN)
            {
                SignTileEntity* ste = (SignTileEntity*)te;
                for (int i = 0; i < 4; ++i) ste->messages[i] = pkt.lines[i];
            }
            break;
        }
        default:
            break;
    }
}

} // namespace mcpe

extern "C" void mcpeNetPumpDuringGeneration()
{
    mcpe::Client& c = mcpe::Client::instance();
    if (c.state() == mcpe::SESSION_GENERATING)
        c.pump();
}

