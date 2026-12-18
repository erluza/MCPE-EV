#include "network/mcpe_protocol.h"

#include <cstring>
#include <cstdio>

namespace mcpe {

// ---------------------------------------------------------------------------
// Writer
// ---------------------------------------------------------------------------

Writer::Writer() : bitPos_(0) {}

void Writer::clear()
{
    bytes_.clear();
    bitPos_ = 0;
}

uint8_t* Writer::ensureBitByte()
{
    std::size_t idx = bitPos_ >> 3;
    if (idx >= bytes_.size()) bytes_.resize(idx + 1, 0);
    return &bytes_[idx];
}

void Writer::writeBit(bool value)
{
    uint8_t* b = ensureBitByte();
    if (value) *b |= (uint8_t)(0x80u >> (bitPos_ & 7u));
    ++bitPos_;
}

void Writer::writeBits(uint32_t value, int count)
{
    if (count <= 0) return;
    if (count > 32) count = 32;
    if (count < 32) value &= (1u << count) - 1u;
    for (int i = count - 1; i >= 0; --i)
        writeBit(((value >> i) & 1u) != 0);
}

void Writer::alignToByte()
{
    if (bitPos_ & 7u) bitPos_ = (bitPos_ + 7u) & ~(std::size_t)7u;
}

void Writer::writeBytes(const void* src, std::size_t len)
{
    if (!src || len == 0) return;
    if ((bitPos_ & 7u) == 0)
    {
        std::size_t idx = bitPos_ >> 3;
        if (bytes_.size() < idx + len) bytes_.resize(idx + len, 0);
        std::memcpy(&bytes_[idx], src, len);
        bitPos_ += len * 8u;
        return;
    }
    const uint8_t* p = (const uint8_t*)src;
    for (std::size_t i = 0; i < len; ++i) writeBits(p[i], 8);
}

void Writer::writeAlignedBytes(const void* src, std::size_t len)
{
    alignToByte();
    writeBytes(src, len);
}

void Writer::writeFloat(float v)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &v, 4);
    writeU32(bits);
}

void Writer::writeString(const char* s)
{
    std::size_t len = s ? std::strlen(s) : 0;
    if (len > 0xFFFFu) len = 0xFFFFu;
    writeU16((uint16_t)len);
    writeAlignedBytes(s, len);
}

void Writer::writeItem(const ItemInstance& item)
{
    short id = item.id;
    unsigned char count = (item.count < 0) ? 0 : (item.count > 255 ? 255 : (unsigned char)item.count);
    short aux = item.data;
    writeI16((int16_t)id);
    writeU8(count);
    writeI16((int16_t)aux);
}

void Writer::writeDataString(const std::string& s)
{
    int length = (int)s.length() & 0x7FFF;
    // DataIO::writeString writes the 16-bit length through native byte order
    // (little-endian on the ARM/MCPE target).
    writeU8((uint8_t)(length & 0xFF));
    writeU8((uint8_t)((length >> 8) & 0xFF));
    if (length > 0) writeBytes(s.data(), (std::size_t)length);
}

// ---------------------------------------------------------------------------
// Reader
// ---------------------------------------------------------------------------

Reader::Reader(const uint8_t* data, std::size_t len)
    : data_(data), totalBits_(data ? len * 8u : 0), bitPos_(0), ok_(data != nullptr || len == 0) {}

Reader::Reader(const uint8_t* data, std::size_t len, std::size_t startBit)
    : data_(data), totalBits_(data ? len * 8u : 0), bitPos_(startBit),
      ok_(data != nullptr ? startBit <= totalBits_ : startBit == 0) {}

void Reader::alignToByte()
{
    if (!ok_) return;
    if (bitPos_ & 7u)
    {
        std::size_t next = (bitPos_ + 7u) & ~(std::size_t)7u;
        if (next > totalBits_) { ok_ = false; bitPos_ = totalBits_; }
        else bitPos_ = next;
    }
}

uint32_t Reader::readBit()
{
    if (!ok_ || bitPos_ >= totalBits_) { ok_ = false; return 0; }
    uint32_t bit = (data_[bitPos_ >> 3] & (0x80u >> (bitPos_ & 7u))) ? 1u : 0u;
    ++bitPos_;
    return bit;
}

