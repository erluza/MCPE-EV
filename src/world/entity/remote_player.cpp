#include "world/entity/remote_player.h"
#include "world/level/level.h"
#include "client/player/player_state.h"
#include "util/mth.h"

#include <cmath>
#include <cstring>

static inline float wrapDeg(float d)
{
    while (d < -180.0f) d += 360.0f;
    while (d >= 180.0f) d -= 360.0f;
    return d;
}

RemotePlayer::RemotePlayer(Level* level)
    : Player(level),
      ownerGuid(0),
      hasTarget(false), initialized(false),
      targetX(0), targetY(0), targetZ(0), targetYaw(0), targetPitch(0)
{
    setSize(PLAYER_W, PLAYER_H);
    heightOffset = PLAYER_EYE;
    entityRendererId = ER_PLAYER_RENDERER;
    makeStepSound = false;
    canRemove = false;
    health = getMaxHealth();
}

void RemotePlayer::reset()
{
    Player::reset();
    hasTarget = false;
    initialized = false;
}

ItemInstance* RemotePlayer::getCarriedItem()
{
    if (carriedItem.isNull()) return 0;
    return &carriedItem;
}

void RemotePlayer::setCarriedItem(short itemId, short aux)
{
    if (itemId == 0 || itemId < 0)
        carriedItem.setNull();
    else
        carriedItem = ItemInstance(itemId, 1, aux);
}

void RemotePlayer::applyNetworkTransform(float nx, float feetY, float nz,
                                         float yaw, float pitch, bool snap)
{
    const float eyeY = feetY + heightOffset;
    if (snap || !initialized)
    {
        initialized = true;
        hasTarget = false;
        x = xo = xOld = nx;
        y = yo = yOld = eyeY;
        z = zo = zOld = nz;
        yRot = yRotO = yaw;
        xRot = xRotO = pitch;
        yBodyRot = yBodyRotO = yaw;
        yHeadRot = yHeadRotO = yaw;
        walkAnimSpeed = walkAnimSpeedO = 0.0f;
        walkAnimPos = walkAnimPosO = 0.0f;
        setPos(x, y, z);
        level->relinkIfMoved(this);
        return;
    }
    targetX = nx;
    targetY = eyeY;
    targetZ = nz;
    targetYaw = yaw;
    targetPitch = pitch;
    hasTarget = true;
}

void RemotePlayer::tick()
{
    xOld = x; yOld = y; zOld = z;
    xo = x; yo = y; zo = z;
    yRotO = yRot; xRotO = xRot;
    yBodyRotO = yBodyRot;
    yHeadRotO = yHeadRot;

    updateAttackAnim();
    if (hurtTime > 0) hurtTime--;
    if (invulnerableTime > 0) invulnerableTime--;
    if (tickCount < 1000000) tickCount++;

    if (hasTarget)
    {
        float dx = targetX - x;
        float dy = targetY - y;
        float dz = targetZ - z;
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > 16.0f * 16.0f)
        {
            x = targetX; y = targetY; z = targetZ;
        }
        else
        {
            const float k = 0.35f;
            x += dx * k;
            y += dy * k;
            z += dz * k;
        }
        yRot += wrapDeg(targetYaw - yRot) * 0.35f;
        xRot += (targetPitch - xRot) * 0.35f;
    }

    float mdx = x - xo;
    float mdz = z - zo;
    float moved = sqrtf(mdx * mdx + mdz * mdz);

    float targetBody = yRot;
    if (moved > 0.002f)
        targetBody = atan2f(mdz, mdx) * (180.0f / 3.14159265f) - 90.0f;
    yBodyRot += wrapDeg(targetBody - yBodyRot) * 0.35f;

    float headDiff = wrapDeg(yRot - yBodyRot);
    if (headDiff < -75.0f) headDiff = -75.0f;
    if (headDiff > 75.0f) headDiff = 75.0f;
    yHeadRot = yBodyRot + headDiff;

    walkAnimSpeedO = walkAnimSpeed;
    float want = moved * 4.0f;
    if (want > 1.0f) want = 1.0f;
    walkAnimSpeed += (want - walkAnimSpeed) * 0.4f;
    walkAnimPosO = walkAnimPos;
    walkAnimPos += walkAnimSpeed;

    // Keep the bounding box in sync even without running physics.
    setPos(x, y, z);
    if (level) level->relinkIfMoved(this);
}

static_assert(sizeof(RemotePlayer) <= Entity::ENTITY_SLOT, "RemotePlayer outgrew ENTITY_SLOT");
