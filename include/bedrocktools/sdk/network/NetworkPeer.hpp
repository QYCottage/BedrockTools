#pragma once

#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/offsets/Network.hpp>
#include <limits>

namespace bedrocktools::sdk {

class RakNetNetworkPeer {
public:
    int currentPing() const {
        const int current = field<int>(this, offsets::RakNetNetworkPeer::mCurrentPing);
        return current >= 0 ? current : field<int>(this, offsets::RakNetNetworkPeer::mAveragePing);
    }
};

class WebRTCNetworkPeer {
public:
    int currentPing() const {
        if (!field<std::uint32_t>(this, offsets::WebRTCNetworkPeer::mPingSamples)) return -1;
        const auto current = field<std::int64_t>(this, offsets::WebRTCNetworkPeer::mCurrentPing);
        return current >= 0 && current <= std::numeric_limits<int>::max() ? static_cast<int>(current) : -1;
    }
};

}