uint32_t Reader::readBits(int count)
{
    if (!ok_ || count <= 0) return 0;
    if (count > 32) { ok_ = false; return 0; }
    uint32_t v = 0;
    for (int i = 0; i < count; ++i) v = (v << 1) | readBit();
    return v;
}

bool Reader::readAlignedBytes(void* dst, std::size_t len)
{
    if (!ok_) return false;
    alignToByte();
    if (!ok_ || bitPos_ + len * 8u > totalBits_) { ok_ = false; return false; }
    if (len > 0 && dst) std::memcpy(dst, data_ + (bitPos_ >> 3), len);
    bitPos_ += len * 8u;
    return true;
}

bool Reader::skipAligned(std::size_t len)
{
    return readAlignedBytes(nullptr, len);
}

bool Reader::readBytesRaw(void* dst, std::size_t len)
{
    if (!ok_ || bitPos_ + len * 8u > totalBits_) { ok_ = false; return false; }
    if ((bitPos_ & 7u) == 0)
    {
        if (len > 0 && dst) std::memcpy(dst, data_ + (bitPos_ >> 3), len);
        bitPos_ += len * 8u;
        return true;
    }
    uint8_t* out = (uint8_t*)dst;
    for (std::size_t i = 0; i < len; ++i)
    {
        uint32_t b = readBits(8);
        if (out) out[i] = (uint8_t)b;
    }
    return ok_;
}

uint8_t Reader::readU8()
{
    uint8_t b = 0;
    if (!readAlignedBytes(&b, 1)) return 0;
    return b;
}

uint16_t Reader::readU16()
{
    uint8_t b[2] = {0, 0};
    if (!readAlignedBytes(b, 2)) return 0;
    return (uint16_t)(((uint16_t)b[0] << 8) | b[1]);
}

uint32_t Reader::readU32()
{
    uint8_t b[4] = {0, 0, 0, 0};
    if (!readAlignedBytes(b, 4)) return 0;
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
           ((uint32_t)b[2] << 8) | (uint32_t)b[3];
}

uint64_t Reader::readU64BE()
{
    uint8_t b[8] = {0,0,0,0,0,0,0,0};
    if (!readAlignedBytes(b, 8)) return 0;
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | (uint64_t)b[i];
    return v;
}

float Reader::readFloat()
{
    uint32_t bits = readU32();
    float v = 0;
    std::memcpy(&v, &bits, 4);
    return v;
}

std::string Reader::readString()
{
    uint16_t len = readU16();
    if (!ok_) return std::string();
    if (len == 0)
    {
        alignToByte();
        return std::string();
    }
    if ((std::size_t)len > 4096u || (std::size_t)len > bytesRemaining())
    {
        ok_ = false;
        return std::string();
    }
    std::string out;
    out.resize(len);
    if (!readAlignedBytes(&out[0], len)) return std::string();
    return out;
}

int16_t Reader::readDataI16()
{
    uint8_t lo = readU8();
    uint8_t hi = readU8();
    return (int16_t)((uint16_t)lo | ((uint16_t)hi << 8));
}

int32_t Reader::readDataI32()
{
    uint8_t b[4];
    if (!readAlignedBytes(b, 4)) return 0;
    return (int32_t)((uint32_t)b[0] | ((uint32_t)b[1] << 8) |
                     ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24));
}

float Reader::readDataFloat()
{
    uint32_t bits = (uint32_t)readDataI32();
    float v = 0;
    std::memcpy(&v, &bits, 4);
    return v;
}

ItemInstance Reader::readItem()
{
    int16_t id = readI16();
    uint8_t count = readU8();
    int16_t aux = readI16();
    return ItemInstance(id, (short)count, aux);
}

ItemInstance Reader::readDataItem()
{
    int16_t id = readDataI16();
    uint8_t count = readU8();
    int16_t aux = readDataI16();
    return ItemInstance(id, (short)count, aux);
}

