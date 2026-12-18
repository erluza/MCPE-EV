#ifndef MCPSP_NETWORK_MCPE_PROTOCOL_H
#define MCPSP_NETWORK_MCPE_PROTOCOL_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "world/item/item_instance.h"

// Minecraft Pocket Edition 0.6.1 (alpha network protocol 9) packet layer.
// Packets are carried in RakNet 4.036 application messages starting at
// ID_USER_PACKET_ENUM (0x81).  Most multi-byte fields are big-endian because
// RakNet's BitStream endian-swaps native integers, with two notable quirks:
//  - bool values are single bits (BitStream::Write(bool))
//  - SynchedEntityData / SignUpdate strings use RakNet DataIO byte IO which is
//    little-endian on the ARM target that defined the protocol.
namespace mcpe {

enum PacketId : uint8_t {
    ID_KEEPALIVE           = 0x81,
    ID_LOGIN               = 0x82,
    ID_LOGIN_STATUS        = 0x83,
    ID_READY               = 0x84,
    ID_MESSAGE             = 0x85,
    ID_SET_TIME            = 0x86,
    ID_START_GAME          = 0x87,
    ID_ADD_MOB             = 0x88,
    ID_ADD_PLAYER          = 0x89,
    ID_REMOVE_PLAYER       = 0x8A,
    ID_TELEPORT_ENTITY     = 0x8B,
    ID_ADD_ENTITY          = 0x8C,
    ID_REMOVE_ENTITY       = 0x8D,
    ID_ADD_ITEM_ENTITY     = 0x8E,
    ID_TAKE_ITEM_ENTITY    = 0x8F,
    ID_TAKE_ITEM           = 0x90,
    ID_REMOVE_ITEM         = 0x91,
    ID_WANT_CREATE_ITEM    = 0x92,
    ID_MOVE_ENTITY         = 0x93,
    ID_MOVE_ENTITY_POS     = 0x94,
    ID_MOVE_ENTITY_ROT     = 0x95,
    ID_MOVE_ENTITY_POSROT  = 0x96,
    ID_MOVE_PLAYER         = 0x97,
    ID_PLACE_BLOCK         = 0x98,
    ID_REMOVE_BLOCK        = 0x99,
    ID_UPDATE_BLOCK        = 0x9A,
    ID_ADD_PAINTING        = 0x9B,
    ID_EXPLODE             = 0x9C,
    ID_LEVEL_EVENT         = 0x9D,
    ID_TILE_EVENT          = 0x9E,
    ID_ENTITY_EVENT        = 0x9F,
    ID_REQUEST_CHUNK       = 0xA0,
    ID_CHUNK_DATA          = 0xA1,
    ID_PLAYER_EQUIPMENT    = 0xA2,
    ID_PLAYER_ARMOR        = 0xA3,
    ID_INTERACT            = 0xA4,
    ID_USE_ITEM            = 0xA5,
    ID_PLAYER_ACTION       = 0xA6,
    ID_UPDATE_ARMOR        = 0xA7,
    ID_HURT_ARMOR          = 0xA8,
    ID_SET_ENTITY_DATA     = 0xA9,
    ID_SET_ENTITY_MOTION   = 0xAA,
    ID_SET_HEALTH          = 0xAB,
    ID_SET_SPAWN_POSITION  = 0xAC,
    ID_ANIMATE             = 0xAD,
    ID_RESPAWN             = 0xAE,
    ID_SEND_INVENTORY      = 0xAF,
    ID_DROP_ITEM           = 0xB0,
    ID_CONTAINER_OPEN      = 0xB1,
    ID_CONTAINER_CLOSE     = 0xB2,
    ID_CONTAINER_SET_SLOT  = 0xB3,
    ID_CONTAINER_SET_DATA  = 0xB4,
    ID_CONTAINER_SET_CONTENT = 0xB5,
    ID_CONTAINER_ACK       = 0xB6,
    ID_CHAT                = 0xB7,
    ID_SIGN_UPDATE         = 0xB8,
    ID_ADVENTURE_SETTINGS  = 0xB9,
    ID_PACKET_END          = 0xBA
};

enum ReadyType : uint8_t {
    READY_UNDEFINED = 0,
    READY_CLIENT_GENERATION = 1,
    READY_REQUESTED_CHUNKS = 2
};

enum LoginStatus : int32_t {
    LOGIN_SUCCESS = 0,
    LOGIN_FAILED_CLIENT_OLD = 1,
    LOGIN_FAILED_SERVER_OLD = 2,
    LOGIN_FAILED_TAKEN_NICKNAME = 3,
    LOGIN_FAILED_BANNED = 4
};

enum ContainerType : uint8_t {
    CONTAINER_CHEST = 0,
    CONTAINER_FURNACE = 2
};

enum AdventureFlag : uint32_t {
    ADVENTURE_WORLD_IMMUTABLE = 1,
    ADVENTURE_NO_PVP = 2,
    ADVENTURE_NO_PVM = 4,
    ADVENTURE_NO_MVP = 8,
    ADVENTURE_STATIC_TIME = 16,
    ADVENTURE_SHOW_NAME_TAGS = 32
};

enum PlayerActionId : int32_t {
    PLAYER_ACTION_START_DESTROY = 0,
    PLAYER_ACTION_ABORT_DESTROY = 1,
    PLAYER_ACTION_STOP_DESTROY = 2,
    PLAYER_ACTION_GET_UPDATED_BLOCK = 3,
    PLAYER_ACTION_DROP_ITEM = 4,
    PLAYER_ACTION_RELEASE_USE_ITEM = 5,
    PLAYER_ACTION_STOP_SLEEPING = 6
};

enum EntityDataType : uint8_t {
    ENTITY_DATA_BYTE = 0,
    ENTITY_DATA_SHORT = 1,
    ENTITY_DATA_INT = 2,
    ENTITY_DATA_FLOAT = 3,
    ENTITY_DATA_STRING = 4,
    ENTITY_DATA_ITEM = 5,
    ENTITY_DATA_POS = 6
};

struct EntityDataValue {
    uint8_t type;
    uint8_t id;
    int32_t i;
    float f;
    std::string s;
    ItemInstance item;
    int x, y, z;
    EntityDataValue() : type(0), id(0), i(0), f(0), x(0), y(0), z(0) {}
};

typedef std::vector<EntityDataValue> EntityDataList;

// Bit-level writer matching enough of RakNet::BitStream for MCPE packets.
class Writer {
public:
    Writer();
    void clear();
    const uint8_t* data() const { return bytes_.empty() ? 0 : &bytes_[0]; }
    std::size_t size() const { return (bitPos_ + 7) / 8; }
    std::size_t bitPos() const { return bitPos_; }
    const std::vector<uint8_t>& vector() const { return bytes_; }
    std::vector<uint8_t>& mutableVector() { return bytes_; }
    void swapVector(std::vector<uint8_t>& out)
    {
        std::size_t n = size();
        out.assign(bytes_.begin(), bytes_.begin() + (std::ptrdiff_t)n);
    }

