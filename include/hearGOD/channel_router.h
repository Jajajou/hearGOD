#pragma once
#include "hearGOD/types.h"

namespace hearGOD {

// Maps input channel slot index → logical Channel enum.
// Default: canonical Atmos 9.1.6 layout from types.h.
class ChannelRouter {
public:
    ChannelRouter();
    explicit ChannelRouter(const ChannelMap& map);

    void setLayout(const ChannelMap& map);

    // Set custom mapping: inputIdx → Channel (use Channel::INVALID to ignore)
    void setMapping(int inputIdx, Channel ch);

    Channel channelFor(int inputIdx) const;
    const ChannelMap& map() const noexcept { return mapping_; }
    int numMapped() const;

private:
    ChannelMap mapping_;
};

} // namespace hearGOD