std::string Reader::readDataString()
{
    uint8_t lo = readU8();
    uint8_t hi = readU8();
    int len = (int)lo | ((int)hi << 8);
    if (!ok_) return std::string();
    if (len <= 0) return std::string();
    if (len > 4096 || (std::size_t)len > bytesRemaining())
    {
        ok_ = false;
        return std::string();
    }
    std::string out;
    out.resize((std::size_t)len);
    if (!readAlignedBytes(&out[0], (std::size_t)len)) return std::string();
    return out;
}

// ---------------------------------------------------------------------------
// Common parsers
// ---------------------------------------------------------------------------

bool parseEntityDataList(Reader& r, EntityDataList& out)
{
    out.clear();
    for (;;)
    {
        if (!r.ok()) return false;
        uint8_t header = r.readU8();
        if (!r.ok()) return false;
        if (header == 0x7F) return true;

        EntityDataValue v;
        v.type = (uint8_t)((header >> 5) & 7u);
        v.id = (uint8_t)(header & 0x1Fu);
        switch (v.type)
        {
            case ENTITY_DATA_BYTE:
                v.i = (int32_t)r.readI8();
                break;
            case ENTITY_DATA_SHORT:
                v.i = (int32_t)r.readDataI16();
                break;
            case ENTITY_DATA_INT:
                v.i = r.readDataI32();
                break;
            case ENTITY_DATA_FLOAT:
                v.f = r.readDataFloat();
                break;
            case ENTITY_DATA_STRING:
                v.s = r.readDataString();
                break;
            case ENTITY_DATA_ITEM:
                v.item = r.readDataItem();
                break;
            case ENTITY_DATA_POS:
                v.x = r.readDataI32();
                v.y = r.readDataI32();
                v.z = r.readDataI32();
                break;
            default:
                r.skipAligned(0);
                return false;
        }
        if (!r.ok()) return false;
        if (out.size() >= 128) return false;
        out.push_back(v);
    }
}

bool parseLoginStatus(Reader& r, LoginStatusPacketData& out)
{
    out.status = r.readI32();
    return r.ok();
}

bool parseStartGame(Reader& r, StartGamePacketData& out)
{
    out.seed = r.readI32();
    out.generatorVersion = r.readI32();
    out.gameType = r.readI32();
    out.entityId = r.readI32();
    out.x = r.readFloat();
    out.y = r.readFloat();
    out.z = r.readFloat();
    out.chunkCacheWidth = 16;
    if (r.ok() && r.bitsRemaining() >= 32) out.chunkCacheWidth = r.readI32();
    return r.ok();
}

bool parseChunkData(Reader& r, ChunkDataPacketData& out)
{
    out.x = r.readI32();
    out.z = r.readI32();
    if (!r.ok()) return false;
    r.alignToByte();
    out.data = r.data() + (r.bitPos() >> 3);
    out.len = r.bitsRemaining() / 8u;
    out.endBitPos = r.totalBits();
    return true;
}

bool parseMessage(Reader& r, MessagePacketData& out)
{
    out.message = r.readString();
    return r.ok();
}

bool parseAddPlayer(Reader& r, AddPlayerPacketData& out)
{
    out.ownerGuid = r.readU64BE();
    out.name = r.readString();
    out.entityId = r.readI32();
    out.x = r.readFloat();
    out.y = r.readFloat();
    out.z = r.readFloat();
    out.yRot = rotCharToDegrees((int8_t)r.readI8());
    out.xRot = rotCharToDegrees((int8_t)r.readI8());
    out.carriedItemId = r.readI16();
    out.carriedItemAux = r.readI16();
    if (!r.ok()) return false;
    return parseEntityDataList(r, out.entityData);
}

bool parseAddMob(Reader& r, AddMobPacketData& out)
{
    out.entityId = r.readI32();
    out.type = r.readI32();
    out.x = r.readFloat();
    out.y = r.readFloat();
    out.z = r.readFloat();
    out.yRot = rotCharToDegrees((int8_t)r.readI8());
    out.xRot = rotCharToDegrees((int8_t)r.readI8());
    if (!r.ok()) return false;
    return parseEntityDataList(r, out.entityData);
}

