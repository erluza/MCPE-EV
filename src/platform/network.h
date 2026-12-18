#ifndef MCPSP_PLATFORM_NETWORK_H
#define MCPSP_PLATFORM_NETWORK_H

#include <cstddef>
#include <cstdint>

// PS2 UDP/network transport layer.
//
// The EE-side lwIP stack (PS2SDK ps2ip + netman) is initialised lazily on the
// first socket use.  On PS2 the setup loads DEV9/NETMAN/SMAP IRX modules from
// embedded buffers, enables DHCP and waits briefly for the lease.  Network
// init/connect runs from the main game loop because SIF-backed IOP calls must
// stay on one thread; per-frame receives yield briefly so NETMAN/lwIP worker
// threads can deliver incoming packets.
namespace Network {

bool initialize();
bool isReady();
void shutdown();

uint64_t nowUs();
uint64_t nowMs();
void sleepUs(unsigned int us);
void sleepMs(unsigned int ms);

// Parses a dotted IPv4 literal or resolves a hostname using the active stack.
// outIp receives four bytes in network order.
bool resolveIPv4(const char* host, uint8_t outIp[4]);

class UdpSocket {
public:
    UdpSocket();
    ~UdpSocket();

    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    bool open();
    void close();
    bool isOpen() const { return fd_ >= 0; }

    bool connect(const char* host, uint16_t port);
    bool setBroadcast(bool enabled);

    int send(const void* data, std::size_t len);
    int sendTo(const void* data, std::size_t len,
               const uint8_t ip[4], uint16_t port);
    int sendTo(const void* data, std::size_t len,
               const char* host, uint16_t port);

    // timeoutMs == 0 performs a single non-blocking poll (returns 0 when no
    // datagram is ready).  Positive values poll every 2 ms until the timeout.
    int recv(void* data, std::size_t cap, int timeoutMs);
    int recvFrom(void* data, std::size_t cap,
                 uint8_t outIp[4], uint16_t* outPort, int timeoutMs);

private:
    int fd_;
};

} // namespace Network

#endif // MCPSP_PLATFORM_NETWORK_H
