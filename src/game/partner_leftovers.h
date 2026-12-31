#pragma once
namespace aimp {
// The records of the last friend's session that its features did not clear themselves (net/joinable_policy.h Owners). Nothing native is
// called for what belongs to a world that is gone; in the same world a reference that cannot be given back is left allocated.
// Session tick or the copy's poll, with no friend admitted. why: for the log ("" none).
void PartnerForget(const char* why,bool newWorld);
}