bool parseAddEntity(Reader& r, AddEntityPacketData& out)
{
    out.entityId = r.readI32();
    out.type = (int32_t)r.readU8();
    out.x = r.readFloat();
    out.y = r.readFloat();
    out.z = r.readFloat();
    out.data = r.readI32();
    out.hasMotion = out.data > 0;
    out.xd = out.yd = out.zd = 0.0f;
    if (out.hasMotion)
    {
        int16_t xa = r.readI16();
        int16_t ya = r.readI16();
        int16_t za = r.readI16();
        out.xd = (float)xa / 8000.0f;
        out.yd = (float)ya / 8000.0f;
        out.zd = (float)za / 8000.0f;
    }
    return r.ok();
}

bool parseAddItemEntity(Reader& r, AddItemEntityPacketData& out)
{
    out.id = r.readI32();
    out.itemId = r.readI16();
    out.itemCount = r.readU8();
    out.auxValue = r.readI16();
    out.x = r.readFloat();
    out.y = r.readFloat();
    out.z = r.readFloat();
    int8_t xa = (int8_t)r.readI8();
    int8_t ya = (int8_t)r.readI8();
    int8_t za = (int8_t)r.readI8();
    out.xa = (float)xa / 128.0f;
    out.ya = (float)ya / 128.0f;
    out.za = (float)za / 128.0f;
    return r.ok();
}

bool parseAddPainting(Reader& r, AddPaintingPacketData& out)
{
    out.entityId = r.readI32();
    out.xTile = r.readI32();
    out.yTile = r.readI32();
    out.zTile = r.readI32();
    out.dir = r.readI32();
    out.motive = r.readString();
    return r.ok();
}

bool parseRemovePlayer(Reader& r, RemovePlayerPacketData& out)
{
    out.entityId = r.readI32();
    out.ownerGuid = r.readU64BE();
    return r.ok();
}

bool parseMovePlayer(Reader& r, MovePlayerPacketData& out)
{
    out.entityId = r.readI32();
    out.x = r.readFloat();
    out.y = r.readFloat();
    out.z = r.readFloat();
    out.yRot = r.readFloat();
    out.xRot = r.readFloat();
    return r.ok();
}

bool parseMoveEntity(Reader& r, MoveEntityPacketData& out, bool hasRot)
{
    out.entityId = r.readI32();
    out.x = r.readFloat();
    out.y = r.readFloat();
    out.z = r.readFloat();
    out.hasRot = hasRot;
    if (hasRot)
    {
        out.yRot = r.readFloat();
        out.xRot = r.readFloat();
    }
    else
    {
        out.yRot = out.xRot = 0.0f;
    }
    return r.ok();
}

bool parseUpdateBlock(Reader& r, UpdateBlockPacketData& out)
{
    out.x = r.readI32();
    out.z = r.readI32();
    out.y = r.readU8();
    out.blockId = r.readU8();
    out.blockData = r.readU8();
    return r.ok();
}

bool parseExplode(Reader& r, ExplodePacketData& out)
{
    out.x = r.readFloat();
    out.y = r.readFloat();
    out.z = r.readFloat();
    out.r = r.readFloat();
    int xp = (int)out.x, yp = (int)out.y, zp = (int)out.z;
    int32_t count = r.readI32();
    if (!r.ok() || count < 0 || count > 4096) return false;
    out.tiles.clear();
    out.tiles.reserve((std::size_t)count);
    for (int32_t i = 0; i < count; ++i)
    {
        int8_t dx = (int8_t)r.readI8();
        int8_t dy = (int8_t)r.readI8();
        int8_t dz = (int8_t)r.readI8();
        if (!r.ok()) return false;
        ExplodePacketData::Tile t = { xp + dx, yp + dy, zp + dz };
        out.tiles.push_back(t);
    }
    return r.ok();
}

bool parseLevelEvent(Reader& r, LevelEventPacketData& out)
{
    out.eventId = r.readI16();
    out.x = r.readI16();
    out.y = r.readI16();
    out.z = r.readI16();
    out.data = r.readI32();
    return r.ok();
}

bool parseTileEvent(Reader& r, TileEventPacketData& out)
{
    out.x = r.readI32();
    out.y = r.readI32();
    out.z = r.readI32();
    out.b0 = r.readI32();
    out.b1 = r.readI32();
    return r.ok();
}

