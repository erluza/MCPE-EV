#include "platform/network.h"

#include <cerrno>
#include <cstdio>
#include <cstring>

#if defined(PLATFORM_PS2) || defined(__PS2__)
// ps2ip.h must come before any header that pulls in sys/socket.h: it enables
// the ps2ip_getconfig/ps2ip_setconfig aliases used by the EE lwIP glue.
extern "C" {
#include <ps2ip.h>
}
#include <arpa/inet.h>
#include <netdb.h>
#include <loadfile.h>
#include <sifrpc.h>
#include <kernel.h>
#include <unistd.h>
#include "platform/compat/ps2_net_irx_embedded.inc"

extern "C" void ps2InitIop(void);
extern "C" int sceKernelDelayThread(unsigned int microseconds);
extern "C" uint64_t sceKernelGetSystemTimeWide(void);
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <time.h>
#endif

namespace Network
{
namespace
{

bool s_attempted = false;
bool s_ready = false;
char s_lastError[128] = "";
#if defined(PLATFORM_PS2) || defined(__PS2__)
uint8_t s_localIp[4] = {0, 0, 0, 0};
#endif

void setError(const char* msg)
{
    snprintf(s_lastError, sizeof(s_lastError), "%s", msg ? msg : "");
    s_lastError[sizeof(s_lastError) - 1] = '\0';
}

#if defined(PLATFORM_PS2) || defined(__PS2__)
const unsigned int kDhcpGraceUs = 10u * 1000u * 1000u;

void loadNetModules()
{
    int modRes = 0;
    int r1 = SifExecModuleBuffer((void*)g_ps2dev9_irx, g_ps2dev9_irx_size, 0, NULL, &modRes);
    printf("[NET] IRX ps2dev9: result=%d mod_res=%d\n", r1, modRes);
    modRes = 0;
    int r2 = SifExecModuleBuffer((void*)g_netman_irx, g_netman_irx_size, 0, NULL, &modRes);
    printf("[NET] IRX netman:  result=%d mod_res=%d\n", r2, modRes);
    modRes = 0;
    int r3 = SifExecModuleBuffer((void*)g_smap_irx, g_smap_irx_size, 0, NULL, &modRes);
    printf("[NET] IRX smap:    result=%d mod_res=%d\n", r3, modRes);
    fflush(stdout);
}
#endif

bool parseIpv4Literal(const char* text, uint8_t out[4])
{
    if (!text || !*text) return false;
    unsigned int part[4] = {0, 0, 0, 0};
    int index = 0;
    const char* p = text;
    while (*p && index < 4)
    {
        if (*p < '0' || *p > '9') return false;
        unsigned int v = 0;
        int digits = 0;
        while (*p >= '0' && *p <= '9')
        {
            v = v * 10u + (unsigned int)(*p - '0');
            if (v > 255u) return false;
            ++p;
            ++digits;
        }
        if (digits <= 0) return false;
        part[index++] = v;
        if (index < 4)
        {
            if (*p != '.') return false;
            ++p;
        }
    }
    if (index != 4 || *p != '\0') return false;
    for (int i = 0; i < 4; ++i) out[i] = (uint8_t)part[i];
    return true;
}

} // namespace

uint64_t nowUs()
{
#if defined(PLATFORM_PS2) || defined(__PS2__)
    return sceKernelGetSystemTimeWide();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000);
#endif
}

uint64_t nowMs()
{
    return nowUs() / 1000ULL;
}

void sleepUs(unsigned int us)
{
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (us > 0) sceKernelDelayThread(us);
#else
    if (us > 0) usleep(us);
#endif
}

void sleepMs(unsigned int ms)
{
    sleepUs(ms * 1000u);
}

bool isReady()
{
    return s_ready;
}

