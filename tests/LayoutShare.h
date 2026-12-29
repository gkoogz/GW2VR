#pragma once
#ifndef GW2VR_TEST_LAYOUT_SHARE
#error "For the opt-in immutable layout trial only"
#endif
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

namespace vr::audit {
struct LayoutShare {
    std::atomic<bool> enabled{};
    std::atomic<unsigned long long> copied{},shared{},detached{};
    void arm(bool on) noexcept {
        copied=0;shared=0;detached=0;
        enabled=on;
    }
    static void header(FILE* f) noexcept {std::fputs(" lsCopied lsShared lsDetached",f);}
    void record(FILE* f) const noexcept {
        std::fprintf(f," %llu %llu %llu",copied.load(),shared.load(),detached.load());
    }
};
inline LayoutShare layoutShare;
} // namespace vr::audit

namespace vr {
// The registry owns the immutable declaration, never the reverse. Keep
// only its bounded array and strings alive, with no device object or key.
// A private vector has the same value semantics as an ordinary snapshot.
template<class Field>
class SnapshotLayout {
    using Fields=std::vector<Field>;
    Fields owned_;
    std::shared_ptr<const Fields> shared_;
    Fields& edit() {
        if(shared_) {
            owned_=*shared_;
            shared_.reset();
            audit::layoutShare.detached.fetch_add(1,std::memory_order_relaxed);
        }
        return owned_;
    }
public:
    // Only call with the immutable entry found under the registry lock.
    void capture(const std::shared_ptr<const Fields>& fields) {
        if(!fields){clear();return;}
        if(audit::layoutShare.enabled.load(std::memory_order_relaxed) &&
           !fields->empty() && fields->size()<=32) {
            owned_.clear();
            shared_=fields;
            audit::layoutShare.shared.fetch_add(1,std::memory_order_relaxed);
        } else {
            owned_=*fields;
            shared_.reset();
            audit::layoutShare.copied.fetch_add(1,std::memory_order_relaxed);
        }
    }
    const Fields& fields() const noexcept {return shared_ ? *shared_ : owned_;}
    operator const Fields&() const noexcept {return fields();}
    bool empty() const noexcept {return fields().empty();}
    std::size_t size() const noexcept {return fields().size();}
    const Field& operator[](std::size_t i) const noexcept {return fields()[i];}
    auto begin() const noexcept {return fields().begin();}
    auto end() const noexcept {return fields().end();}

    // A split vertex stream normalizes step rates through writable iterators.
    // Fixtures may also build or change their own declarations directly.
    auto begin() {return edit().begin();}
    auto end() {return edit().end();}
    Field& operator[](std::size_t i) {return edit()[i];}
    void clear() noexcept {shared_.reset();owned_.clear();}
    void resize(std::size_t n) {edit().resize(n);}
    void push_back(Field field) {edit().push_back(std::move(field));}
    void pop_back() {edit().pop_back();}
    SnapshotLayout& operator=(Fields fields) {
        owned_=std::move(fields);shared_.reset();return *this;
    }
    SnapshotLayout& operator=(std::initializer_list<Field> fields) {
        owned_=fields;shared_.reset();return *this;
    }
};
} // namespace vr