bool parseEntityEvent(Reader& r, EntityEventPacketData& out)
{
    out.entityId = r.readI32();
    out.eventId = r.readU8();
    return r.ok();
}

bool parseSetEntityData(Reader& r, SetEntityDataPacketData& out)
{
    out.id = r.readI32();
    if (!r.ok()) return false;
    return parseEntityDataList(r, out.entityData);
}

bool parseSetEntityMotion(Reader& r, SetEntityMotionPacketData& out)
{
    out.id = r.readI32();
    int16_t xa = r.readI16();
    int16_t ya = r.readI16();
    int16_t za = r.readI16();
    out.xd = (float)xa / 8000.0f;
    out.yd = (float)ya / 8000.0f;
    out.zd = (float)za / 8000.0f;
    return r.ok();
}

bool parseSetHealth(Reader& r, SetHealthPacketData& out)
{
    out.health = r.readI8();
    return r.ok();
}

bool parseSetSpawnPosition(Reader& r, SetSpawnPositionPacketData& out)
{
    out.x = r.readI32();
    out.z = r.readI32();
    out.y = r.readU8();
    return r.ok();
}

bool parseRespawn(Reader& r, RespawnPacketData& out)
{
    out.entityId = r.readI32();
    out.x = r.readFloat();
    out.y = r.readFloat();
    out.z = r.readFloat();
    return r.ok();
}

bool parsePlayerEquipment(Reader& r, PlayerEquipmentPacketData& out)
{
    out.entityId = r.readI32();
    out.itemId = r.readU16();
    out.itemAuxValue = r.readU16();
    out.selectedSlot = r.readU8();
    out.inventorySlot = r.readU8();
    return r.ok();
}

bool parsePlayerArmorEquipment(Reader& r, PlayerArmorEquipmentPacketData& out)
{
    out.entityId = r.readI32();
    out.head = r.readI8();
    out.torso = r.readI8();
    out.legs = r.readI8();
    out.feet = r.readI8();
    return r.ok();
}

bool parseInteract(Reader& r, InteractPacketData& out)
{
    out.action = r.readI8();
    out.sourceId = r.readI32();
    out.targetId = r.readI32();
    return r.ok();
}

bool parseAnimate(Reader& r, AnimatePacketData& out)
{
    out.action = r.readI8();
    out.entityId = r.readI32();
    return r.ok();
}

bool parseSendInventory(Reader& r, SendInventoryPacketData& out)
{
    out.entityId = r.readI32();
    out.extra = r.readU8();
    out.numItems = r.readI16();
    if (!r.ok() || out.numItems < 0 || out.numItems > 256) return false;
    int total = (int)out.numItems + 4;
    out.items.clear();
    out.items.reserve((std::size_t)total);
    for (int i = 0; i < total; ++i)
    {
        out.items.push_back(r.readItem());
        if (!r.ok()) return false;
    }
    int32_t lSlots = r.readI32();
    if (!r.ok() || lSlots < 0 || lSlots > 64) return false;
    out.linkedSlots.clear();
    out.linkedSlots.reserve((std::size_t)lSlots);
    for (int32_t i = 0; i < lSlots; ++i)
    {
        out.linkedSlots.push_back(r.readI32());
        if (!r.ok()) return false;
    }
    return r.ok();
}

bool parseTakeItemEntity(Reader& r, TakeItemEntityPacketData& out)
{
    out.itemId = r.readI32();
    out.playerId = r.readI32();
    return r.ok();
}

static bool parseItemAmountPacket(Reader& r, TakeItemPacketData& out)
{
    out.itemId = r.readI32();
    out.count = r.readI32();
    out.auxValue = r.readI32();
    out.playerId = r.readI32();
    return r.ok();
}

bool parseTakeItem(Reader& r, TakeItemPacketData& out) { return parseItemAmountPacket(r, out); }

bool parseDropItem(Reader& r, DropItemPacketData& out)
{
    out.entityId = r.readI32();
    out.dropType = r.readU8();
    out.item = r.readItem();
    return r.ok();
}

