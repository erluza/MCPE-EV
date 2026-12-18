#ifndef MCPSP_NETWORK_MCPE_CLIENT_H
#define MCPSP_NETWORK_MCPE_CLIENT_H

#include "network/mcpe_protocol.h"
#include "network/raknet_client.h"

#include <cstdint>
#include <string>
#include <vector>

class LocalPlayer;
class Entity;

namespace mcpe {

enum SessionState {
    SESSION_IDLE = 0,
    SESSION_CONNECTING,
    SESSION_AUTHENTICATING,
    SESSION_STARTING,
    SESSION_GENERATING,
    SESSION_LOADING_CHUNKS,
    SESSION_PLAYING,
    SESSION_FAILED
};

class Client {
public:
    Client();

    static Client& instance();

    // --- Menu / connection flow -------------------------------------------
    bool beginConnect(const char* host, uint16_t port,
                      const char* displayName, const char* username);
    void cancelConnect();
    // Advances network start-up and the login/start handshake.  Call every
    // frame while the connecting screen is visible.
    void updateConnecting();

    SessionState state() const { return state_; }
    bool isConnectingPhase() const
    {
        return state_ == SESSION_CONNECTING || state_ == SESSION_AUTHENTICATING ||
               state_ == SESSION_STARTING;
    }
    bool hasFailed() const { return state_ == SESSION_FAILED; }
    bool takeStartGameRequest();
    bool takeCancelComplete();

    const char* statusText() const { return status_; }
    const char* errorText() const { return error_; }
    const char* serverDisplayName() const { return displayName_; }
    const char* localUsername() const { return username_; }

    void resetToIdle();

    // --- Session / world metadata -----------------------------------------
    bool isOnlineLevel() const
    {
        return state_ == SESSION_GENERATING || state_ == SESSION_LOADING_CHUNKS ||
               state_ == SESSION_PLAYING;
    }
    bool isPlaying() const { return state_ == SESSION_PLAYING; }
    bool isSessionActive() const { return isOnlineLevel(); }

    int32_t levelSeed() const { return seed_; }
    int32_t gameType() const { return gameType_; }
    int32_t localEntityId() const { return localEntityId_; }
    uint64_t localOwnerGuid() const { return localOwnerGuid_; }
    float spawnX() const { return spawnX_; }
    float spawnFeetY() const { return spawnFeetY_; }
    float spawnZ() const { return spawnZ_; }
    int worldSize() const { return chunkCacheWidth_; }

    // --- World loading ------------------------------------------------------
    // Called once local terrain generation/meshing is ready.  Sends
    // Ready(CLIENT_GENERATION) and starts requesting chunks.
    void onLocalLevelReady();
    void pump();
    int chunksLoadedCount() const { return chunksLoaded_; }
    int chunksTotal() const { return 256; }
    bool chunksAllLoaded() const { return chunksLoaded_ >= 256; }
    // Called by the loading screen once all chunk packets have been applied;
    // sends Ready(REQUESTED_CHUNKS) and enters gameplay.
    void onOnlineWorldReady();

    // --- Gameplay outbound --------------------------------------------------
    void tickLocalPlayer();
    void sendRemoveBlock(int x, int y, int z);
    void sendPlaceBlock(int x, int y, int z, int face, int blockId, int blockData);
    void sendUseItemOnBlock(int x, int y, int z, int face,
                            float clickX, float clickY, float clickZ,
                            const ItemInstance* item);
    void sendUseItemNoTarget(const ItemInstance* item,
                             float aimX, float aimY, float aimZ);
    void sendInteract(int action, int targetId);
    void sendDropItem(const ItemInstance& item);
    void sendSwing();
    void sendChat(const char* message);
    void sendSignUpdate(int x, int y, int z, const std::string lines[4]);
    void sendRespawn();
    void sendContainerClose(uint8_t containerId);
    void sendContainerSetSlot(uint8_t containerId, int slot, const ItemInstance& item);
    void sendContainerAck(uint8_t containerId, int16_t uid, bool accepted);
    void sendPlayerAction(int action);
    void sendHealthDamage(int damage);
    void sendSetEntityDataFlag(uint8_t id, int8_t value);
    void sendWantCreate(int itemId, int count, int aux);
    void setSneakingFlag(bool sneaking);
    void setUsingItemFlag(bool usingItem);

    void disconnect(bool notifyPeer = true, const char* reason = 0);
    void onWorldReleased();

    // Returns true once after an unexpected connection loss while in game.
    bool takeSessionLost(char* reasonOut, int cap);

