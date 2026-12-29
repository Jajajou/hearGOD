#include "hearGOD/channel_router.h"

namespace hearGOD {

ChannelRouter::ChannelRouter()
    : mapping_(defaultAtmos916Layout())
{}

ChannelRouter::ChannelRouter(const ChannelMap& map)
    : mapping_(map)
{}

void ChannelRouter::setLayout(const ChannelMap& map)
{
    mapping_ = map;
}

void ChannelRouter::setMapping(int inputIdx, Channel ch)
{
    if (inputIdx >= 0 && inputIdx < MAX_CHANNELS)
        mapping_[inputIdx] = ch;
}

Channel ChannelRouter::channelFor(int inputIdx) const
{
    if (inputIdx < 0 || inputIdx >= MAX_CHANNELS)
        return Channel::INVALID;
    return mapping_[inputIdx];
}

int ChannelRouter::numMapped() const
{
    int count = 0;
    for (auto ch : mapping_)
        if (ch != Channel::INVALID) ++count;
    return count;
}

} // namespace hearGOD
