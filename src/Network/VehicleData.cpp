/*
 Copyright (C) 2024 BeamMP Ltd., BeamMP team and contributors.
 Licensed under AGPL-3.0 (or later), see <https://www.gnu.org/licenses/>.
 SPDX-License-Identifier: AGPL-3.0-or-later
*/

#include "Network/network.hpp"
#include "Zlib/Compressor.h"
#include <stdexcept>
#include <thread>

#if defined(_WIN32)
#include <ws2tcpip.h>
#elif defined(__linux__)
#include "linuxfixes.h"
#include <arpa/inet.h>
#include <cstring>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/types.h>
#endif

#include "Logger.h"
#include <array>
#include <future>
#include <mutex>
#include <string>

SOCKET UDPSock = -1;
sockaddr_in* ToServer = nullptr;

std::mutex UDPSendMutex;

void UDPSendPacket(const BeamMP::Packet& Packet) {
    std::scoped_lock lock(UDPSendMutex);
    if (ClientID == -1 || UDPSock == -1)
        return;
    // datagram layout: [client id + 1][encoded packet]
    std::string Datagram = char(ClientID + 1) + EncodeForServer(Packet, true);
    int sendOk = sendto(UDPSock, Datagram.c_str(), int(Datagram.size()), 0, (sockaddr*)ToServer, sizeof(*ToServer));
    if (sendOk == SOCKET_ERROR)
        error("Error Code : " + std::to_string(WSAGetLastError()));
}

void SendLargePacket(const BeamMP::Packet& Packet) {
    TCPSend(EncodeForServer(Packet, true), TCPSock);
}

void UDPParser(std::string_view Datagram) {
    auto Packet = DecodeFromServer(Datagram);
    if (!Packet) {
        error("Error in decoding of UDP packet, ignoring");
        return;
    }
    ServerParser(*Packet);
}

void UDPRcv() {
    sockaddr_in FromServer {};
#if defined(_WIN32)
    int clientLength = sizeof(FromServer);
#elif defined(__linux__)
    socklen_t clientLength = sizeof(FromServer);
#endif
    ZeroMemory(&FromServer, clientLength);
    static thread_local std::array<char, 10240> Ret {};
    if (UDPSock == -1) {
        debug("UDPSock == -1");
        return;
    }
    int32_t Rcv = recvfrom(UDPSock, Ret.data(), Ret.size() - 1, 0, (sockaddr*)&FromServer, &clientLength);
    if (Rcv == SOCKET_ERROR)
        return;
    Ret[Rcv] = 0;
    UDPParser(std::string_view(Ret.data(), Rcv));
}

void UDPClientMain(const std::string& IP, int Port) {
#ifdef _WIN32
    WSADATA data;
    if (WSAStartup(514, &data)) {
        error("Can't start Winsock!");
        return;
    }
#endif

    delete ToServer;
    ToServer = new sockaddr_in;
    ToServer->sin_family = AF_INET;
    ToServer->sin_port = htons(Port);
    inet_pton(AF_INET, IP.c_str(), &ToServer->sin_addr);
    UDPSock = socket(AF_INET, SOCK_DGRAM, 0);
    std::future<void> magicSend;

    if (!magic.empty()) {
        magicSend = std::async(std::launch::async, ([](){
            for (int i = 0; i < 10; i++) {
                UDPSendPacket(BeamMP::UDPAuthPacket(magic));
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }));
    }
    GameSend("P" + std::to_string(ClientID));
    TCPSendPacket(BeamMP::ClientReadyPacket(), TCPSock);
    UDPSendPacket(BeamMP::PingPacket());
    debug("Starting UDP receive loop");
    while (!Terminate) {
        UDPRcv();
    }
    debug("UDP receive loop done");

    if (magicSend.valid()) {
        magicSend.get();
    }

    KillSocket(UDPSock);
    WSACleanup();
}