    // --- Adventure settings / shared state ---------------------------------
    uint32_t adventureFlags() const { return adventureFlags_; }
    bool worldImmutable() const
    {
        return (adventureFlags_ & ADVENTURE_WORLD_IMMUTABLE) != 0;
    }
    bool showNameTags() const
    {
        return (adventureFlags_ & ADVENTURE_SHOW_NAME_TAGS) != 0;
    }

    // --- Network container (chest / furnace UI) ---------------------------
    bool hasNetworkContainer() const { return container_.open; }
    uint8_t networkContainerId() const { return container_.containerId; }
    uint8_t networkContainerType() const { return container_.type; }
    int networkContainerSize() const { return (int)container_.size; }
    const char* networkContainerTitle() const { return container_.title.c_str(); }
    ItemInstance* networkContainerItem(int i);
    void networkContainerSetLocalItem(int i, const ItemInstance* item);
    int networkContainerData(int id) const;
    void networkContainerCloseRequest();

    // --- Entity data application / misc -----------------------------------
    void applyEntityData(int entityId, const EntityDataList& data);
    void applyLocalHealth(int newHealth, bool playHurt = true);
    void setLocalPlayerPosition(float x, float feetY, float z, float yaw, float pitch);

private:
    struct ContainerState {
        bool open;
        uint8_t containerId, type, size;
        std::string title;
        std::vector<ItemInstance> items;
        int16_t data[8];
        ContainerState()
            : open(false), containerId(0), type(0), size(0)
        {
            for (int i = 0; i < 8; ++i) data[i] = 0;
        }
    };

    void sendPacket(std::vector<uint8_t>& packet);
    void setStatus(const char* s);
    void fail(const char* msg, bool disconnectPeer = true);
    void handlePacket(const std::vector<uint8_t>& msg);
    void handleLoginStatus(Reader& r);
    void handleStartGame(Reader& r);
    void handleChunkData(Reader& r);
    void applyChunkPayload(int cx, int cz, const uint8_t* data, std::size_t len);
    void markChunkSectionDirty(int cx, int cz, uint8_t sectionMask);
    void arrangeChunkOrder();
    void requestMoreChunks();
    void pumpInbox();
    void applyRemoteBlock(int x, int y, int z, int blockId, int blockData);
    int  mapInventorySlotToWire(int localSlot) const;
    int  mapWireSlotToLocal(int wireSlot) const;
    void applyServerInventory(const SendInventoryPacketData& pkt);
    void applyEntityDataListToEntity(::Entity* e, const EntityDataList& data);
    void setOwnDataFlag(int8_t value);
    int  armorHash() const;

    // Connection state
    net::RakNetClient rak_;
    SessionState state_;
    bool connectInitDone_;
    char host_[96];
    uint16_t port_;
    char displayName_[64];
    char username_[32];
    char status_[192];
    char error_[192];
    uint64_t stateStartMs_;
    bool startPending_;
    bool cancelComplete_;

    // Session metadata
    int32_t seed_;
    int32_t gameType_;
    int32_t localEntityId_;
    uint64_t localOwnerGuid_;
    float spawnX_, spawnFeetY_, spawnZ_;
    int chunkCacheWidth_;
    uint32_t adventureFlags_;
    bool gotOwnServerPosition_;

    // Chunk loading
    bool chunkRequestsStarted_;
    int requestOrderX_[256];
    int requestOrderZ_[256];
    int requestCount_;
    int requestNext_;
    int requestInFlight_;
    bool chunkLoaded_[256];
    int chunksLoaded_;
    bool chunkUpdatesApplied_;
    uint32_t dirtySectionMask_[256];

    // World readiness for packet handlers
    bool levelReadyForEntities_;

    // Local player sync state
    bool localInit_;
    float lastSentX_, lastSentY_, lastSentZ_, lastSentYaw_, lastSentPitch_;
    int lastSentItemId_, lastSentItemAux_, lastSentSlot_;
    int lastArmorHash_;
    bool sneakingLast_;

    // Container state
    ContainerState container_;

    // Session loss notice
    bool sessionLost_;
    char sessionLostReason_[128];

    // If a server Disconnect/Lost occurs while loading
    bool pendingDisconnect_;
};

} // namespace mcpe

// Global shorthand used across the game modules.
namespace McpeNet {
inline mcpe::Client& client() { return mcpe::Client::instance(); }
}

#endif // MCPSP_NETWORK_MCPE_CLIENT_H