bool parseContainerOpen(Reader& r, ContainerOpenPacketData& out)
{
    out.containerId = r.readU8();
    out.type = r.readU8();
    out.size = r.readU8();
    out.title = r.readString();
    return r.ok();
}

bool parseContainerClose(Reader& r, ContainerClosePacketData& out)
{
    out.containerId = r.readU8();
    return r.ok();
}

bool parseContainerSetSlot(Reader& r, ContainerSetSlotPacketData& out)
{
    out.containerId = r.readU8();
    out.slot = r.readI16();
    out.item = r.readItem();
    return r.ok();
}

bool parseContainerSetData(Reader& r, ContainerSetDataPacketData& out)
{
    out.containerId = r.readU8();
    out.id = r.readI16();
    out.value = r.readI16();
    return r.ok();
}

bool parseContainerSetContent(Reader& r, ContainerSetContentPacketData& out)
{
    out.containerId = r.readU8();
    int16_t n = r.readI16();
    if (!r.ok() || n < 0 || n > 128) return false;
    out.items.clear();
    out.items.reserve((std::size_t)n);
    for (int16_t i = 0; i < n; ++i)
    {
        out.items.push_back(r.readItem());
        if (!r.ok()) return false;
    }
    return r.ok();
}

bool parseContainerAck(Reader& r, ContainerAckPacketData& out)
{
    out.containerId = r.readU8();
    out.uid = r.readI16();
    out.accepted = r.readBool();
    return r.ok();
}

bool parseChat(Reader& r, ChatPacketData& out)
{
    out.message = r.readString();
    return r.ok();
}

bool parseSignUpdate(Reader& r, SignUpdatePacketData& out)
{
    out.x = (int32_t)r.readI16();
    out.y = (int32_t)r.readU8();
    out.z = (int32_t)r.readI16();
    if (!r.ok()) return false;
    for (int i = 0; i < 4; ++i)
    {
        out.lines[i] = r.readDataString();
        if (!r.ok()) return false;
    }
    return r.ok();
}

bool parseAdventureSettings(Reader& r, AdventureSettingsPacketData& out)
{
    out.flags = r.readU32();
    return r.ok();
}

bool parseSetTime(Reader& r, SetTimePacketData& out)
{
    out.time = r.readI32();
    return r.ok();
}

// ---------------------------------------------------------------------------
// Writer helpers / builders
// ---------------------------------------------------------------------------

static void beginPacket(Writer& w, PacketId id)
{
    w.clear();
    w.writeU8((uint8_t)id);
}

static std::vector<uint8_t> finish(Writer& w)
{
    std::vector<uint8_t> out;
    w.swapVector(out);
    return out;
}

std::vector<uint8_t> buildLogin(const char* username, int32_t networkVersion,
                                int32_t lowestSupported, bool newProto)
{
    Writer w;
    beginPacket(w, ID_LOGIN);
    w.writeString(username ? username : "Player");
    w.writeI32(networkVersion);
    w.writeI32(lowestSupported);
    w.writeBool(newProto);
    return finish(w);
}

std::vector<uint8_t> buildReady(uint8_t readyType)
{
    Writer w;
    beginPacket(w, ID_READY);
    w.writeU8(readyType);
    return finish(w);
}

std::vector<uint8_t> buildRequestChunk(int32_t x, int32_t z)
{
    Writer w;
    beginPacket(w, ID_REQUEST_CHUNK);
    w.writeI32(x);
    w.writeI32(z);
    return finish(w);
}

std::vector<uint8_t> buildMovePlayer(int32_t entityId, float x, float feetY, float z,
                                     float yaw, float pitch)
{
    Writer w;
    beginPacket(w, ID_MOVE_PLAYER);
    w.writeI32(entityId);
    w.writeFloat(x);
    w.writeFloat(feetY);
    w.writeFloat(z);
    w.writeFloat(yaw);
    w.writeFloat(pitch);
    return finish(w);
}

std::vector<uint8_t> buildPlaceBlock(int32_t entityId, int x, int y, int z,
                                     int facing, int blockId, int blockData)
{
    Writer w;
    beginPacket(w, ID_PLACE_BLOCK);
    w.writeI32(entityId);
    w.writeI32(x);
    w.writeI32(z);
    w.writeU8((uint8_t)y);
    w.writeU8((uint8_t)facing);
    w.writeU8((uint8_t)blockId);
    w.writeU8((uint8_t)blockData);
    return finish(w);
}

