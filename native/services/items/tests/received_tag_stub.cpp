// SPDX-License-Identifier: MIT
// Station/payment fixtures that compile stations.cpp without the received-event producer still instantiate its request
// scope. They test station/payment behavior, not received attribution. The real scope and hook run in move_test.cpp.
#include "../received.h"

namespace kitems {
ReceivedTag::ReceivedTag(KilnOwner owner, uint64_t ticket) : active_(false), owner_(owner), ticket_(ticket) {}
ReceivedTag::~ReceivedTag() = default;
}  // namespace kitems
