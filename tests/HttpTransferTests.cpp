#include <winsock2.h>
#include <ws2tcpip.h>
#include <cstdio>
#include "distribution/HttpTransfer.h"
#include <cstdlib>
#include <string>
#include <thread>
using vr::dist::delivery::HttpTransfer;
namespace {
void require(bool ok,const char* message) {
    if(ok)return;
    std::fprintf(stderr,"FAIL: %s (%lu)\n",message,GetLastError());
    std::exit(1);
}
struct Remote {
    SOCKET s;
    ~Remote(){closesocket(s);}
};
struct Http {
    HINTERNET h;
    ~Http(){if(h)WinHttpCloseHandle(h);}
};
enum class Test { Body, Silent, Headers, Read, Error, Deadline };
// No production request or trusted URL is involved. The peer deliberately
// leaves a request unfinished until WinHTTP has cancelled it and drained.
void check(Test test) {
    Remote listener{socket(AF_INET,SOCK_STREAM,IPPROTO_TCP)};
    sockaddr_in address{};
    address.sin_family=AF_INET;
    address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int length=sizeof(address);
    require(listener.s!=INVALID_SOCKET && !bind(listener.s,reinterpret_cast<sockaddr*>(&address),length)
            && !listen(listener.s,1) && !getsockname(listener.s,reinterpret_cast<sockaddr*>(&address),&length),
            "Loopback listener");
    std::atomic_bool stop{},pending{},done{};
    std::atomic<ULONGLONG> requested{};
    const std::string data=std::string(35009,'a')+"end";
    std::thread server([&]{
        Remote peer{accept(listener.s,nullptr,nullptr)};
        require(peer.s!=INVALID_SOCKET,"loopback connection");
        std::string header;
        char buffer[1024];
        while(header.find("\r\n\r\n")==std::string::npos) {
            const int size=recv(peer.s,buffer,sizeof buffer,0);
            require(size>0 && header.size()<8192,"loopback request");
            header.append(buffer,size);
        }
        if(test==Test::Error) {
            constexpr char malformed[]="HTTP/1.1 broken\r\n\r\n";
            send(peer.s,malformed,int(sizeof(malformed)-1),0);
            return;
        }
        if(test==Test::Body || test==Test::Read || test==Test::Headers) {
            std::string reply="HTTP/1.1 200 OK\r\nContent-Length: "+std::to_string(data.size())+
                              "\r\nConnection: close\r\n";
            if(test!=Test::Headers)reply+="\r\n";
            if(test==Test::Body)reply+=data;
            size_t sent=0;
            while(sent<reply.size()){
                int n=send(peer.s,reply.data()+sent,int(reply.size()-sent),0);
                require(n>0,"loopback reply");
                sent+=size_t(n);
            }
        }
        if(test==Test::Body)return;
        while(!pending && !done)Sleep(1);
        if(test!=Test::Deadline) {
            Sleep(60);
            requested=GetTickCount64();
            stop=true;
        }
        while(!done)Sleep(1);
    });
    const auto start=GetTickCount64();
    {
        HttpTransfer transfer(&stop,start+(test==Test::Deadline?500:6000));
        require(transfer.session()!=nullptr,"create asynchronous HTTP session");
        Http conn{WinHttpConnect(transfer.session(),L"127.0.0.1",ntohs(address.sin_port),0)};
        require(conn.h!=nullptr,"connect loopback");
        Http req{WinHttpOpenRequest(conn.h,L"GET",L"/",nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,0)};
        // WinHTTP can defer the send completion for a GET until the
        // first response byte. Arm cancellation as soon as the peer
        // has read the request, even if that notification is pending.
        if(test!=Test::Read)pending=true;
        require(req.h!=nullptr,"create request");
        const bool sent=transfer.send(req.h);
        const bool ok=sent && transfer.headers(req.h);
        require(ok==(test==Test::Read || test==Test::Body),"header result");
        if(ok) {
            DWORD bytes{};
            if(test==Test::Read) {
                pending=true;
                require(!transfer.read(req.h,16384,bytes),"cancel a blocked body read");
            } else {
                std::string received;
                do {
                    require(transfer.read(req.h,16384,bytes),"read body");
                    received.append(transfer.block.data(),bytes);
                } while(bytes);
                require(received==data,"multi-block payload");
            }
        }
    }
    auto end=GetTickCount64();
    done=true;
    server.join();
    if(test==Test::Silent || test==Test::Headers || test==Test::Read) {
        require(requested && end>=requested && end-requested<1000,"time from cancellation through callback drain");
        const char* phase=test==Test::Silent?"silent server":test==Test::Read?"body":"partial headers";
        std::printf("Blocked %s cancelled and drained in %llu ms.\n",phase,end-requested.load());
    }
    if(test==Test::Deadline)require(!stop && end-start>=500 && end-start<1600,"whole transfer time limit");
    if(test==Test::Error)require(!stop && end-start<3000,"malformed response must fail before timeout");
}
}
int main() {
    WSADATA winsock{};
    require(WSAStartup(MAKEWORD(2,2),&winsock)==0,"start Winsock");
    std::atomic_bool stop{true};
    { HttpTransfer cancelled(&stop,GetTickCount64()+3000);require(!cancelled.session(),"already stopped"); }
    { HttpTransfer unused(nullptr,GetTickCount64()+3000);require(unused.session()!=nullptr,"unused session"); }
    for(auto t:{Test::Body,Test::Silent,Test::Headers,Test::Read,Test::Deadline,Test::Error})check(t);
    WSACleanup();
    std::puts("PASS: loopback completion, cancellation, deadline and final callback.");
}
