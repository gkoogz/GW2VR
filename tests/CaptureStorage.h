#pragma once
// Only in developer recorders and replay tools. The ordinary OpenXR add-on does
// not enumerate folders, open a storage lease or run checks while playing.
#include <cstdint>

namespace vr::audit::storage {
using Bytes=std::uint64_t;
inline constexpr Bytes rootLimit=100'000'000'000ULL;
inline constexpr Bytes freeFloor=100ULL<<30;
// Allow for file allocation, receipts and buffered diagnostic text.
inline constexpr Bytes margin=256ULL<<20;

// Monotone inside a lease. Recheck remaining disk space independently
// of the amount already reserved. All arithmetic fails closed.
struct Budget {
    Bytes remaining{},disk{};
    bool stopped{true};
    bool reset(Bytes limit,Bytes used,Bytes free,Bytes floor) noexcept {
        stopped=true;
        if(used>=limit || free<=floor || limit-used<=margin || free-floor<=margin) return false;
        remaining=limit-used-margin;
        disk=free-floor-margin;
        stopped=false;
        return true;
    }
    bool debit(Bytes bytes) noexcept {
        if(stopped || bytes>remaining || bytes>disk) {
            stopped=true;
            return false;
        }
        remaining-=bytes;
        disk-=bytes;
        return true;
    }
};

// A non-null string explains why capture is unavailable. Test limits
// can only tighten the production ceilings.
const char* begin(const char* root,const char* run,Bytes limit=rootLimit,Bytes floor=freeFloor) noexcept;
// Studies write nested per-pose directories. They must debit the same
// root as the recorder, even if the source was read from an archive.
const char* beginReplay(const char* root,const char* run) noexcept;
void release() noexcept;

#if defined(GW2VR_CAPTURE_ROOT) || defined(GW2VR_STORAGE_TEST)
bool reserve(Bytes bytes) noexcept;
bool stopped() noexcept;
#else
// Some offline fixtures also compile the stream writers.
inline bool reserve(Bytes) noexcept {return true;}
inline bool stopped() noexcept {return false;}
#endif
} // namespace vr::audit::storage