bool initialize()
{
    if (s_ready) return true;
    if (s_attempted) return false;
    s_attempted = true;
    setError("");

#if defined(PLATFORM_PS2) || defined(__PS2__)
    printf("[NET] initializing PS2 network stack\n");
    fflush(stdout);

    ps2InitIop();
    loadNetModules();

    ip4_addr ip;
    ip4_addr mask;
    ip4_addr gateway;
    IP4_ADDR(&ip, 169, 254, 0, 1);
    IP4_ADDR(&mask, 255, 255, 0, 0);
    IP4_ADDR(&gateway, 0, 0, 0, 0);

    if (ps2ipInit(&ip, &mask, &gateway) < 0)
    {
        setError("ps2ipInit failed");
        printf("[NET] ps2ipInit failed\n");
        fflush(stdout);
        return false;
    }

    char ifName[] = "sm0";
    t_ip_info info;
    memset(&info, 0, sizeof(info));
    if (!ps2ip_getconfig(ifName, &info))
    {
        setError("sm0 interface not registered");
        printf("[NET] sm0 interface missing\n");
        fflush(stdout);
        ps2ipDeinit();
        return false;
    }

    info.dhcp_enabled = 1;
    if (!ps2ip_setconfig(&info))
    {
        setError("failed to enable DHCP");
        printf("[NET] failed to enable DHCP on sm0\n");
        fflush(stdout);
        ps2ipDeinit();
        return false;
    }

    printf("[NET] DHCP client started; waiting for lease\n");
    fflush(stdout);
    // Keep the EE-side lwIP stack resident and let NETMAN negotiate without
    // hammering SIF RPCs during the DHCP window (same policy as Heritage).
    sceKernelDelayThread(kDhcpGraceUs);

    memset(&info, 0, sizeof(info));
    if (ps2ip_getconfig(ifName, &info))
    {
        uint8_t* raw = (uint8_t*)&info.ipaddr;
        s_localIp[0] = raw[0];
        s_localIp[1] = raw[1];
        s_localIp[2] = raw[2];
        s_localIp[3] = raw[3];
        printf("[NET] sm0 ip=%u.%u.%u.%u dhcp=%lu status=%lu\n",
               s_localIp[0], s_localIp[1], s_localIp[2], s_localIp[3],
               (unsigned long)info.dhcp_enabled,
               (unsigned long)info.dhcp_status);
        fflush(stdout);
    }
    else
    {
        printf("[NET] sm0 config not readable yet\n");
        fflush(stdout);
    }
#else
    printf("[NET] host network stack ready\n");
    fflush(stdout);
#endif

    s_ready = true;
    return true;
}

void shutdown()
{
    // Deliberately keep the EE-side stack resident for the process lifetime.
    // Re-initialising ps2ip on PS2 is fragile and the console reboots on exit.
}

bool resolveIPv4(const char* host, uint8_t outIp[4])
{
    if (!host || !*host || !outIp) return false;
    if (parseIpv4Literal(host, outIp)) return true;
    if (strcmp(host, "localhost") == 0)
    {
        outIp[0] = 127; outIp[1] = 0; outIp[2] = 0; outIp[3] = 1;
        return true;
    }
    struct hostent* he = gethostbyname(host);
    if (!he || !he->h_addr_list || !he->h_addr_list[0]) return false;
    if (he->h_length > 0 && he->h_length != 4) return false;
    memcpy(outIp, he->h_addr_list[0], 4);
    return true;
}

UdpSocket::UdpSocket() : fd_(-1) {}

UdpSocket::~UdpSocket()
{
    close();
}

bool UdpSocket::open()
{
    if (fd_ >= 0) return true;
    if (!Network::initialize()) return false;

    int fd = (int)::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
    {
        printf("[NET] socket(UDP) failed errno=%d\n", errno);
        fflush(stdout);
        return false;
    }
    fd_ = fd;
    return true;
}

void UdpSocket::close()
{
    if (fd_ >= 0)
    {
        ::close(fd_);
        fd_ = -1;
    }
}

bool UdpSocket::connect(const char* host, uint16_t port)
{
    if (!host || !*host || port == 0) return false;
    uint8_t ip[4];
    if (!resolveIPv4(host, ip))
    {
        printf("[NET] resolve failed: %s\n", host);
        fflush(stdout);
        return false;
    }
    if (fd_ < 0 && !open()) return false;

    struct sockaddr_in target;
    memset(&target, 0, sizeof(target));
    target.sin_family = AF_INET;
    target.sin_port = htons(port);
    memcpy(&target.sin_addr, ip, 4);

    if (::connect(fd_, (struct sockaddr*)&target, sizeof(target)) < 0)
    {
        printf("[NET] UDP connect %u.%u.%u.%u:%u failed errno=%d\n",
               ip[0], ip[1], ip[2], ip[3], (unsigned)port, errno);
        fflush(stdout);
        return false;
    }
    return true;
}

