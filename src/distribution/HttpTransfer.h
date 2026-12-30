#pragma once
#include <windows.h>
#include <winhttp.h>
#include <array>
#include <atomic>

namespace vr::dist::delivery {
// One update request on the existing service worker. Only that worker
// calls WinHTTP. Close the request before the session and keep the callback
// and read buffer alive through the last notification, including cancellation.
class HttpTransfer {
    const std::atomic_bool* stop_;
    const ULONGLONG deadline_;
    HANDLE ready_=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    HANDLE drained_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    HINTERNET session_{};
    std::atomic<DWORD> status_{},bytes_{};

    static void CALLBACK complete(HINTERNET,DWORD_PTR context,DWORD status,void*,DWORD bytes) noexcept {
        if(!context)return;
        auto& transfer=*reinterpret_cast<HttpTransfer*>(context);
        transfer.bytes_=bytes;
        transfer.status_=status;
        SetEvent(transfer.ready_);
    }
    bool active() const noexcept {
        return (!stop_ || !stop_->load()) && GetTickCount64()<deadline_;
    }
    bool wait(DWORD expected) const noexcept {
        for(;;) {
            if(!active())return false;
            const auto result=WaitForSingleObject(ready_,25);
            if(result!=WAIT_TIMEOUT)return result==WAIT_OBJECT_0 && status_==expected && active();
        }
    }
public:
    std::array<char,16384> block;
    explicit HttpTransfer(const std::atomic_bool* stop,ULONGLONG deadline) noexcept
        :stop_(stop),deadline_(deadline) {
        if(!ready_ || !drained_ || !active())return;
        auto session=WinHttpOpen(L"GW2VR-Updater/1",WINHTTP_ACCESS_TYPE_NO_PROXY,
                                 WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,WINHTTP_FLAG_ASYNC);
        if(!session)return;
        if(WinHttpSetOption(session,WINHTTP_OPTION_UNLOAD_NOTIFY_EVENT,&drained_,sizeof drained_))
            session_=session;
        else WinHttpCloseHandle(session);
    }
    HttpTransfer(const HttpTransfer&)=delete;
    HttpTransfer& operator=(const HttpTransfer&)=delete;
    ~HttpTransfer() {
        if(session_) {
            WinHttpCloseHandle(session_);
            // The session's final callback can run after CloseHandle.
            // Never unload the player DLL out from under that callback.
            WaitForSingleObject(drained_,INFINITE);
        }
        if(drained_)CloseHandle(drained_);
        if(ready_)CloseHandle(ready_);
    }
    HINTERNET session() const noexcept {return session_;}
    bool option(DWORD name,DWORD value) const noexcept {
        return WinHttpSetOption(session_,name,&value,sizeof(value))!=FALSE;
    }
    bool send(HINTERNET request) noexcept {
        constexpr DWORD watch=WINHTTP_CALLBACK_FLAG_SENDREQUEST_COMPLETE|WINHTTP_CALLBACK_FLAG_HEADERS_AVAILABLE|
                             WINHTTP_CALLBACK_FLAG_READ_COMPLETE|WINHTTP_CALLBACK_FLAG_REQUEST_ERROR;
        return active() && WinHttpSetStatusCallback(request,complete,watch,0)!=WINHTTP_INVALID_STATUS_CALLBACK &&
            WinHttpSendRequest(request,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,
                               reinterpret_cast<DWORD_PTR>(this)) && wait(WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE);
    }
    bool headers(HINTERNET request) noexcept {
        return active() && WinHttpReceiveResponse(request,nullptr) && wait(WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE);
    }
    bool read(HINTERNET request,DWORD wanted,DWORD& bytes) noexcept {
        if(!wanted || wanted>block.size() || !active() ||
           !WinHttpReadData(request,block.data(),wanted,nullptr) || !wait(WINHTTP_CALLBACK_STATUS_READ_COMPLETE))
            return false;
        bytes=bytes_;
        return bytes<=wanted;
    }
};
}
