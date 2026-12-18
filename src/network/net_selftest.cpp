#include "network/net_selftest.h"

#if defined(MCPE_NET_SELFTEST) && MCPE_NET_SELFTEST

#include "platform/network.h"
#include "network/raknet_client.h"

#include <cstdio>
#include <cstring>
#include <vector>

#ifndef MCPE_NET_SELFTEST_HOST
#define MCPE_NET_SELFTEST_HOST "127.0.0.1"
#endif
#ifndef MCPE_NET_SELFTEST_PORT
#define MCPE_NET_SELFTEST_PORT 19132
#endif

namespace NetSelfTest
{

int run()
{
    const char* host = MCPE_NET_SELFTEST_HOST;
    const uint16_t port = (uint16_t)MCPE_NET_SELFTEST_PORT;
    printf("[NET-SELFTEST] start host=%s port=%u\n", host, (unsigned)port);
    fflush(stdout);

    if (!Network::initialize())
    {
        printf("[NET-SELFTEST] FAIL network initialize\n");
        fflush(stdout);
        return 1;
    }
    printf("[NET-SELFTEST] network ready\n");
    fflush(stdout);

    net::RakNetClient client;
    net::PingResult ping;
    if (!client.pingServer(host, port, ping, 2500))
    {
        printf("[NET-SELFTEST] FAIL ping error=%s\n", client.lastError());
        fflush(stdout);
        return 2;
    }
    printf("[NET-SELFTEST] ping ok %dms app='%s' name='%s' guid=%016llx\n",
           ping.pingMs, ping.appIdentifier, ping.serverName,
           (unsigned long long)ping.serverGuid);
    fflush(stdout);

    if (!client.connect(host, port, 6000))
    {
        printf("[NET-SELFTEST] FAIL connect error=%s\n", client.lastError());
        fflush(stdout);
        return 3;
    }
    printf("[NET-SELFTEST] connected mtu=%u serverGuid=%016llx\n",
           (unsigned)client.mtu(), (unsigned long long)client.serverGuid());
    fflush(stdout);

    const char* helloText = "HELLO_FROM_PS2";
    std::vector<uint8_t> hello;
    hello.push_back(0x81);
    hello.insert(hello.end(), helloText, helloText + strlen(helloText));
    if (!client.send(hello.data(), hello.size(), net::Reliability::ReliableOrdered))
    {
        printf("[NET-SELFTEST] FAIL send error=%s\n", client.lastError());
        fflush(stdout);
        return 4;
    }

    // Also exercise large client->server splitting.
    std::vector<uint8_t> clientBig;
    clientBig.push_back(0x84);
    for (int i = 0; i < 1500; ++i)
        clientBig.push_back((uint8_t)((i * 5 + 1) & 0xff));
    if (!client.send(clientBig.data(), clientBig.size(), net::Reliability::ReliableOrdered))
    {
        printf("[NET-SELFTEST] FAIL send big error=%s\n", client.lastError());
        fflush(stdout);
        return 4;
    }

    bool gotEcho = false;
    bool gotBig = false;
    bool gotAck = false;
    uint64_t start = Network::nowMs();
    while ((!gotEcho || !gotBig || !gotAck) && Network::nowMs() - start < 12000)
    {
        std::vector<uint8_t> msg;
        if (!client.receive(msg, 200))
        {
            if (!client.isConnected()) break;
            continue;
        }
        printf("[NET-SELFTEST] recv len=%u id=0x%02x\n", (unsigned)msg.size(),
               msg.empty() ? 0 : msg[0]);
        fflush(stdout);
        if (msg.size() == 1 + 5 + strlen(helloText) && msg[0] == 0x82 &&
            memcmp(msg.data() + 1, "ECHO:", 5) == 0 &&
            memcmp(msg.data() + 6, helloText, strlen(helloText)) == 0)
        {
            gotEcho = true;
        }
        if (msg.size() == 3001 && msg[0] == 0x83)
        {
            bool ok = true;
            for (int i = 0; i < 3000; ++i)
            {
                if (msg[1 + i] != (uint8_t)((i * 7 + 3) & 0xff)) { ok = false; break; }
            }
            if (ok) gotBig = true;
        }
        if (msg.size() == 7 && msg[0] == 0x85 && memcmp(msg.data() + 1, "BIG_OK", 6) == 0)
            gotAck = true;
    }
    client.disconnect(true);
    if (!gotEcho || !gotBig || !gotAck)
    {
        printf("[NET-SELFTEST] FAIL echo=%d big=%d ack=%d error=%s\n",
               gotEcho ? 1 : 0, gotBig ? 1 : 0, gotAck ? 1 : 0, client.lastError());
        fflush(stdout);
        return 5;
    }
    printf("[NET-SELFTEST] RESULT OK\n");
    fflush(stdout);
    return 0;
}

} // namespace NetSelfTest

#else

namespace NetSelfTest
{
int run() { return 0; }
}

#endif
