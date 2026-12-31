#pragma once
#include "net/avatar_wire.h"
namespace aimp {
// Called by Session on its owner thread. Admission comes from lobby membership
// or the explicit configured peer, never from transport's auto-added senders.
void AvatarChannelTick(const uint64_t* allowed,unsigned count);
void AvatarChannelReceive(uint64_t sender,const uint8_t* data,uint32_t size);
void AvatarChannelReset();
void AvatarChannelRemove(uint64_t peer);
// Session-thread identity for event messages tied to our existing avatar stream.
bool AvatarChannelLocalIdentity(uint64_t& stream,uint32_t& generation);
// Render consumer receives a COPY; never owns a network/cache buffer.
bool AvatarChannelRead(uint64_t peer,avatar::Frame& out,uint64_t& stream,uint32_t& generation,uint32_t* receivedAt=nullptr);
}
