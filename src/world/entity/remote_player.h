#ifndef MCPSP_WORLD_ENTITY_REMOTE_PLAYER_H
#define MCPSP_WORLD_ENTITY_REMOTE_PLAYER_H

#include "world/entity/player.h"
#include <cstdint>

// Client-side representation of another player in a multiplayer session.
// Movement/orientation comes from the network (AddPlayer/MovePlayer/Respawn);
// the entity does not run local input or server-side AI.
class RemotePlayer : public Player {
public:
    RemotePlayer(Level* level);

    virtual void tick();
    virtual void reset();

    virtual ItemInstance* getCarriedItem();

    // Applies an authoritative network transform.  Feet coordinates match the
    // MCPE 0.6.1 wire convention (x/y/z from MovePlayer/AddPlayer are feet).
    void applyNetworkTransform(float x, float feetY, float z, float yaw, float pitch,
                               bool snap);

    void setCarriedItem(short itemId, short aux);
    void setSneakingFlag(bool v) { sneaking = v; }

    uint64_t ownerGuid;

    bool hasTarget;
    bool initialized;
    float targetX, targetY, targetZ;
    float targetYaw, targetPitch;

private:
    ItemInstance carriedItem;
};

#endif // MCPSP_WORLD_ENTITY_REMOTE_PLAYER_H
