#ifndef MCPSP_NETWORK_BITSTREAM_H
#define MCPSP_NETWORK_BITSTREAM_H

#include <cstddef>
#include <cstdint>
#include <cstring>

// Small RakNet-compatible bitstream helpers.
//
// RakNet 4.036 writes bits most-significant-bit first inside each byte.  Its
// generic integer fields are byte-swapped to big-endian on the wire, while
// uint24_t values (datagram / reliable / ordering indices) are written low
// byte first (little-endian).  These helpers make those rules explicit so the
// same code works on the big-endian EE and on little-endian test hosts.
namespace net {

class BitWriter {
public:
    BitWriter(uint8_t* data, std::size_t capacity)
        : data_(data), capBytes_(capacity), bitPos_(0), ok_(data != nullptr && capacity > 0) {}

    void reset() { bitPos_ = 0; ok_ = (data_ != nullptr && capBytes_ > 0); }
    bool ok() const { return ok_; }
    std::size_t bitPos() const { return bitPos_; }
    std::size_t bytePos() const { return (bitPos_ + 7) / 8; }
    std::size_t bitsUsed() const { return bitPos_; }
    std::size_t capacityBytes() const { return capBytes_; }

    void alignToByte()
    {
        if (bitPos_ & 7) bitPos_ = (bitPos_ + 7) & ~(std::size_t)7;
    }

    void writeBit(bool value)
    {
        if (!ok_) return;
        if (bitPos_ + 1 > capBytes_ * 8) { ok_ = false; return; }
        std::size_t byteIdx = bitPos_ >> 3;
        std::size_t bitIdx = bitPos_ & 7;
        if (bitIdx == 0) data_[byteIdx] = 0;
        if (value) data_[byteIdx] |= (uint8_t)(0x80u >> bitIdx);
        ++bitPos_;
    }

    // Writes the low `count` bits of value MSB-first (count <= 32).
    void writeBits(uint32_t value, int count)
    {
        if (count <= 0) return;
        if (count > 32) count = 32;
        if (count < 32) value &= (1u << count) - 1u;
        for (int i = count - 1; i >= 0; --i)
            writeBit(((value >> i) & 1u) != 0);
    }

    void writeU8(uint8_t v)
    {
        writeBits((uint32_t)v, 8);
    }

    void writeAlignedBytes(const void* src, std::size_t len)
    {
        if (!ok_) return;
        alignToByte();
        if (!src && len > 0) { ok_ = false; return; }
        if (bitPos_ + len * 8 > capBytes_ * 8) { ok_ = false; return; }
        if (len > 0) std::memcpy(data_ + (bitPos_ >> 3), src, len);
        bitPos_ += len * 8;
    }

    void writeU16BE(uint16_t v)
    {
        alignToByte();
        uint8_t b[2] = { (uint8_t)(v >> 8), (uint8_t)(v & 0xFF) };
        writeAlignedBytes(b, 2);
    }

    void writeU24LE(uint32_t v)
    {
        alignToByte();
        uint8_t b[3] = {
            (uint8_t)(v & 0xFF),
            (uint8_t)((v >> 8) & 0xFF),
            (uint8_t)((v >> 16) & 0xFF)
        };
        writeAlignedBytes(b, 3);
    }

    void writeU24BE(uint32_t v)
    {
        alignToByte();
        uint8_t b[3] = {
            (uint8_t)((v >> 16) & 0xFF),
            (uint8_t)((v >> 8) & 0xFF),
            (uint8_t)(v & 0xFF)
        };
        writeAlignedBytes(b, 3);
    }

    void writeU32BE(uint32_t v)
    {
        alignToByte();
        uint8_t b[4] = {
            (uint8_t)((v >> 24) & 0xFF),
            (uint8_t)((v >> 16) & 0xFF),
            (uint8_t)((v >> 8) & 0xFF),
            (uint8_t)(v & 0xFF)
        };
        writeAlignedBytes(b, 4);
    }

