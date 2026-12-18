#ifndef MCPSP_NETWORK_RAKNET_CLIENT_H
#define MCPSP_NETWORK_RAKNET_CLIENT_H

#include "platform/network.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace net {

// Wire values match RakNet 4.036 PacketReliability (PacketPriority.h).
enum class Reliability : uint8_t {
    Unreliable = 0,
    UnreliableSequenced = 1,
    Reliable = 2,
    ReliableOrdered = 3,
    ReliableSequenced = 4,
    UnreliableWithAckReceipt = 5,
    ReliableWithAckReceipt = 6,
    ReliableOrderedWithAckReceipt = 7
};

struct PingResult {
    bool ok = false;
    int pingMs = -1;
    uint64_t serverGuid = 0;
    char appIdentifier[64] = {0}; // e.g. "MCCPP;Demo;"
    char serverName[128] = {0};
};

// Clean-room client for the RakNet 4.036 / protocol version 5 transport used
// by Minecraft Pocket Edition 0.6.0/0.6.1 (alpha protocol 9).
//
// The client is single-threaded: callers pump it with receive()/tick() or
// drive connect() synchronously.  It has no dependency on the game layer yet.
class RakNetClient {
public:
    RakNetClient();
    ~RakNetClient();

    RakNetClient(const RakNetClient&) = delete;
    RakNetClient& operator=(const RakNetClient&) = delete;

    // Unconnected Ping -> Pong discovery (also used for LAN server lists).
    bool pingServer(const char* host, uint16_t port, PingResult& out,
                    int timeoutMs = 1500);

    // Performs the RakNet protocol-5 handshake through Connected state.
    bool connect(const char* host, uint16_t port, int timeoutMs = 6000);
    void disconnect(bool notifyPeer = true);
    bool isConnected() const { return connected_; }

    // Application payloads (MCPE packet IDs >= 0x81).  MCPE game packets
    // commonly use Reliable or ReliableOrdered; both are fully supported.
    bool send(const void* data, std::size_t len,
              Reliability reliability = Reliability::ReliableOrdered,
              uint8_t orderingChannel = 0);

    // Waits up to timeoutMs for an application message.  Returns true when
    // `out` receives one; returns false on timeout or connection loss.
    bool receive(std::vector<uint8_t>& out, int timeoutMs = 100);
    void tick(int timeoutMs = 0);

    uint64_t serverGuid() const { return serverGuid_; }
    uint64_t clientGuid() const { return clientGuid_; }
    uint16_t mtu() const { return mtu_; }
    const char* lastError() const { return lastError_; }

private:
    struct SentDatagram {
        uint32_t seq;
        std::vector<uint8_t> data;
        uint64_t lastSentMs;
        int sends;
    };

    struct OrderedSlot {
        uint32_t orderingIndex;
        std::vector<uint8_t> payload;
    };

    struct SplitBucket {
        uint16_t splitId;
        uint32_t count;
        uint8_t reliability;
        uint32_t orderingIndex;
        uint8_t orderingChannel;
        uint32_t received;
        std::size_t totalBytes;
        uint64_t lastActivityMs;
        std::vector<std::vector<uint8_t> > parts;
        std::vector<bool> got;
    };

    void setError(const char* msg);
    void resetSessionState();

    int rawRecv(void* buf, std::size_t cap, int timeoutMs);
    bool rawSend(const void* buf, std::size_t len);
    void pollIncomingOnce(int timeoutMs);
    void processRawPacket(const uint8_t* data, int len);

    // Handshake helpers
    bool doOpenConnection1(uint16_t& negotiatedMtu, int remainingMs);
    bool doOpenConnection2(uint16_t mtu, int remainingMs);
    void buildConnectionRequest(std::vector<uint8_t>& out);
    bool sendAcceptedReply();
    static bool isFailureOfflineId(uint8_t id);

    // Reliable layer
    void handleDatagram(const uint8_t* data, int len);
    void handleAckOrNack(const uint8_t* data, std::size_t len, bool isAck);
    void sendAck(uint32_t seq);
    void pollSentTimers();
    bool acceptReliableIndex(uint32_t reliableIndex);
    void deliverOrQueueOrdered(uint32_t orderingIndex, uint8_t channel,
                               const std::vector<uint8_t>& payload);
    void drainOrdered(uint8_t channel);
    void dispatchCompleteMessage(uint8_t reliability, uint32_t orderingIndex,
                                 uint8_t channel, const std::vector<uint8_t>& payload);
    bool sendMessage(const void* data, std::size_t len, Reliability rel,
                     uint8_t orderingChannel);

    // Outgoing state
    Network::UdpSocket socket_;
    bool socketReady_ = false;
    bool connected_ = false;
    bool disconnectedByPeer_ = false;
    bool connectAcceptedSeen_ = false;
    uint8_t serverIp_[4] = {0, 0, 0, 0};
    uint16_t serverPort_ = 0;
    uint64_t clientGuid_ = 0;
    uint64_t serverGuid_ = 0;
    uint16_t mtu_ = 1200;
    uint32_t sendSeq_ = 0;
    uint32_t sendReliable_ = 0;
    uint32_t sendOrder_[32];
    uint16_t nextSplitId_ = 0;
    std::deque<SentDatagram> sent_;
    std::vector<uint8_t> acceptedPayload_;

    // Receive reliable layer state
    uint32_t recvReliableBase_ = 0;
    std::deque<bool> recvReliableSeen_;
    uint32_t recvOrderNext_[32];
    std::deque<OrderedSlot> orderedPending_[32];
    std::deque<std::vector<uint8_t> > inbox_;
    std::vector<SplitBucket> splits_;
    uint64_t lastReceiveMs_ = 0;
    char lastError_[128] = "";
};

} // namespace net

#endif // MCPSP_NETWORK_RAKNET_CLIENT_H
