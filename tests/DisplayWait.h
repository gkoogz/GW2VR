#pragma once
// The game publishes an immutable scene while the headset sleeps. Keep
// all D3D11 operations and both eyes on the existing render thread. The
// helper only runs xrWaitFrame, once per frame, with no outstanding wait
// during begin, end, polling, destruction, or any other XR operation.
#include "CapturedBatch.h"
#include <openxr/openxr.h>
#include <thread>

namespace vr::lab {
class DisplayWait {
    std::condition_variable requested_;
    std::thread thread_;
    bool unavailable_{},shutdown_{};
    // The caller owns the session. Under batchMutex, a non-null session
    // denotes exactly one outstanding request. No lock spans an XR call.
    XrSession session_{XR_NULL_HANDLE};
    XrFrameState state_{XR_TYPE_FRAME_STATE};
    XrResult result_{XR_SUCCESS};

    void serve() {
        std::unique_lock lock(batchMutex);
        for(;;) {
            requested_.wait(lock,[&]{return shutdown_ || session_;});
            if(shutdown_) return;
            const auto session=session_;
            lock.unlock();
            XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
            XrFrameState next{XR_TYPE_FRAME_STATE};
            const auto rc=xrWaitFrame(session,&wait,&next);
            lock.lock();
            result_=rc;
            state_=next;
            session_=XR_NULL_HANDLE;
            batchChanged.notify_all();
        }
    }
public:
    ~DisplayWait() {
        if(!thread_.joinable()) return;
        {
            std::lock_guard lock(batchMutex);
            shutdown_=true;
        }
        requested_.notify_one();
        thread_.join();
    }
    template<class Import>
    XrResult wait(XrSession session,XrFrameState& time,bool accept,Import&& importOne) {
        if(accept && !thread_.joinable() && !unavailable_) {
            try {thread_=std::thread(&DisplayWait::serve,this);}
            catch(...) {unavailable_=true;}
        }
        if(!thread_.joinable()) {
            XrFrameWaitInfo info{XR_TYPE_FRAME_WAIT_INFO};
            return xrWaitFrame(session,&info,&time);
        }
        std::unique_lock lock(batchMutex);
        session_=session;
        requested_.notify_one();
        batchChanged.wait(lock,[&]{return !session_ || (accept && std::atomic_load(&queuedBatch));});
        if(session_) {
            lock.unlock();
            importOne();
            lock.lock();
            batchChanged.wait(lock,[&]{return !session_;});
        }
        time=state_;
        return result_;
    }
};
} // namespace vr::lab