std::vector<uint8_t> buildRemoveBlock(int32_t entityId, int x, int y, int z)
{
    Writer w;
    beginPacket(w, ID_REMOVE_BLOCK);
    w.writeI32(entityId);
    w.writeI32(x);
    w.writeI32(z);
    w.writeU8((uint8_t)y);
    return finish(w);
}

static void writeUseItemCommon(Writer& w, int x, int y, int z, int face,
                               int itemId, int itemData, int32_t entityId,
                               float clickX, float clickY, float clickZ,
                               float px, float py, float pz,
                               float px0, float py0, float pz0,
                               float px1, float py1, float pz1)
{
    w.writeI32(x);
    w.writeI32(y);
    w.writeI32(z);
    w.writeI32(face);
    w.writeI16((int16_t)itemId);
    w.writeU8((uint8_t)itemData);
    w.writeI32(entityId);
    w.writeFloat(clickX);
    w.writeFloat(clickY);
    w.writeFloat(clickZ);
    w.writeFloat(px);
    w.writeFloat(py);
    w.writeFloat(pz);
    w.writeFloat(px0);
    w.writeFloat(py0);
    w.writeFloat(pz0);
    w.writeFloat(px1);
    w.writeFloat(py1);
    w.writeFloat(pz1);
}

std::vector<uint8_t> buildUseItem(int x, int y, int z, int face, int itemId, int itemData,
                                  int32_t entityId, float clickX, float clickY, float clickZ,
                                  float px, float py, float pz,
                                  float px0, float py0, float pz0,
                                  float px1, float py1, float pz1)
{
    Writer w;
    beginPacket(w, ID_USE_ITEM);
    writeUseItemCommon(w, x, y, z, face, itemId, itemData, entityId,
                       clickX, clickY, clickZ, px, py, pz,
                       px0, py0, pz0, px1, py1, pz1);
    return finish(w);
}

std::vector<uint8_t> buildUseItemNoTarget(int itemId, int itemData, int32_t entityId,
                                          float aimX, float aimY, float aimZ,
                                          float px, float py, float pz,
                                          float px0, float py0, float pz0,
                                          float px1, float py1, float pz1)
{
    int x = (int)(aimX * 32768.0f);
    int y = (int)(aimY * 32768.0f);
    int z = (int)(aimZ * 32768.0f);
    Writer w;
    beginPacket(w, ID_USE_ITEM);
    writeUseItemCommon(w, x, y, z, 255, itemId, itemData, entityId,
                       0.0f, 0.0f, 0.0f, px, py, pz,
                       px0, py0, pz0, px1, py1, pz1);
    return finish(w);
}

std::vector<uint8_t> buildPlayerAction(int32_t action, int x, int y, int z, int face,
                                       int32_t entityId)
{
    Writer w;
    beginPacket(w, ID_PLAYER_ACTION);
    w.writeI32(action);
    w.writeI32(x);
    w.writeI32(y);
    w.writeI32(z);
    w.writeI32(face);
    w.writeI32(entityId);
    return finish(w);
}

std::vector<uint8_t> buildAnimate(int8_t action, int32_t entityId)
{
    Writer w;
    beginPacket(w, ID_ANIMATE);
    w.writeI8(action);
    w.writeI32(entityId);
    return finish(w);
}

std::vector<uint8_t> buildPlayerEquipment(int32_t entityId, int itemId, int auxValue,
                                          int selectedSlot, int inventorySlot)
{
    Writer w;
    beginPacket(w, ID_PLAYER_EQUIPMENT);
    w.writeI32(entityId);
    w.writeU16((uint16_t)itemId);
    w.writeU16((uint16_t)auxValue);
    w.writeU8((uint8_t)selectedSlot);
    w.writeU8((uint8_t)inventorySlot);
    return finish(w);
}

