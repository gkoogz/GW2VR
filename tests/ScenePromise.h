#pragma once
#include <chrono>
#include <exception>
#include <future>
#include <memory>
#include <utility>

namespace vr::audit {
// A builder runs elsewhere. Only its consumer may inspect the result.
// Peeking never waits, never frees the slot and never turns a failed
// builder into a successful one. get() retains its single-use contract.
template<class T>
class ScenePromise {
    using Owned=std::unique_ptr<T>;
    std::future<Owned> future_;
    Owned prepared_;
    std::exception_ptr failure_;
    bool sealed_{};
public:
    ScenePromise()=default;
    ScenePromise(std::future<Owned>&& job) noexcept : future_(std::move(job)) {}
    ScenePromise(ScenePromise&&)=delete;
    void operator=(ScenePromise&& job) noexcept {
        if(this==&job)return;
        future_=std::move(job.future_);
        prepared_=std::move(job.prepared_);
        failure_=std::exchange(job.failure_,{});
        sealed_=std::exchange(job.sealed_,false);
    }
    bool valid() const noexcept {return sealed_ || future_.valid();}
    template<class Rep,class Period>
    std::future_status wait_for(std::chrono::duration<Rep,Period> time) const {
        return sealed_?std::future_status::ready:future_.wait_for(time);
    }
    T* peek() {
        if(!sealed_ && future_.valid() &&
           future_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {prepared_=future_.get();}
            catch(...) {failure_=std::current_exception();}
            sealed_=true;
        }
        return prepared_.get();
    }
    Owned get() {
        if(!sealed_)return future_.get();
        sealed_=false;
        if(auto error=std::exchange(failure_,{}))std::rethrow_exception(error);
        return std::move(prepared_);
    }
};
} // namespace vr::audit