    void writeBit(bool value);
    void writeBits(uint32_t value, int count); // count <= 32, MSB first
    void alignToByte();
    void writeBytes(const void* src, std::size_t len); // RakNet BitStream::Write(const char*, n)
    void writeAlignedBytes(const void* src, std::size_t len);

    void writeU8(uint8_t v)   { writeBits(v, 8); }
    void writeI8(int8_t v)    { writeBits((uint8_t)v, 8); }
    void writeU16(uint16_t v) { writeBits((uint32_t)v, 16); }
    void writeI16(int16_t v)  { writeBits((uint16_t)v, 16); }
    void writeU32(uint32_t v) { writeBits(v, 32); }
    void writeI32(int32_t v)  { writeBits((uint32_t)v, 32); }
    void writeFloat(float v);
    void writeBool(bool v)    { writeBit(v); }
    void writeString(const char* s); // RakString::Serialize (u16 BE len + bytes)
    void writeString(const std::string& s) { writeString(s.c_str()); }
    void writeItem(const ItemInstance& item); // short id, u8 count, short aux (BE)

    // RakNet DataIO native (little-endian) helpers used by SynchedEntityData
    // and SignUpdate on ARM.
    void writeDataU16(int16_t v) { writeBits((uint16_t)v, 16); } // caller wires LE bytes manually if needed
    void writeDataString(const std::string& s);

    uint8_t* ensureBitByte();
private:
    std::vector<uint8_t> bytes_;
    std::size_t bitPos_;
};

class Reader {
public:
    Reader(const uint8_t* data, std::size_t len);
    Reader(const uint8_t* data, std::size_t len, std::size_t startBit);

