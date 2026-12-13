/*
 Copyright (C) 2024 BeamMP Ltd., BeamMP team and contributors.
 Licensed under AGPL-3.0 (or later), see <https://www.gnu.org/licenses/>.
 SPDX-License-Identifier: AGPL-3.0-or-later
*/


#pragma once
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include <BeamMP/Packets.h>

#ifdef __linux__
#include "linuxfixes.h"
#include <bits/types/siginfo_t.h>
#include <cstdint>
#include <sys/ucontext.h>
#include <arpa/inet.h>
#endif

void NetReset();
extern bool Dev;
extern int ping;

[[noreturn]] void CoreNetwork();
extern int ProxyPort;
extern int ClientID;
extern int LastPort;
extern bool ModLoaded;
extern bool Terminate;
extern uint64_t UDPSock;
extern uint64_t TCPSock;
extern std::string Branch;
extern std::filesystem::path CachingDirectory;
extern bool deleteDuplicateMods;
extern bool TCPTerminate;
extern std::string LastIP;
extern std::string MStatus;
extern std::string UlStatus;
extern std::string PublicKey;
extern std::string PrivateKey;
extern std::string magic;
int KillSocket(uint64_t Dead);
void UUl(const std::string& R);
bool CheckBytes(int32_t Bytes, int32_t Expected = -1);
void GameSend(std::string_view Data);
// Reads one raw TCP frame; empty on failure.
std::string TCPRcv(uint64_t Sock);
// Reads and decodes one packet; nullptr on failure. Kick packets update UlStatus.
std::unique_ptr<BeamMP::Packet> TCPRcvPacket(uint64_t Sock);
void SyncResources(uint64_t TCPSock);
std::string GetAddr(const std::string& IP);
void ServerParser(const BeamMP::Packet& Packet);
std::string Login(const std::string& fields);
// Sends one raw TCP frame (4-byte size header + data).
void TCPSend(const std::string& Data, uint64_t Sock);
void TCPSendPacket(const BeamMP::Packet& Packet, uint64_t Sock);
void UDPSendPacket(const BeamMP::Packet& Packet);
// Sends over TCP, compressed when larger than the compression threshold.
void SendLargePacket(const BeamMP::Packet& Packet);
// [code][payload], wrapped in a CompressedPacket if Compress and large enough.
std::string EncodeForServer(const BeamMP::Packet& Packet, bool Compress);
// Decodes server data, transparently unwrapping a CompressedPacket.
std::unique_ptr<BeamMP::Packet> DecodeFromServer(std::string_view Data);
void TCPClientMain(const std::string& IP, int Port);
void UDPClientMain(const std::string& IP, int Port);
void TCPGameServer(const std::string& IP, int Port);
bool SecurityWarning();
void CoreSend(std::string data);
int RecvWaitAll(int sockfd, char *buf, int len);
