#pragma once
#include <atomic>

namespace vr {
// Lifetime counters. A take uses differences between samples, including
// packets that never made it to a display. No game data or pointers.
struct BlockCounts {
    using Count=std::atomic<unsigned long long>;
    Count compared{},unchanged{},hits{},copies{},checkedBytes{},saved{},late{};
    Count predicated{},rejected{},submitFailed{},seeds{},cancelled{},paired{},recorded{},submitted{};
    Count immutableTiles{},immutableHits{},immutableBytes{},immutableSaved{};
    Count sent{},sentBytes{},referenced{},referencedBytes{},acknowledged{},notAcknowledged{},imported{};
    Count proofIssued{},proofChecked{},proofWrong{},proofLate{},proofFailed{},proofBytes{};
    std::atomic<bool> references{},checkReceipt{};
    std::atomic<bool> pair{},immutable{},unpredicate{};
};
inline BlockCounts bcDelta;
}
