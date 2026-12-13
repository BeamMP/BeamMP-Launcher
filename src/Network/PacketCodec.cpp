/*
 Copyright (C) 2024 BeamMP Ltd., BeamMP team and contributors.
 Licensed under AGPL-3.0 (or later), see <https://www.gnu.org/licenses/>.
 SPDX-License-Identifier: AGPL-3.0-or-later
*/

// Glue between the MPNet packet catalogue and the launcher's zlib helpers.

#include "Logger.h"
#include "Network/network.hpp"
#include "Zlib/Compressor.h"

#include <stdexcept>

namespace {
// Packets larger than this are compressed (same threshold as the old "ABG:" scheme).
constexpr size_t CompressionThreshold = 400;
}

std::string EncodeForServer(const BeamMP::Packet& Packet, bool Compress) {
    std::string Encoded = BeamMP::encode(Packet);
    if (!Compress || Encoded.size() <= CompressionThreshold) {
        return Encoded;
    }
    auto Compressed = Comp(std::span<const char>(Encoded.data(), Encoded.size()));
    return BeamMP::encode(BeamMP::CompressedPacket(std::string(Compressed.data(), Compressed.size())));
}

std::unique_ptr<BeamMP::Packet> DecodeFromServer(std::string_view Data) {
    auto Packet = BeamMP::decode(Data);
    if (!Packet) {
        return nullptr;
    }
    if (const auto* Compressed = dynamic_cast<const BeamMP::CompressedPacket*>(Packet.get())) {
        const auto& Body = Compressed->text();
        std::vector<char> Inner;
        try {
            Inner = DeComp(std::span<const char>(Body.data(), Body.size()));
        } catch (...) {
            // this happens e.g. when we're out of memory, or when we get incomplete data
            error("Decompression failed");
            return nullptr;
        }
        auto InnerPacket = BeamMP::decode(std::string_view(Inner.data(), Inner.size()));
        // only one level of compression is allowed
        if (InnerPacket && InnerPacket->code() == BeamMP::CompressedPacket::m_code) {
            return nullptr;
        }
        return InnerPacket;
    }
    return Packet;
}