bool UdpSocket::setBroadcast(bool enabled)
{
    if (fd_ < 0 && !open()) return false;
    int value = enabled ? 1 : 0;
    return ::setsockopt(fd_, SOL_SOCKET, SO_BROADCAST, &value, sizeof(value)) == 0;
}

int UdpSocket::send(const void* data, std::size_t len)
{
    if (fd_ < 0 || !data || len == 0) return -1;
    ssize_t r = ::send(fd_, data, len, MSG_DONTWAIT);
    if (r < 0)
    {
        int e = errno;
        if (e != EAGAIN && e != EWOULDBLOCK && e != EINTR &&
            e != EHOSTUNREACH && e != ENETUNREACH)
        {
            printf("[NET] send failed errno=%d\n", e);
            fflush(stdout);
        }
        return -1;
    }
    return (int)r;
}

int UdpSocket::sendTo(const void* data, std::size_t len,
                      const uint8_t ip[4], uint16_t port)
{
    if (!data || len == 0 || !ip || port == 0) return -1;
    if (fd_ < 0 && !open()) return -1;
    struct sockaddr_in target;
    memset(&target, 0, sizeof(target));
    target.sin_family = AF_INET;
    target.sin_port = htons(port);
    memcpy(&target.sin_addr, ip, 4);
    ssize_t r = ::sendto(fd_, data, len, MSG_DONTWAIT,
                         (struct sockaddr*)&target, sizeof(target));
    if (r < 0)
    {
        int e = errno;
        if (e != EAGAIN && e != EWOULDBLOCK && e != EINTR)
        {
            printf("[NET] sendto failed errno=%d\n", e);
            fflush(stdout);
        }
        return -1;
    }
    return (int)r;
}

int UdpSocket::sendTo(const void* data, std::size_t len,
                      const char* host, uint16_t port)
{
    uint8_t ip[4];
    if (!resolveIPv4(host, ip)) return -1;
    return sendTo(data, len, ip, port);
}

int UdpSocket::recv(void* data, std::size_t cap, int timeoutMs)
{
    if (fd_ < 0 || !data || cap == 0) return -1;
    uint64_t start = nowUs();
    for (;;)
    {
        ssize_t r = ::recv(fd_, data, cap, MSG_DONTWAIT);
        if (r > 0) return (int)r;
        if (r == 0) return 0;
        int e = errno;
        if (e != EAGAIN && e != EWOULDBLOCK && e != EINTR)
            return -1;
        if (timeoutMs == 0) return 0;
        if (timeoutMs > 0 && nowUs() - start >= (uint64_t)timeoutMs * 1000ULL)
            return 0;
        sleepUs(2000);
    }
}

int UdpSocket::recvFrom(void* data, std::size_t cap,
                        uint8_t outIp[4], uint16_t* outPort, int timeoutMs)
{
    if (fd_ < 0 || !data || cap == 0) return -1;
    uint64_t start = nowUs();
    for (;;)
    {
        struct sockaddr_in from;
        memset(&from, 0, sizeof(from));
        socklen_t fromLen = sizeof(from);
        ssize_t r = ::recvfrom(fd_, data, cap, MSG_DONTWAIT,
                               (struct sockaddr*)&from, &fromLen);
        if (r > 0)
        {
            if (outIp) memcpy(outIp, &from.sin_addr, 4);
            if (outPort) *outPort = ntohs(from.sin_port);
            return (int)r;
        }
        if (r == 0) return 0;
        int e = errno;
        if (e != EAGAIN && e != EWOULDBLOCK && e != EINTR)
            return -1;
        if (timeoutMs == 0) return 0;
        if (timeoutMs > 0 && nowUs() - start >= (uint64_t)timeoutMs * 1000ULL)
            return 0;
        sleepUs(2000);
    }
}

} // namespace Network
