/*
 Copyright (C) 2024 BeamMP Ltd., BeamMP team and contributors.
 Licensed under AGPL-3.0 (or later), see <https://www.gnu.org/licenses/>.
 SPDX-License-Identifier: AGPL-3.0-or-later
*/

#include "Network/network.hpp"
#include <BeamMP/Legacy.h>
#include "Utils.h"
#include <memory>
#include <zlib.h>
#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#elif defined(__linux__)
#include "linuxfixes.h"
#include <arpa/inet.h>
#include <cstring>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include "Logger.h"
#include "Options.h"
#include <charconv>
#include <mutex>
#include <string>
#include <thread>
#include "Options.h"
#include <chrono>

std::chrono::time_point<std::chrono::high_resolution_clock> PingStart, PingEnd;
bool GConnected = false;
bool CServer = true;
SOCKET CSocket = -1;
SOCKET GSocket = -1;
std::string magic;

int KillSocket(uint64_t Dead) {
    if (Dead == (SOCKET)-1) {
        debug("Kill socket got -1 returning...");
        return 0;
    }
    shutdown(Dead, SD_BOTH);
    int a = closesocket(Dead);
    if (a != 0) {
        warn("Failed to close socket!");
    }
    return a;
}

void GameSend(std::string_view Data) {
    if (!GConnected) {
        debug("Tried to call GameSend but socket was not connected. Data: " + std::string(Data));
        return;
    }
    static std::mutex Lock;
    std::scoped_lock Guard(Lock);
    auto ToSend = Utils::PrependHeader<std::string_view>(Data);
    auto Result = send(CSocket, ToSend.data(), ToSend.size(), 0);
    if (Result < 0) {
        error("(Game) send failed with error: " + std::to_string(WSAGetLastError()));
    }
}

// Sends a packet to the server over the transport its type prefers. These
// are the old first-character rules ('O'/'T' -> compressed TCP, 'N', 'W',
// 'Y', 'V', 'E', 'C', 't' -> TCP, the rest -> UDP), now packet properties.
void SendToServer(const BeamMP::Packet& Packet, bool Rel) {
    if (Terminate)
        return;
    const auto EncodedSize = BeamMP::encode(Packet).size();
    const bool Ack = Packet.isBulk();
    if (Packet.channel() == BeamMP::Channel::Reliable)
        Rel = true;
    if (compressBound(EncodedSize) > 1024)
        Rel = true;
    if (Ack || Rel) {
        if (Ack || EncodedSize > 1000)
            SendLargePacket(Packet);
        else
            TCPSendPacket(Packet, TCPSock);
    } else
        UDPSendPacket(Packet);
    if (EncodedSize > 1000) {
        debug("(Launcher->Server) Bytes sent: " + std::to_string(EncodedSize) + " : " + std::string(Packet.name()));
    }
}

// Game -> server. The game still speaks the legacy text protocol; each
// message is converted to its typed packet here.
void ServerSend(std::string Data, bool Rel) {
    if (Terminate || Data.empty())
        return;
    if (Data.find("Zp") != std::string::npos && Data.size() > 500) {
        abort();
    }
    auto Packet = BeamMP::Legacy::fromGame(Data);
    if (!Packet) {
        // the server ignored these before, so nothing changes by dropping them here
        debug("(Game->Launcher) Dropping message the server does not handle: " + Data.substr(0, 20));
        return;
    }
    SendToServer(*Packet, Rel);
}

void NetReset() {
    TCPTerminate = false;
    GConnected = false;
    Terminate = false;
    UlStatus = "Ulstart";
    MStatus = " ";
    if (UDPSock != (SOCKET)(-1)) {
        debug("Terminating UDP Socket: " + std::to_string(TCPSock));
        KillSocket(UDPSock);
    }
    UDPSock = -1;
    if (TCPSock != (SOCKET)(-1)) {
        debug("Terminating TCP Socket: " + std::to_string(TCPSock));
        KillSocket(TCPSock);
    }
    TCPSock = -1;
    if (GSocket != (SOCKET)(-1)) {
        debug("Terminating GTCP Socket: " + std::to_string(GSocket));
        KillSocket(GSocket);
    }
    GSocket = -1;
}