    bool ok() const { return ok_; }
    std::size_t bitPos() const { return bitPos_; }
    std::size_t bitsRemaining() const { return bitPos_ <= totalBits_ ? totalBits_ - bitPos_ : 0; }
    std::size_t bytesRemaining() const { return bitsRemaining() / 8; }
    const uint8_t* data() const { return data_; }
    std::size_t totalBits() const { return totalBits_; }
    std::size_t byteOffset() const { return bitPos_ / 8; }
    void setBitPos(std::size_t b) { bitPos_ = b; }
    void seekByte(std::size_t off) { bitPos_ = off * 8; }

    void alignToByte();
    uint32_t readBit();
    bool readBool() { return readBit() != 0; }
    uint32_t readBits(int count); // MSB first
    bool readAlignedBytes(void* dst, std::size_t len);
    bool skipAligned(std::size_t len);
    bool readBytesRaw(void* dst, std::size_t len);

    uint8_t readU8();
    int8_t readI8() { return (int8_t)readU8(); }
    uint16_t readU16();
    int16_t readI16() { return (int16_t)readU16(); }
    uint32_t readU32();
    int32_t readI32() { return (int32_t)readU32(); }
    uint64_t readU64BE();
    float readFloat();
    std::string readString(); // RakString format

    // DataIO little-endian reads (used by SynchedEntityData / SignUpdate).
    int16_t readDataI16();
    int32_t readDataI32();
    float readDataFloat();
    ItemInstance readItem();
    ItemInstance readDataItem();
    std::string readDataString();
private:
    const uint8_t* data_;
    std::size_t totalBits_;
    std::size_t bitPos_;
    bool ok_;
};

// Parsed server -> client packets -------------------------------------------

struct LoginStatusPacketData {
    int32_t status;
};

struct StartGamePacketData {
    int32_t seed;
    int32_t generatorVersion;
    int32_t gameType;
    int32_t entityId;
    float x, y, z;
    int32_t chunkCacheWidth;
};

struct ChunkDataPacketData {
    int32_t x, z;
    const uint8_t* data;
    std::size_t len;
    std::size_t endBitPos;
};

struct MessagePacketData {
    std::string message;
};

struct AddPlayerPacketData {
    uint64_t ownerGuid;
    std::string name;
    int32_t entityId;
    float x, y, z;
    float yRot, xRot;
    int16_t carriedItemId;
    int16_t carriedItemAux;
    EntityDataList entityData;
};

struct AddMobPacketData {
    int32_t entityId;
    int32_t type;
    float x, y, z;
    float yRot, xRot;
    EntityDataList entityData;
};

struct AddEntityPacketData {
    int32_t entityId;
    int32_t type;
    float x, y, z;
    int32_t data;
    float xd, yd, zd;
    bool hasMotion;
};

struct AddItemEntityPacketData {
    int32_t id;
    int16_t itemId;
    uint8_t itemCount;
    int16_t auxValue;
    float x, y, z;
    float xa, ya, za;
};

struct AddPaintingPacketData {
    int32_t entityId;
    int32_t xTile, yTile, zTile;
    int32_t dir;
    std::string motive;
};

struct RemovePlayerPacketData {
    int32_t entityId;
    uint64_t ownerGuid;
};

struct MovePlayerPacketData {
    int32_t entityId;
    float x, y, z;
    float yRot, xRot;
};

struct MoveEntityPacketData {
    int32_t entityId;
    float x, y, z;
    float yRot, xRot;
    bool hasRot;
};

struct UpdateBlockPacketData {
    int32_t x, z;
    uint8_t y;
    uint8_t blockId;
    uint8_t blockData;
};

struct ExplodePacketData {
    float x, y, z, r;
    struct Tile { int32_t x, y, z; };
    std::vector<Tile> tiles;
};

struct LevelEventPacketData {
    int16_t eventId;
    int16_t x, y, z;
    int32_t data;
};

struct TileEventPacketData {
    int32_t x, y, z;
    int32_t b0, b1;
};

struct EntityEventPacketData {
    int32_t entityId;
    uint8_t eventId;
};

struct SetEntityDataPacketData {
    int32_t id;
    EntityDataList entityData;
};

struct SetEntityMotionPacketData {
    int32_t id;
    float xd, yd, zd;
};

struct SetHealthPacketData {
    int8_t health;
};

struct SetSpawnPositionPacketData {
    int32_t x, z;
    uint8_t y;
};

struct RespawnPacketData {
    int32_t entityId;
    float x, y, z;
};

struct PlayerEquipmentPacketData {
    int32_t entityId;
    uint16_t itemId;
    uint16_t itemAuxValue;
    uint8_t selectedSlot;
    uint8_t inventorySlot;
};

struct PlayerArmorEquipmentPacketData {
    int32_t entityId;
    int8_t head, torso, legs, feet;
};

struct InteractPacketData {
    int8_t action;
    int32_t sourceId;
    int32_t targetId;
};

struct AnimatePacketData {
    int8_t action;
    int32_t entityId;
};

struct SendInventoryPacketData {
    int32_t entityId;
    uint8_t extra;
    int16_t numItems;
    std::vector<ItemInstance> items;
    std::vector<int32_t> linkedSlots;
};

struct TakeItemEntityPacketData {
    int32_t itemId;
    int32_t playerId;
};

struct TakeItemPacketData {
    int32_t itemId;
    int32_t count;
    int32_t auxValue;
    int32_t playerId;
};

struct DropItemPacketData {
    int32_t entityId;
    uint8_t dropType;
    ItemInstance item;
};

struct ContainerOpenPacketData {
    uint8_t containerId;
    uint8_t type;
    uint8_t size;
    std::string title;
};

struct ContainerClosePacketData {
    uint8_t containerId;
};

struct ContainerSetSlotPacketData {
    uint8_t containerId;
    int16_t slot;
    ItemInstance item;
};

struct ContainerSetDataPacketData {
    uint8_t containerId;
    int16_t id;
    int16_t value;
};

struct ContainerSetContentPacketData {
    uint8_t containerId;
    std::vector<ItemInstance> items;
};

struct ContainerAckPacketData {
    uint8_t containerId;
    int16_t uid;
    bool accepted;
};

struct ChatPacketData {
    std::string message;
};

struct SignUpdatePacketData {
    int32_t x, y, z;
    std::string lines[4];
};

struct AdventureSettingsPacketData {
    uint32_t flags;
};

struct SetTimePacketData {
    int32_t time;
};

bool parseLoginStatus(Reader& r, LoginStatusPacketData& out);
bool parseStartGame(Reader& r, StartGamePacketData& out);
bool parseChunkData(Reader& r, ChunkDataPacketData& out);
bool parseMessage(Reader& r, MessagePacketData& out);
bool parseAddPlayer(Reader& r, AddPlayerPacketData& out);
bool parseAddMob(Reader& r, AddMobPacketData& out);
bool parseAddEntity(Reader& r, AddEntityPacketData& out);
bool parseAddItemEntity(Reader& r, AddItemEntityPacketData& out);
bool parseAddPainting(Reader& r, AddPaintingPacketData& out);
bool parseRemovePlayer(Reader& r, RemovePlayerPacketData& out);
bool parseMovePlayer(Reader& r, MovePlayerPacketData& out);
bool parseMoveEntity(Reader& r, MoveEntityPacketData& out, bool hasRot);
bool parseUpdateBlock(Reader& r, UpdateBlockPacketData& out);
bool parseExplode(Reader& r, ExplodePacketData& out);
bool parseLevelEvent(Reader& r, LevelEventPacketData& out);
bool parseTileEvent(Reader& r, TileEventPacketData& out);
bool parseEntityEvent(Reader& r, EntityEventPacketData& out);
bool parseSetEntityData(Reader& r, SetEntityDataPacketData& out);
bool parseSetEntityMotion(Reader& r, SetEntityMotionPacketData& out);
bool parseSetHealth(Reader& r, SetHealthPacketData& out);
bool parseSetSpawnPosition(Reader& r, SetSpawnPositionPacketData& out);
bool parseRespawn(Reader& r, RespawnPacketData& out);
bool parsePlayerEquipment(Reader& r, PlayerEquipmentPacketData& out);
bool parsePlayerArmorEquipment(Reader& r, PlayerArmorEquipmentPacketData& out);
bool parseInteract(Reader& r, InteractPacketData& out);
bool parseAnimate(Reader& r, AnimatePacketData& out);
bool parseSendInventory(Reader& r, SendInventoryPacketData& out);
bool parseTakeItemEntity(Reader& r, TakeItemEntityPacketData& out);
bool parseTakeItem(Reader& r, TakeItemPacketData& out);
bool parseDropItem(Reader& r, DropItemPacketData& out);
bool parseContainerOpen(Reader& r, ContainerOpenPacketData& out);
bool parseContainerClose(Reader& r, ContainerClosePacketData& out);
bool parseContainerSetSlot(Reader& r, ContainerSetSlotPacketData& out);
bool parseContainerSetData(Reader& r, ContainerSetDataPacketData& out);
bool parseContainerSetContent(Reader& r, ContainerSetContentPacketData& out);
bool parseContainerAck(Reader& r, ContainerAckPacketData& out);
bool parseChat(Reader& r, ChatPacketData& out);
bool parseSignUpdate(Reader& r, SignUpdatePacketData& out);
bool parseAdventureSettings(Reader& r, AdventureSettingsPacketData& out);
bool parseSetTime(Reader& r, SetTimePacketData& out);
bool parseEntityDataList(Reader& r, EntityDataList& out);

// Client -> server packet builders ------------------------------------------

std::vector<uint8_t> buildLogin(const char* username, int32_t networkVersion = 9,
                                int32_t lowestSupported = 9, bool newProto = true);
std::vector<uint8_t> buildReady(uint8_t readyType);
std::vector<uint8_t> buildRequestChunk(int32_t x, int32_t z);
std::vector<uint8_t> buildMovePlayer(int32_t entityId, float x, float feetY, float z,
                                     float yaw, float pitch);
std::vector<uint8_t> buildPlaceBlock(int32_t entityId, int x, int y, int z,
                                     int facing, int blockId, int blockData);
std::vector<uint8_t> buildRemoveBlock(int32_t entityId, int x, int y, int z);
std::vector<uint8_t> buildUseItem(int x, int y, int z, int face, int itemId, int itemData,
                                  int32_t entityId, float clickX, float clickY, float clickZ,
                                  float px, float py, float pz,
                                  float px0, float py0, float pz0,
                                  float px1, float py1, float pz1);
std::vector<uint8_t> buildUseItemNoTarget(int itemId, int itemData, int32_t entityId,
                                          float aimX, float aimY, float aimZ,
                                          float px, float py, float pz,
                                          float px0, float py0, float pz0,
                                          float px1, float py1, float pz1);
std::vector<uint8_t> buildPlayerAction(int32_t action, int x, int y, int z, int face,
                                       int32_t entityId);
std::vector<uint8_t> buildAnimate(int8_t action, int32_t entityId);
std::vector<uint8_t> buildPlayerEquipment(int32_t entityId, int itemId, int auxValue,
                                          int selectedSlot, int inventorySlot);
std::vector<uint8_t> buildPlayerArmorEquipment(int32_t entityId,
                                               const ItemInstance armor[4]);
std::vector<uint8_t> buildInteract(int8_t action, int32_t sourceId, int32_t targetId);
std::vector<uint8_t> buildDropItem(int32_t entityId, const ItemInstance& item);
std::vector<uint8_t> buildMessage(const char* message);
std::vector<uint8_t> buildChat(const char* message);
std::vector<uint8_t> buildSignUpdate(int x, int y, int z, const std::string lines[4]);
std::vector<uint8_t> buildContainerClose(uint8_t containerId);
std::vector<uint8_t> buildContainerSetSlot(uint8_t containerId, int16_t slot,
                                           const ItemInstance& item);
std::vector<uint8_t> buildContainerAck(uint8_t containerId, int16_t uid, bool accepted);
std::vector<uint8_t> buildRespawn(int32_t entityId, float x, float feetY, float z);
std::vector<uint8_t> buildSetHealthModify(int32_t encodedHealth);
std::vector<uint8_t> buildWantCreateItem(int32_t playerId, int itemId, int count,
                                         int auxValue);
std::vector<uint8_t> buildSetEntityDataFlag(int32_t entityId, uint8_t id, int8_t value);

// Rotation helpers matching PacketUtil.
inline int8_t rotDegreesToChar(float rot)
{
    return (int8_t)(int)(rot / 360.0f * 256.0f);
}
inline float rotCharToDegrees(int8_t rot)
{
    return ((float)rot) / 256.0f * 360.0f;
}

} // namespace mcpe

#endif // MCPSP_NETWORK_MCPE_PROTOCOL_H
