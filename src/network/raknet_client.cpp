#include "network/raknet_client.h"
#include "network/bitstream.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace net
{
namespace
{

const uint8_t kMagic[16] = {
    0x00, 0xFF, 0xFF, 0x00, 0xFE, 0xFE, 0xFE, 0xFE,
    0xFD, 0xFD, 0xFD, 0xFD, 0x12, 0x34, 0x56, 0x78
};

const uint8_t kRakNetProtocolVersion = 5;
const uint32_t kMaxReliableWindow = 1024;
const std::size_t kMaxSentDatagrams = 128;
const std::size_t kMaxOrderedPendingPerChannel = 64;
const std::size_t kMaxSplitBuckets = 32;
const std::size_t kMaxSplitTotalBytes = 1024u * 1024u;

enum OfflineMessageId : uint8_t {
    ID_CONNECTED_PING = 0,
    ID_UNCONNECTED_PING = 1,
    ID_UNCONNECTED_PING_OPEN_CONNECTIONS = 2,
    ID_CONNECTED_PONG = 3,
    ID_DETECT_LOST_CONNECTIONS = 4,
    ID_OPEN_CONNECTION_REQUEST_1 = 5,
    ID_OPEN_CONNECTION_REPLY_1 = 6,
    ID_OPEN_CONNECTION_REQUEST_2 = 7,
    ID_OPEN_CONNECTION_REPLY_2 = 8,
    ID_CONNECTION_REQUEST = 9,
    ID_CONNECTION_REQUEST_ACCEPTED = 16,
    ID_CONNECTION_ATTEMPT_FAILED = 17,
    ID_ALREADY_CONNECTED = 18,
    ID_NEW_INCOMING_CONNECTION = 19,
    ID_NO_FREE_INCOMING_CONNECTIONS = 20,
    ID_DISCONNECTION_NOTIFICATION = 21,
    ID_CONNECTION_LOST = 22,
    ID_CONNECTION_BANNED = 23,
    ID_INVALID_PASSWORD = 24,
    ID_INCOMPATIBLE_PROTOCOL_VERSION = 25,
    ID_IP_RECENTLY_CONNECTED = 26,
    ID_UNCONNECTED_PONG = 28
};

const uint8_t kUserPacketEnum = 0x81; // RakNet 4.036 ID_USER_PACKET_ENUM

inline uint16_t readU16BE(const uint8_t* p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

inline uint64_t readU64BE(const uint8_t* p)
{
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i)
        v = (v << 8) | (uint64_t)p[i];
    return v;
}

inline void appendU8(std::vector<uint8_t>& out, uint8_t v)
{
    out.push_back(v);
}

inline void appendU16BE(std::vector<uint8_t>& out, uint16_t v)
{
    out.push_back((uint8_t)(v >> 8));
    out.push_back((uint8_t)(v & 0xFF));
}

inline void appendU24LE(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back((uint8_t)(v & 0xFF));
    out.push_back((uint8_t)((v >> 8) & 0xFF));
    out.push_back((uint8_t)((v >> 16) & 0xFF));
}

inline void appendU32BE(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back((uint8_t)((v >> 24) & 0xFF));
    out.push_back((uint8_t)((v >> 16) & 0xFF));
    out.push_back((uint8_t)((v >> 8) & 0xFF));
    out.push_back((uint8_t)(v & 0xFF));
}

inline void appendU64BE(std::vector<uint8_t>& out, uint64_t v)
{
    for (int i = 0; i < 8; ++i)
        out.push_back((uint8_t)((v >> (56 - i * 8)) & 0xFF));
}

// RakNet 4.036 SystemAddress serialization: one-byte IP version (4), the
// complemented 4-byte IPv4 address, then the port in network byte order.
inline void appendSystemAddress(std::vector<uint8_t>& out,
                                const uint8_t ip[4], uint16_t port)
{
    out.push_back(4);
    out.push_back((uint8_t)~ip[0]);
    out.push_back((uint8_t)~ip[1]);
    out.push_back((uint8_t)~ip[2]);
    out.push_back((uint8_t)~ip[3]);
    appendU16BE(out, port);
}

inline bool skipSystemAddress(BitReader& r)
{
    uint8_t ver = r.readU8();
    if (!r.ok() || ver != 4) return false;
    return r.skipAligned(6);
}

inline uint64_t makeClientGuid()
{
    static uint32_t counter = 0;
    uint64_t t = Network::nowUs();
    uint64_t x = 0x4D43504545505332ULL; // "MCPEEPS2"
    x ^= t * 0x9E3779B97F4A7C15ULL;
    x ^= ((uint64_t)(++counter) << 32);
    x ^= (x >> 29) * 0xBF58476D1CE4E5B9ULL;
    if (x == 0) x = 0x4F43485053320001ULL;
    return x;
}

inline bool isReliableType(uint8_t rel)
{
    return rel == 2 || rel == 3 || rel == 4 || rel == 6 || rel == 7;
}

inline bool isOrderedType(uint8_t rel)
{
    return rel == 1 || rel == 3 || rel == 4 || rel == 7;
}

inline uint8_t normalizeReliability(Reliability rel)
{
    switch ((uint8_t)rel)
    {
        case 0: return 0; // UNRELIABLE
        case 5: return 0; // UNRELIABLE_WITH_ACK_RECEIPT -> base
        case 2:
        case 6: return 2; // RELIABLE (+ receipt variant)
        case 3:
        case 7: return 3; // RELIABLE_ORDERED (+ receipt variant)
        case 1:
        case 4: return 3; // sequenced variants are not used by MCPE packets
        default: return 0;
    }
}

inline void copyCString(char* dst, std::size_t cap, const char* src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    std::size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

} // namespace

RakNetClient::RakNetClient()
{
    memset(sendOrder_, 0, sizeof(sendOrder_));
    memset(recvOrderNext_, 0, sizeof(recvOrderNext_));
}

RakNetClient::~RakNetClient()
{
    disconnect(false);
}

void RakNetClient::setError(const char* msg)
{
    snprintf(lastError_, sizeof(lastError_), "%s", msg ? msg : "");
    lastError_[sizeof(lastError_) - 1] = '\0';
}

void RakNetClient::resetSessionState()
{
    connected_ = false;
    disconnectedByPeer_ = false;
    connectAcceptedSeen_ = false;
    serverGuid_ = 0;
    mtu_ = 1200;
    sendSeq_ = 0;
    sendReliable_ = 0;
    memset(sendOrder_, 0, sizeof(sendOrder_));
    nextSplitId_ = 0;
    sent_.clear();
    acceptedPayload_.clear();
    recvReliableBase_ = 0;
    recvReliableSeen_.clear();
    memset(recvOrderNext_, 0, sizeof(recvOrderNext_));
    for (int i = 0; i < 32; ++i) orderedPending_[i].clear();
    inbox_.clear();
    splits_.clear();
    lastReceiveMs_ = 0;
    setError("");
}

int RakNetClient::rawRecv(void* buf, std::size_t cap, int timeoutMs)
{
    if (!socketReady_ || !socket_.isOpen()) return 0;
    return socket_.recv(buf, cap, timeoutMs);
}

bool RakNetClient::rawSend(const void* buf, std::size_t len)
{
    if (!socketReady_ || !socket_.isOpen()) return false;
    int r = socket_.send(buf, len);
    return r == (int)len;
}

bool RakNetClient::isFailureOfflineId(uint8_t id)
{
    switch (id)
    {
        case ID_CONNECTION_ATTEMPT_FAILED:
        case ID_ALREADY_CONNECTED:
        case ID_NO_FREE_INCOMING_CONNECTIONS:
        case ID_CONNECTION_BANNED:
        case ID_INVALID_PASSWORD:
        case ID_INCOMPATIBLE_PROTOCOL_VERSION:
        case ID_IP_RECENTLY_CONNECTED:
            return true;
        default:
            return false;
    }
}

// ---------------------------------------------------------------------------
// Unconnected ping / server discovery
// ---------------------------------------------------------------------------

bool RakNetClient::pingServer(const char* host, uint16_t port, PingResult& out,
                              int timeoutMs)
{
    out = PingResult();
    socket_.close();
    socketReady_ = false;
    if (!socket_.open()) return false;
    if (!socket_.connect(host, port))
    {
        socket_.close();
        return false;
    }

    uint8_t ping[25];
    memset(ping, 0, sizeof(ping));
    ping[0] = ID_UNCONNECTED_PING;
    uint64_t sendTime = Network::nowMs();
    for (int i = 0; i < 8; ++i)
        ping[1 + i] = (uint8_t)((sendTime >> (56 - i * 8)) & 0xFF);
    memcpy(ping + 9, kMagic, 16);

    const uint64_t start = Network::nowMs();
    const uint64_t deadline = start + (uint64_t)(timeoutMs > 0 ? timeoutMs : 1500);
    uint64_t nextSend = start;
    uint8_t buf[2048];
    bool ok = false;

    while (Network::nowMs() < deadline)
    {
        uint64_t now = Network::nowMs();
        if (now >= nextSend)
        {
            socket_.send(ping, sizeof(ping));
            nextSend = now + 250;
        }
        int n = socket_.recv(buf, sizeof(buf), 50);
        if (n <= 0) continue;
        if (n >= 33 && buf[0] == ID_UNCONNECTED_PONG &&
            memcmp(buf + 17, kMagic, 16) == 0)
        {
            out.ok = true;
            out.pingMs = (int)(Network::nowMs() - start);
            out.serverGuid = readU64BE(buf + 9);
            if (n >= 35)
            {
                uint16_t strLen = readU16BE(buf + 33);
                if (35u + (unsigned)strLen <= (unsigned)n)
                {
                    char raw[256];
                    size_t copyLen = strLen < sizeof(raw) - 1 ? strLen : sizeof(raw) - 1;
                    memcpy(raw, buf + 35, copyLen);
                    raw[copyLen] = '\0';
                    const char* first = strchr(raw, ';');
                    const char* second = first ? strchr(first + 1, ';') : nullptr;
                    if (first && second && strncmp(raw, "MCCPP;", 6) == 0)
                    {
                        size_t prefixLen = (size_t)(second - raw + 1);
                        if (prefixLen >= sizeof(out.appIdentifier))
                            prefixLen = sizeof(out.appIdentifier) - 1;
                        memcpy(out.appIdentifier, raw, prefixLen);
                        out.appIdentifier[prefixLen] = '\0';
                        snprintf(out.serverName, sizeof(out.serverName), "%s", second + 1);
                    }
                    else
                    {
                        copyCString(out.appIdentifier, sizeof(out.appIdentifier), raw);
                        copyCString(out.serverName, sizeof(out.serverName), raw);
                    }
                }
            }
            ok = true;
            break;
        }
    }

    socket_.close();
    socketReady_ = false;
    return ok;
}

// ---------------------------------------------------------------------------
// Connection handshake
// ---------------------------------------------------------------------------

bool RakNetClient::doOpenConnection1(uint16_t& negotiatedMtu, int remainingMs)
{
    static const uint16_t kMtuCandidates[3] = { 1200, 576, 1492 };
    const uint64_t deadline = Network::nowMs() +
        (uint64_t)(remainingMs > 0 ? remainingMs : 1000);
    uint8_t pkt[1500];
    uint8_t rx[2048];

    for (int ci = 0; ci < 3; ++ci)
    {
        uint16_t mtu = kMtuCandidates[ci];
        std::size_t sendLen = (std::size_t)mtu - 28u;
        if (sendLen < 18u || sendLen > sizeof(pkt)) continue;
        memset(pkt, 0, sendLen);
        pkt[0] = ID_OPEN_CONNECTION_REQUEST_1;
        memcpy(pkt + 1, kMagic, 16);
        pkt[17] = kRakNetProtocolVersion;

        for (int attempt = 0; attempt < 2; ++attempt)
        {
            if (Network::nowMs() >= deadline) return false;
            socket_.send(pkt, sendLen);
            uint64_t attemptDeadline = Network::nowMs() + 400;
            if (attemptDeadline > deadline) attemptDeadline = deadline;
            while (Network::nowMs() < attemptDeadline)
            {
                int n = socket_.recv(rx, sizeof(rx), 50);
                if (n <= 0) continue;
                if (rx[0] == ID_OPEN_CONNECTION_REPLY_1)
                {
                    if (n < 28 || memcmp(rx + 1, kMagic, 16) != 0)
                        continue;
                    serverGuid_ = readU64BE(rx + 17);
                    if (rx[25] != 0)
                    {
                        setError("server requires RakNet security (unsupported)");
                        return false;
                    }
                    uint16_t serverMtu = readU16BE(rx + 26);
                    if (serverMtu >= 576 && serverMtu <= 1492) negotiatedMtu = serverMtu;
                    else negotiatedMtu = mtu;
                    return true;
                }
                if (rx[0] == ID_INCOMPATIBLE_PROTOCOL_VERSION)
                {
                    char msg[64];
                    snprintf(msg, sizeof(msg), "incompatible RakNet protocol (server=%u)",
                             (unsigned)(n >= 2 ? rx[1] : 0));
                    setError(msg);
                    return false;
                }
                if (isFailureOfflineId(rx[0]))
                {
                    setError("connection attempt rejected");
                    return false;
                }
            }
        }
    }
    setError("RakNet open connection request 1 timed out");
    return false;
}

bool RakNetClient::doOpenConnection2(uint16_t mtu, int remainingMs)
{
    std::vector<uint8_t> req;
    req.reserve(40);
    appendU8(req, ID_OPEN_CONNECTION_REQUEST_2);
    req.insert(req.end(), kMagic, kMagic + 16);
    appendSystemAddress(req, serverIp_, serverPort_);
    appendU16BE(req, mtu);
    appendU64BE(req, clientGuid_);

    const uint64_t deadline = Network::nowMs() +
        (uint64_t)(remainingMs > 0 ? remainingMs : 1000);
    uint8_t rx[2048];
    for (int attempt = 0; attempt < 3; ++attempt)
    {
        if (Network::nowMs() >= deadline) break;
        socket_.send(req.data(), req.size());
        uint64_t attemptDeadline = Network::nowMs() + 500;
        if (attemptDeadline > deadline) attemptDeadline = deadline;
        while (Network::nowMs() < attemptDeadline)
        {
            int n = socket_.recv(rx, sizeof(rx), 50);
            if (n <= 0) continue;
            if (rx[0] == ID_OPEN_CONNECTION_REPLY_2)
            {
                if (n < 35 || memcmp(rx + 1, kMagic, 16) != 0)
                    continue;
                serverGuid_ = readU64BE(rx + 17);
                // offset 25: binding SystemAddress (7 bytes IPv4), 32: MTU
                uint16_t serverMtu = readU16BE(rx + 32);
                if (serverMtu >= 576 && serverMtu <= 1492) mtu_ = serverMtu;
                else mtu_ = mtu;
                bool requiresSecurity = (rx[34] & 0x80) != 0;
                if (requiresSecurity)
                {
                    setError("server requires RakNet security (unsupported)");
                    return false;
                }
                return true;
            }
            if (isFailureOfflineId(rx[0]))
            {
                setError("RakNet open connection request 2 rejected");
                return false;
            }
        }
    }
    setError("RakNet open connection request 2 timed out");
    return false;
}

void RakNetClient::buildConnectionRequest(std::vector<uint8_t>& out)
{
    out.clear();
    out.reserve(18);
    appendU8(out, ID_CONNECTION_REQUEST);
    appendU64BE(out, clientGuid_);
    appendU64BE(out, Network::nowMs());
    appendU8(out, 0); // security/password length: none
}

bool RakNetClient::sendAcceptedReply()
{
    if (acceptedPayload_.size() < 1 + 7 + 2 + 70 + 16)
    {
        setError("malformed ConnectionRequestAccepted packet");
        return false;
    }
    BitReader r(acceptedPayload_.data() + 1, acceptedPayload_.size() - 1);
    if (!skipSystemAddress(r)) return false;
    (void)r.readU16BE(); // systemIndex
    for (int i = 0; i < 10; ++i)
    {
        if (!skipSystemAddress(r)) return false;
    }
    uint64_t sendPingTime = r.readU64BE();
    (void)sendPingTime;
    uint64_t sendPongTime = r.readU64BE();
    if (!r.ok()) return false;

    static const uint8_t zeroIp[4] = { 0, 0, 0, 0 };
    std::vector<uint8_t> out;
    out.reserve(94);
    appendU8(out, ID_NEW_INCOMING_CONNECTION);
    appendSystemAddress(out, serverIp_, serverPort_);
    for (int i = 0; i < 10; ++i)
        appendSystemAddress(out, zeroIp, 0);
    appendU64BE(out, sendPongTime);
    appendU64BE(out, Network::nowMs());
    return sendMessage(out.data(), out.size(), Reliability::ReliableOrdered, 0);
}

bool RakNetClient::connect(const char* host, uint16_t port, int timeoutMs)
{
    if (!host || !*host || port == 0)
    {
        setError("invalid server address");
        return false;
    }

    disconnect(false);
    socket_.close();
    socketReady_ = false;

    uint8_t ip[4];
    if (!Network::resolveIPv4(host, ip))
    {
        setError("hostname resolution failed");
        return false;
    }
    memcpy(serverIp_, ip, 4);
    serverPort_ = port;

    if (!socket_.open())
    {
        setError("UDP socket open failed");
        return false;
    }
    if (!socket_.connect(host, port))
    {
        setError("UDP connect failed");
        socket_.close();
        return false;
    }
    resetSessionState();
    clientGuid_ = makeClientGuid();
    socketReady_ = true;
    const uint64_t start = Network::nowMs();
    const uint64_t deadline = start + (uint64_t)(timeoutMs > 0 ? timeoutMs : 6000);

    auto remainingMs = [&]() -> int
    {
        uint64_t now = Network::nowMs();
        if (now >= deadline) return 0;
        uint64_t rem = deadline - now;
        return rem > 60000 ? 60000 : (int)rem;
    };

    uint16_t negotiatedMtu = 1200;
    if (!doOpenConnection1(negotiatedMtu, remainingMs()))
    {
        socket_.close();
        socketReady_ = false;
        return false;
    }
    if (!doOpenConnection2(negotiatedMtu, remainingMs()))
    {
        socket_.close();
        socketReady_ = false;
        return false;
    }

    std::vector<uint8_t> creq;
    buildConnectionRequest(creq);
    if (!sendMessage(creq.data(), creq.size(), Reliability::Reliable, 0))
    {
        socket_.close();
        socketReady_ = false;
        return false;
    }

    uint8_t rx[2048];
    while (!connectAcceptedSeen_ && !disconnectedByPeer_)
    {
        int rem = remainingMs();
        if (rem <= 0)
        {
            setError("RakNet connection request timed out");
            break;
        }
        int slice = rem < 50 ? rem : 50;
        int n = rawRecv(rx, sizeof(rx), slice);
        if (n > 0)
        {
            if (rx[0] & 0x80)
                handleDatagram(rx, n);
            else if (rx[0] == ID_OPEN_CONNECTION_REPLY_2)
                continue; // duplicate handshake reply
            else if (isFailureOfflineId(rx[0]))
            {
                setError("RakNet connection request rejected");
                break;
            }
        }
        pollSentTimers();
    }

    if (!connectAcceptedSeen_ || disconnectedByPeer_)
    {
        if (lastError_[0] == '\0')
            setError("RakNet connection attempt failed");
        socket_.close();
        socketReady_ = false;
        return false;
    }

    if (!sendAcceptedReply())
    {
        socket_.close();
        socketReady_ = false;
        return false;
    }
    connected_ = true;
    return true;
}

void RakNetClient::disconnect(bool notifyPeer)
{
    if (notifyPeer && connected_ && socketReady_ && !disconnectedByPeer_)
    {
        uint8_t id = ID_DISCONNECTION_NOTIFICATION;
        sendMessage(&id, 1, Reliability::ReliableOrdered, 0);
        Network::sleepMs(10);
    }
    connected_ = false;
    socketReady_ = false;
    socket_.close();
}

// ---------------------------------------------------------------------------
// Reliability layer output
// ---------------------------------------------------------------------------

bool RakNetClient::sendMessage(const void* data, std::size_t len, Reliability rel,
                               uint8_t orderingChannel)
{
    if (!socketReady_ || !socket_.isOpen())
    {
        setError("socket is not connected");
        return false;
    }
    if (!data || len == 0) return false;

    uint8_t effective = normalizeReliability(rel);
    const std::size_t udpLimit = (mtu_ > 64) ? (std::size_t)mtu_ - 28u : 548u;
    std::size_t maxChunk = udpLimit > 96u ? udpLimit - 64u : 400u;
    if (maxChunk > 8191u) maxChunk = 8191u; // bit length field is 16-bit bits
    if (maxChunk < 128u) maxChunk = 128u;

    const uint8_t* bytes = (const uint8_t*)data;
    bool hasSplit = len > maxChunk;
    // Split parts cannot be unreliable: promote like RakNet's Send() does.
    if (hasSplit && effective == 0) effective = 2;
    bool reliable = (effective == 2 || effective == 3);
    bool ordered = (effective == 3);
    if (ordered && orderingChannel >= 32)
    {
        setError("invalid ordering channel");
        return false;
    }

    uint32_t orderingIndex = 0;
    if (ordered)
    {
        orderingIndex = sendOrder_[orderingChannel] & 0xFFFFFFu;
        sendOrder_[orderingChannel] = (sendOrder_[orderingChannel] + 1u) & 0xFFFFFFu;
    }

    uint32_t splitCount = hasSplit
        ? (uint32_t)((len + maxChunk - 1u) / maxChunk) : 1u;
    uint16_t splitId = hasSplit ? nextSplitId_++ : 0;

    uint8_t frameBuf[1600];
    for (uint32_t part = 0; part < splitCount; ++part)
    {
        std::size_t offset = (std::size_t)part * maxChunk;
        std::size_t partLen = len - offset;
        if (partLen > maxChunk) partLen = maxChunk;

        BitWriter bw(frameBuf, sizeof(frameBuf));
        uint8_t flags = (uint8_t)((effective << 5) | (hasSplit ? 0x10u : 0u));
        bw.writeU8(flags);
        bw.writeU16BE((uint16_t)(partLen * 8u));
        if (reliable)
        {
            uint32_t ridx = sendReliable_ & 0xFFFFFFu;
            sendReliable_ = (sendReliable_ + 1u) & 0xFFFFFFu;
            bw.writeU24LE(ridx);
        }
        if (ordered)
        {
            bw.writeU24LE(orderingIndex);
            bw.writeU8(orderingChannel);
        }
        if (hasSplit)
        {
            bw.writeU32BE(splitCount);
            bw.writeU16BE(splitId);
            bw.writeU32BE(part);
        }
        bw.writeAlignedBytes(bytes + offset, partLen);
        if (!bw.ok()) return false;

        std::vector<uint8_t> dgram;
        dgram.reserve(4 + bw.bytePos());
        uint32_t seq = sendSeq_ & 0xFFFFFFu;
        sendSeq_ = (sendSeq_ + 1u) & 0xFFFFFFu;
        appendU8(dgram, 0x80); // valid, not ACK/NAK, no flags
        appendU24LE(dgram, seq);
        dgram.insert(dgram.end(), frameBuf, frameBuf + bw.bytePos());

        if (!reliable)
        {
            rawSend(dgram.data(), dgram.size());
            continue;
        }

        SentDatagram sd;
        sd.seq = seq;
        sd.data = dgram;
        uint64_t now = Network::nowMs();
        sd.lastSentMs = now;
        sd.sends = 1;
        sent_.push_back(sd);
        while (sent_.size() > kMaxSentDatagrams) sent_.pop_front();

        if (!rawSend(dgram.data(), dgram.size()))
        {
            // lwIP can report EHOSTUNREACH while ARP/DEV9 is still coming up;
            // keep the datagram in the retry queue instead of failing here.
            sent_.back().lastSentMs = now - 750;
        }
    }
    return true;
}

bool RakNetClient::send(const void* data, std::size_t len,
                        Reliability reliability, uint8_t orderingChannel)
{
    return sendMessage(data, len, reliability, orderingChannel);
}

// ---------------------------------------------------------------------------
// Reliability layer input
// ---------------------------------------------------------------------------

bool RakNetClient::acceptReliableIndex(uint32_t reliableIndex)
{
    uint32_t idx = reliableIndex & 0xFFFFFFu;
    uint32_t diff = (idx - recvReliableBase_) & 0xFFFFFFu;

    // recvReliableSeen_[i] always corresponds to recvReliableBase_ + i.
    // Once the base index arrives, advance it and pop the consumed slot;
    // leading slots that were already received out of order are consumed too.
    if (diff == 0)
    {
        recvReliableBase_ = (recvReliableBase_ + 1u) & 0xFFFFFFu;
        if (!recvReliableSeen_.empty()) recvReliableSeen_.pop_front();
        while (!recvReliableSeen_.empty() && recvReliableSeen_.front())
        {
            recvReliableSeen_.pop_front();
            recvReliableBase_ = (recvReliableBase_ + 1u) & 0xFFFFFFu;
        }
        return true;
    }
    if (diff > 0x7FFFFFu) return false; // behind window / duplicate
    if (diff > kMaxReliableWindow) return false;
    if (recvReliableSeen_.size() <= diff)
        recvReliableSeen_.resize(diff + 1u, false);
    if (recvReliableSeen_[diff]) return false;
    recvReliableSeen_[diff] = true;
    return true;
}

void RakNetClient::deliverOrQueueOrdered(uint32_t orderingIndex, uint8_t channel,
                                         const std::vector<uint8_t>& payload)
{
    if (channel >= 32) return;
    uint32_t next = recvOrderNext_[channel] & 0xFFFFFFu;
    orderingIndex &= 0xFFFFFFu;
    if (orderingIndex == next)
    {
        dispatchCompleteMessage(3, orderingIndex, channel, payload);
        recvOrderNext_[channel] = (next + 1u) & 0xFFFFFFu;
        drainOrdered(channel);
        return;
    }
    uint32_t diff = (orderingIndex - next) & 0xFFFFFFu;
    if (diff > 0x7FFFFFu) return; // old duplicate
    std::deque<OrderedSlot>& q = orderedPending_[channel];
    if (q.size() >= kMaxOrderedPendingPerChannel) return;
    for (std::size_t i = 0; i < q.size(); ++i)
    {
        if ((q[i].orderingIndex & 0xFFFFFFu) == orderingIndex) return;
    }
    OrderedSlot slot;
    slot.orderingIndex = orderingIndex;
    slot.payload = payload;
    q.push_back(slot);
}

void RakNetClient::drainOrdered(uint8_t channel)
{
    if (channel >= 32) return;
    std::deque<OrderedSlot>& q = orderedPending_[channel];
    for (;;)
    {
        uint32_t next = recvOrderNext_[channel] & 0xFFFFFFu;
        bool found = false;
        for (std::size_t i = 0; i < q.size(); ++i)
        {
            if ((q[i].orderingIndex & 0xFFFFFFu) == next)
            {
                OrderedSlot slot = q[i];
                q.erase(q.begin() + (std::ptrdiff_t)i);
                dispatchCompleteMessage(3, next, channel, slot.payload);
                recvOrderNext_[channel] = (next + 1u) & 0xFFFFFFu;
                found = true;
                break;
            }
        }
        if (!found) break;
    }
}

void RakNetClient::dispatchCompleteMessage(uint8_t reliability,
                                           uint32_t orderingIndex,
                                           uint8_t channel,
                                           const std::vector<uint8_t>& payload)
{
    (void)reliability; (void)orderingIndex; (void)channel;
    if (payload.empty()) return;
    uint8_t id = payload[0];

    if (id == ID_CONNECTION_REQUEST_ACCEPTED)
    {
        acceptedPayload_ = payload;
        connectAcceptedSeen_ = true;
        return;
    }
    if (id == ID_NEW_INCOMING_CONNECTION) return;
    if (id == ID_CONNECTED_PING)
    {
        if (payload.size() >= 9)
        {
            uint8_t pong[17];
            pong[0] = ID_CONNECTED_PONG;
            memcpy(pong + 1, payload.data() + 1, 8);
            uint64_t now = Network::nowMs();
            for (int i = 0; i < 8; ++i)
                pong[9 + i] = (uint8_t)((now >> (56 - i * 8)) & 0xFF);
            sendMessage(pong, sizeof(pong), Reliability::Unreliable, 0);
        }
        return;
    }
    if (id == ID_CONNECTED_PONG || id == ID_DETECT_LOST_CONNECTIONS) return;
    if (id == ID_DISCONNECTION_NOTIFICATION || id == ID_CONNECTION_LOST)
    {
        disconnectedByPeer_ = true;
        connected_ = false;
        return;
    }
    if (id >= kUserPacketEnum)
    {
        inbox_.push_back(payload);
        return;
    }
    // Unknown internal RakNet message IDs are ignored.
}

void RakNetClient::sendAck(uint32_t seq)
{
    uint8_t ack[7];
    ack[0] = 0xC0; // valid, ACK, hasBAndAS=0
    ack[1] = 0x00;
    ack[2] = 0x01; // count = 1 (u16 BE)
    ack[3] = 0x01; // minEqualsMax
    ack[4] = (uint8_t)(seq & 0xFF);
    ack[5] = (uint8_t)((seq >> 8) & 0xFF);
    ack[6] = (uint8_t)((seq >> 16) & 0xFF);
    rawSend(ack, sizeof(ack));
}

void RakNetClient::handleAckOrNack(const uint8_t* data, std::size_t len, bool isAck)
{
    if (!data || len < 4) return;
    std::size_t offset = 1;
    if (isAck && (data[0] & 0x20u))
        offset += 4; // optional float AS after hasBAndAS bit
    if (offset >= len) return;

    BitReader r(data + offset, len - offset);
    uint16_t count = r.readU16BE();
    if (!r.ok() || count > 1024) return;
    for (uint16_t i = 0; i < count; ++i)
    {
        uint8_t minEqualsMax = r.readU8();
        uint32_t minSeq = r.readU24LE();
        uint32_t maxSeq = minSeq;
        if (!minEqualsMax) maxSeq = r.readU24LE();
        if (!r.ok()) return;
        if (maxSeq < minSeq) continue;
        if (isAck)
        {
            for (std::deque<SentDatagram>::iterator it = sent_.begin(); it != sent_.end(); )
            {
                if (it->seq >= minSeq && it->seq <= maxSeq) it = sent_.erase(it);
                else ++it;
            }
        }
        else
        {
            uint64_t now = Network::nowMs();
            for (std::size_t j = 0; j < sent_.size(); ++j)
            {
                if (sent_[j].seq >= minSeq && sent_[j].seq <= maxSeq)
                {
                    rawSend(sent_[j].data.data(), sent_[j].data.size());
                    sent_[j].lastSentMs = now;
                    sent_[j].sends++;
                }
            }
        }
    }
}

void RakNetClient::handleDatagram(const uint8_t* data, int len)
{
    if (!data || len < 4) return;
    uint8_t header = data[0];
    if ((header & 0x80u) == 0) return;
    bool isAck = (header & 0x40u) != 0;
    bool isNak = !isAck && (header & 0x20u) != 0;
    if (isAck || isNak)
    {
        handleAckOrNack(data, (std::size_t)len, isAck);
        return;
    }

    lastReceiveMs_ = Network::nowMs();
    BitReader r(data, (std::size_t)len);
    (void)r.readBit(); // valid
    (void)r.readBit(); // isACK = 0
    (void)r.readBit(); // isNAK = 0
    (void)r.readBit(); // isPacketPair
    (void)r.readBit(); // isContinuousSend
    (void)r.readBit(); // needsBAndAs
    r.alignToByte();
    uint32_t seq = r.readU24LE();
    if (!r.ok()) return;

    sendAck(seq);

    while (r.ok() && r.bitsRemaining() >= 24)
    {
        uint8_t flags = r.readU8();
        if (!r.ok()) break;
        uint8_t rel = (uint8_t)((flags >> 5) & 7u);
        bool hasSplit = (flags & 0x10u) != 0;
        uint16_t bitLen = r.readU16BE();
        if (!r.ok() || bitLen == 0) break;

        bool reliable = isReliableType(rel);
        bool sequenced = (rel == 1 || rel == 4);
        bool ordered = isOrderedType(rel);
        uint32_t reliableIdx = 0;
        if (reliable) reliableIdx = r.readU24LE();
        if (sequenced)
        {
            uint32_t seqIdx = r.readU24LE();
            (void)seqIdx;
        }
        uint32_t orderingIdx = 0;
        uint8_t channel = 0;
        if (ordered)
        {
            orderingIdx = r.readU24LE();
            channel = r.readU8();
        }
        uint32_t splitCount = 0, splitIndex = 0;
        uint16_t splitId = 0;
        if (hasSplit)
        {
            splitCount = r.readU32BE();
            splitId = r.readU16BE();
            splitIndex = r.readU32BE();
        }
        if (!r.ok() || channel >= 32) break;

        std::size_t payloadBytes = ((std::size_t)bitLen + 7u) / 8u;
        if (payloadBytes == 0 || payloadBytes > 8191u) break;
        if (r.bitsRemaining() < payloadBytes * 8u) break;
        std::vector<uint8_t> payload(payloadBytes);
        if (!r.readAlignedBytes(payload.data(), payloadBytes)) break;

        if (reliable && (rel == 2 || rel == 3 || rel == 4))
        {
            if (!acceptReliableIndex(reliableIdx)) continue;
        }

        if (hasSplit)
        {
            if (splitCount == 0 || splitCount > 512 || splitIndex >= splitCount) continue;
            std::size_t bucketIdx = splits_.size();
            for (std::size_t i = 0; i < splits_.size(); ++i)
            {
                if (splits_[i].splitId == splitId) { bucketIdx = i; break; }
            }
            if (bucketIdx < splits_.size() &&
                (splits_[bucketIdx].count != splitCount ||
                 splits_[bucketIdx].reliability != rel ||
                 splits_[bucketIdx].orderingIndex != orderingIdx ||
                 splits_[bucketIdx].orderingChannel != channel))
            {
                splits_.erase(splits_.begin() + (std::ptrdiff_t)bucketIdx);
                bucketIdx = splits_.size();
            }
            if (bucketIdx == splits_.size())
            {
                if (splits_.size() >= kMaxSplitBuckets)
                    splits_.erase(splits_.begin());
                SplitBucket nb;
                nb.splitId = splitId;
                nb.count = splitCount;
                nb.reliability = rel;
                nb.orderingIndex = orderingIdx;
                nb.orderingChannel = channel;
                nb.received = 0;
                nb.totalBytes = 0;
                nb.lastActivityMs = Network::nowMs();
                nb.parts.resize(splitCount);
                nb.got.resize(splitCount, false);
                splits_.push_back(nb);
                bucketIdx = splits_.size() - 1u;
            }
            std::size_t totalBytes = 0;
            for (std::size_t i = 0; i < splits_.size(); ++i)
                totalBytes += splits_[i].totalBytes;
            if (totalBytes + payloadBytes > kMaxSplitTotalBytes)
            {
                // Bounded memory: drop the oldest incomplete reassembly bucket.
                splits_.erase(splits_.begin());
                continue;
            }
            SplitBucket& bucket = splits_[bucketIdx];
            if (!bucket.got[splitIndex])
            {
                bucket.parts[splitIndex] = payload;
                bucket.got[splitIndex] = true;
                bucket.received++;
                bucket.totalBytes += payloadBytes;
                bucket.lastActivityMs = Network::nowMs();
            }
            if (bucket.received == bucket.count)
            {
                std::vector<uint8_t> merged;
                merged.reserve(bucket.totalBytes);
                for (uint32_t i = 0; i < bucket.count; ++i)
                    merged.insert(merged.end(), bucket.parts[i].begin(), bucket.parts[i].end());
                uint8_t brel = bucket.reliability;
                uint32_t border = bucket.orderingIndex;
                uint8_t bch = bucket.orderingChannel;
                splits_.erase(splits_.begin() + (std::ptrdiff_t)bucketIdx);
                if (brel == 3)
                    deliverOrQueueOrdered(border, bch, merged);
                else
                    dispatchCompleteMessage(brel, border, bch, merged);
            }
            continue;
        }

        if (rel == 3)
            deliverOrQueueOrdered(orderingIdx, channel, payload);
        else
            dispatchCompleteMessage(rel, orderingIdx, channel, payload);
    }
}

void RakNetClient::pollSentTimers()
{
    uint64_t now = Network::nowMs();
    for (std::size_t i = 0; i < sent_.size(); ++i)
    {
        SentDatagram& sd = sent_[i];
        if (sd.sends < 8 && now >= sd.lastSentMs + 1000)
        {
            rawSend(sd.data.data(), sd.data.size());
            sd.lastSentMs = now;
            sd.sends++;
        }
    }
}

void RakNetClient::processRawPacket(const uint8_t* data, int len)
{
    if (!data || len <= 0) return;
    if ((data[0] & 0x80u) != 0)
        handleDatagram(data, len);
}

void RakNetClient::pollIncomingOnce(int timeoutMs)
{
    uint8_t buf[2048];
    int n = rawRecv(buf, sizeof(buf), timeoutMs);
    if (n > 0) processRawPacket(buf, n);
    pollSentTimers();
}

void RakNetClient::tick(int timeoutMs)
{
    if (!socketReady_) return;
    pollIncomingOnce(timeoutMs);
}

bool RakNetClient::receive(std::vector<uint8_t>& out, int timeoutMs)
{
    out.clear();
    if (!inbox_.empty())
    {
        out.swap(inbox_.front());
        inbox_.pop_front();
        return true;
    }
    if (!socketReady_) return false;

    uint64_t deadline = Network::nowMs() + (uint64_t)(timeoutMs > 0 ? timeoutMs : 0);
    for (;;)
    {
        int slice = 0;
        if (timeoutMs > 0)
        {
            uint64_t now = Network::nowMs();
            if (now >= deadline) return false;
            uint64_t rem = deadline - now;
            slice = rem > 50 ? 50 : (int)rem;
        }
        tick(slice);
        if (!inbox_.empty())
        {
            out.swap(inbox_.front());
            inbox_.pop_front();
            return true;
        }
        if (disconnectedByPeer_ || !socketReady_) return false;
        if (timeoutMs <= 0) return false;
    }
}

} // namespace net