std::vector<uint8_t> buildPlayerArmorEquipment(int32_t entityId,
                                               const ItemInstance armor[4])
{
    // ArmorItem slot enum order in our port: head, torso, legs, feet (0..3).
    Writer w;
    beginPacket(w, ID_PLAYER_ARMOR);
    w.writeI32(entityId);
    for (int i = 0; i < 4; ++i)
    {
        int8_t v = -1;
        if (armor && !armor[i].isNull() && armor[i].id >= 256)
            v = (int8_t)(armor[i].id - 256);
        w.writeI8(v);
    }
    return finish(w);
}

std::vector<uint8_t> buildInteract(int8_t action, int32_t sourceId, int32_t targetId)
{
    Writer w;
    beginPacket(w, ID_INTERACT);
    w.writeI8(action);
    w.writeI32(sourceId);
    w.writeI32(targetId);
    return finish(w);
}

std::vector<uint8_t> buildDropItem(int32_t entityId, const ItemInstance& item)
{
    Writer w;
    beginPacket(w, ID_DROP_ITEM);
    w.writeI32(entityId);
    w.writeU8(0);
    w.writeItem(item);
    return finish(w);
}

std::vector<uint8_t> buildMessage(const char* message)
{
    Writer w;
    beginPacket(w, ID_MESSAGE);
    w.writeString(message ? message : "");
    return finish(w);
}

std::vector<uint8_t> buildChat(const char* message)
{
    Writer w;
    beginPacket(w, ID_CHAT);
    w.writeString(message ? message : "");
    return finish(w);
}

std::vector<uint8_t> buildSignUpdate(int x, int y, int z, const std::string lines[4])
{
    Writer w;
    beginPacket(w, ID_SIGN_UPDATE);
    w.writeI16((int16_t)x);
    w.writeU8((uint8_t)y);
    w.writeI16((int16_t)z);
    for (int i = 0; i < 4; ++i)
    {
        std::string line = lines ? lines[i] : std::string();
        if (line.size() > 15) line.resize(15);
        w.writeDataString(line);
    }
    return finish(w);
}

std::vector<uint8_t> buildContainerClose(uint8_t containerId)
{
    Writer w;
    beginPacket(w, ID_CONTAINER_CLOSE);
    w.writeU8(containerId);
    return finish(w);
}

std::vector<uint8_t> buildContainerSetSlot(uint8_t containerId, int16_t slot,
                                           const ItemInstance& item)
{
    Writer w;
    beginPacket(w, ID_CONTAINER_SET_SLOT);
    w.writeU8(containerId);
    w.writeI16(slot);
    w.writeItem(item);
    return finish(w);
}

std::vector<uint8_t> buildContainerAck(uint8_t containerId, int16_t uid, bool accepted)
{
    Writer w;
    beginPacket(w, ID_CONTAINER_ACK);
    w.writeU8(containerId);
    w.writeI16(uid);
    w.writeBool(accepted);
    return finish(w);
}

std::vector<uint8_t> buildRespawn(int32_t entityId, float x, float feetY, float z)
{
    Writer w;
    beginPacket(w, ID_RESPAWN);
    w.writeI32(entityId);
    w.writeFloat(x);
    w.writeFloat(feetY);
    w.writeFloat(z);
    return finish(w);
}

std::vector<uint8_t> buildSetHealthModify(int32_t encodedHealth)
{
    Writer w;
    beginPacket(w, ID_SET_HEALTH);
    w.writeI8((int8_t)encodedHealth);
    return finish(w);
}

std::vector<uint8_t> buildWantCreateItem(int32_t playerId, int itemId, int count,
                                         int auxValue)
{
    Writer w;
    beginPacket(w, ID_WANT_CREATE_ITEM);
    w.writeI32(itemId);
    w.writeI32(count);
    w.writeI32(auxValue);
    w.writeI32(playerId);
    return finish(w);
}

std::vector<uint8_t> buildSetEntityDataFlag(int32_t entityId, uint8_t id, int8_t value)
{
    Writer w;
    beginPacket(w, ID_SET_ENTITY_DATA);
    w.writeI32(entityId);
    w.writeU8((uint8_t)(id & 0x1Fu)); // TYPE_BYTE has type bits 0
    w.writeI8(value);
    w.writeU8(0x7F);
    return finish(w);
}

} // namespace mcpe