    void writeU64BE(uint64_t v)
    {
        alignToByte();
        uint8_t b[8];
        for (int i = 0; i < 8; ++i)
            b[i] = (uint8_t)((v >> (56 - i * 8)) & 0xFF);
        writeAlignedBytes(b, 8);
    }

    // Returns pointer to the start of the buffer.  Caller must check bytePos().
    uint8_t* data() const { return data_; }

private:
    uint8_t* data_;
    std::size_t capBytes_;
    std::size_t bitPos_;
    bool ok_;
};

class BitReader {
public:
    BitReader(const uint8_t* data, std::size_t byteLen)
        : data_(data), totalBits_(data ? byteLen * 8 : 0), bitPos_(0),
          ok_(data != nullptr || byteLen == 0) {}

    void reset() { bitPos_ = 0; ok_ = true; }
    bool ok() const { return ok_; }
    std::size_t bitPos() const { return bitPos_; }
    std::size_t bitsRemaining() const
    {
        return bitPos_ <= totalBits_ ? totalBits_ - bitPos_ : 0;
    }
    std::size_t bytesRemaining() const { return bitsRemaining() / 8; }
    const uint8_t* data() const { return data_; }
    std::size_t sizeBytes() const { return totalBits_ / 8; }

    uint32_t readBit()
    {
        if (!ok_ || bitPos_ + 1 > totalBits_) { ok_ = false; return 0; }
        uint32_t bit = (data_[bitPos_ >> 3] & (0x80u >> (bitPos_ & 7))) ? 1u : 0u;
        ++bitPos_;
        return bit;
    }

    bool readBool() { return readBit() != 0; }

    uint32_t readBits(int count)
    {
        if (count <= 0) return 0;
        if (count > 32) { ok_ = false; return 0; }
        uint32_t v = 0;
        for (int i = 0; i < count; ++i)
            v = (v << 1) | readBit();
        return v;
    }

    void alignToByte()
    {
        if (bitPos_ & 7)
        {
            std::size_t next = (bitPos_ + 7) & ~(std::size_t)7;
            if (next > totalBits_) { ok_ = false; bitPos_ = totalBits_; }
            else bitPos_ = next;
        }
    }

    bool readAlignedBytes(void* dst, std::size_t len)
    {
        if (!ok_) return false;
        alignToByte();
        if (!ok_ || bitPos_ + len * 8 > totalBits_)
        {
            ok_ = false;
            return false;
        }
        if (len > 0 && dst) std::memcpy(dst, data_ + (bitPos_ >> 3), len);
        bitPos_ += len * 8;
        return true;
    }

    bool skipAligned(std::size_t len)
    {
        return readAlignedBytes(nullptr, len);
    }

    uint8_t readU8()
    {
        uint8_t b = 0;
        if (!readAlignedBytes(&b, 1)) return 0;
        return b;
    }

    uint16_t readU16BE()
    {
        uint8_t b[2] = {0, 0};
        if (!readAlignedBytes(b, 2)) return 0;
        return (uint16_t)(((uint16_t)b[0] << 8) | b[1]);
    }

    uint32_t readU24LE()
    {
        uint8_t b[3] = {0, 0, 0};
        if (!readAlignedBytes(b, 3)) return 0;
        return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16);
    }

    uint32_t readU24BE()
    {
        uint8_t b[3] = {0, 0, 0};
        if (!readAlignedBytes(b, 3)) return 0;
        return ((uint32_t)b[0] << 16) | ((uint32_t)b[1] << 8) | (uint32_t)b[2];
    }

    uint32_t readU32BE()
    {
        uint8_t b[4] = {0, 0, 0, 0};
        if (!readAlignedBytes(b, 4)) return 0;
        return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
               ((uint32_t)b[2] << 8) | (uint32_t)b[3];
    }

    uint64_t readU64BE()
    {
        uint8_t b[8] = {0};
        if (!readAlignedBytes(b, 8)) return 0;
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i)
            v = (v << 8) | (uint64_t)b[i];
        return v;
    }

private:
    const uint8_t* data_;
    std::size_t totalBits_;
    std::size_t bitPos_;
    bool ok_;
};

} // namespace net

#endif // MCPSP_NETWORK_BITSTREAM_H