SOCKET SetupListener() {
    if (GSocket != -1)
        return GSocket;
    struct addrinfo* result = nullptr;
    struct addrinfo hints { };
    int iRes;
#ifdef _WIN32
    WSADATA wsaData;
    iRes = WSAStartup(514, &wsaData); // 2.2
    if (iRes != 0) {
        error("(Proxy) WSAStartup failed with error: " + std::to_string(iRes));
        return -1;
    }
#endif

    ZeroMemory(&hints, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_PASSIVE;
    iRes = getaddrinfo(nullptr, std::to_string(options.port + 1).c_str(), &hints, &result);
    if (iRes != 0) {
        error("(Proxy) info failed with error: " + std::to_string(iRes));
        WSACleanup();
    }
    GSocket = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
    if (GSocket == -1) {
        error("(Proxy) socket failed with error: " + std::to_string(WSAGetLastError()));
        freeaddrinfo(result);
        WSACleanup();
        return -1;
    }
    iRes = bind(GSocket, result->ai_addr, (int)result->ai_addrlen);
    if (iRes == SOCKET_ERROR) {
        error("(Proxy) bind failed with error: " + std::to_string(WSAGetLastError()));
        freeaddrinfo(result);
        KillSocket(GSocket);
        WSACleanup();
        return -1;
    }
    freeaddrinfo(result);
    iRes = listen(GSocket, SOMAXCONN);
    if (iRes == SOCKET_ERROR) {
        error("(Proxy) listen failed with error: " + std::to_string(WSAGetLastError()));
        KillSocket(GSocket);
        WSACleanup();
        return -1;
    }
    return GSocket;
}
void AutoPing() {
    while (!Terminate) {
        SendToServer(BeamMP::PingPacket(), false);
        PingStart = std::chrono::high_resolution_clock::now();
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
}
int ClientID = -1;
// Server -> game. Packets the launcher needs are handled here; the rest is
// converted back to the exact legacy text the game expects.
void ParserAsync(const BeamMP::Packet& Packet) {
    if (dynamic_cast<const BeamMP::PingPacket*>(&Packet)) {
        PingEnd = std::chrono::high_resolution_clock::now();
        if (PingStart > PingEnd)
            ping = 0;
        else
            ping = int(std::chrono::duration_cast<std::chrono::milliseconds>(PingEnd - PingStart).count());
        return;
    }
    if (dynamic_cast<const BeamMP::MapNamePacket*>(&Packet)) {
        MStatus = Packet.toLegacy();
        UlStatus = "Uldone";
        return;
    }
    if (const auto* Magic = dynamic_cast<const BeamMP::UDPMagicPacket*>(&Packet)) {
        magic = Magic->text();
        return;
    }
    GameSend(Packet.toLegacy());
}
void ServerParser(const BeamMP::Packet& Packet) {
    ParserAsync(Packet);
}

void NetMain(const std::string& IP, int Port) {
    std::thread Ping(AutoPing);
    Ping.detach();
    UDPClientMain(IP, Port);
    CServer = true;
    Terminate = true;
    info("Connection Terminated!");
}
void TCPGameServer(const std::string& IP, int Port) {
    GSocket = SetupListener();
    std::unique_ptr<std::thread> ClientThread {};
    std::unique_ptr<std::thread> NetMainThread {};
    while (!TCPTerminate && GSocket != -1) {
        debug("MAIN LOOP OF GAME SERVER");
        GConnected = false;
        if (!CServer) {
            warn("Connection still alive terminating");
            NetReset();
            TCPTerminate = true;
            Terminate = true;
            break;
        }
        if (CServer) {
            ClientThread = std::make_unique<std::thread>(TCPClientMain, IP, Port);
        }
        CSocket = accept(GSocket, nullptr, nullptr);
        if (CSocket == -1) {
            debug("(Proxy) accept failed with error: " + std::to_string(WSAGetLastError()));
            break;
        }
        debug("(Proxy) Game Connected!");
        GConnected = true;
        if (CServer) {
            NetMainThread = std::make_unique<std::thread>(NetMain, IP, Port);
            CServer = false;
        }
        int32_t Size, Rcv;
        int Temp;
        char Header[10] = { 0 };
        std::vector<char> data {};

        // Read byte by byte until '>' is rcved then get the size and read based on it
        do {
            try {
                Utils::ReceiveFromGame(CSocket, data);
                ServerSend(std::string(data.data(), data.size()), false);
            } catch (const std::exception& e) {
                error(std::string("Error while receiving from game on proxy: ") + e.what());
                break;
            }
        } while (!TCPTerminate);
        debug("(Proxy) Connection closing");
    }
    TCPTerminate = true;
    GConnected = false;
    Terminate = true;
    if (ClientThread) {
        debug("Waiting for client thread");
        ClientThread->join();
        debug("Client thread done");
    }
    if (NetMainThread) {
        debug("Waiting for net main thread");
        NetMainThread->join();
        debug("Net main thread done");
    }
    if (CSocket != SOCKET_ERROR)
        KillSocket(CSocket);
    debug("END OF GAME SERVER");
}
