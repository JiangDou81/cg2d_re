#include "cg/tweaks/ClientTweaks.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <Windows.h>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12) // mstcpip.h, hidden by the SDK version macros here
#endif

#include <unordered_map>

// Local message transport between game clients on this machine (personal-tweaks branch only).
// One UDP socket per session, bound to 127.0.0.1 on a port the system picks. C++ only moves
// datagrams; the protocol (addressing by port, acks, resends, heartbeats) lives in Lua
// (luaUI/modules/cocraft.lua). Non-blocking: Lua drains it from a per-frame onUpdate, so no thread.
namespace cg::tweaks {

namespace {

struct IpcSocket {
    SOCKET socket = INVALID_SOCKET;
    int port = 0;
};

std::unordered_map<const session::ClientSession*, IpcSocket> gSockets;
bool gWinsockReady = false;

bool EnsureWinsock()
{
    if (!gWinsockReady) {
        WSADATA data {};
        gWinsockReady = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }
    return gWinsockReady;
}

sockaddr_in LoopbackAddress(const int port)
{
    sockaddr_in address {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<u_short>(port));
    return address;
}

} // namespace

unsigned long IpcProcessId() noexcept
{
    return GetCurrentProcessId();
}

int OpenIpc(session::ClientSession& session)
{
    auto& entry = gSockets[&session];
    if (entry.socket != INVALID_SOCKET) {
        return entry.port;
    }
    if (!EnsureWinsock()) {
        return 0;
    }
    const SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        return 0;
    }
    u_long nonBlocking = 1;
    int bufferBytes = 1 << 20;
    sockaddr_in address = LoopbackAddress(0);
    int length = static_cast<int>(sizeof(address));
    if (ioctlsocket(s, FIONBIO, &nonBlocking) != 0
        || bind(s, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0
        || getsockname(s, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
        closesocket(s);
        return 0;
    }
    static_cast<void>(setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bufferBytes),
        sizeof(bufferBytes)));
    // A send to a port nobody listens on makes Windows fail the next recvfrom with WSAECONNRESET
    // unless this is off; a peer that went away must not break the socket.
    BOOL reportReset = FALSE;
    DWORD returned = 0;
    static_cast<void>(WSAIoctl(s, SIO_UDP_CONNRESET, &reportReset, sizeof(reportReset), nullptr, 0, &returned,
        nullptr, nullptr));
    entry.socket = s;
    entry.port = ntohs(address.sin_port);
    return entry.port;
}

bool SendIpc(session::ClientSession& session, const int port, const std::string& data)
{
    const auto found = gSockets.find(&session);
    if (found == gSockets.end() || found->second.socket == INVALID_SOCKET || port <= 0 || port > 65535
        || data.empty() || data.size() > kIpcMaxMessage) {
        return false;
    }
    const sockaddr_in address = LoopbackAddress(port);
    const int sent = sendto(found->second.socket, data.data(), static_cast<int>(data.size()), 0,
        reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    return sent == static_cast<int>(data.size());
}

void ReceiveIpc(session::ClientSession& session, std::vector<IpcMessage>& out)
{
    const auto found = gSockets.find(&session);
    if (found == gSockets.end() || found->second.socket == INVALID_SOCKET) {
        return;
    }
    static char buffer[kIpcMaxMessage];
    for (int i = 0; i < 256; ++i) {
        sockaddr_in from {};
        int fromLength = static_cast<int>(sizeof(from));
        const int received = recvfrom(found->second.socket, buffer, static_cast<int>(sizeof(buffer)), 0,
            reinterpret_cast<sockaddr*>(&from), &fromLength);
        if (received == SOCKET_ERROR) {
            if (WSAGetLastError() == WSAEMSGSIZE) {
                continue; // too long: dropped
            }
            return; // WSAEWOULDBLOCK: drained
        }
        if (from.sin_family != AF_INET || from.sin_addr.s_addr != htonl(INADDR_LOOPBACK) || received <= 0) {
            continue;
        }
        out.push_back({ntohs(from.sin_port), std::string(buffer, static_cast<std::size_t>(received))});
    }
}

} // namespace cg::tweaks
