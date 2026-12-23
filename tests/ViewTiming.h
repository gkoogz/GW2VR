#pragma once
#ifdef GW2VR_FRAME_AUDIT
#include "DrawCamera.h"
#include "CameraTrack.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace vr::audit {
// Simulator only. Follow this exact interval's ticket until registration
// completes. Do not retain a callback pointer or any identity data.
class ViewTiming {
    struct Sample {
        uint32_t tick{};
        good_render::Camera camera{};
        static Sample read(const good_render::Moment& m) noexcept {
            Sample s;
            if(m.camera && m.mumble_link && !m.map) {
                std::memcpy(&s.tick,reinterpret_cast<const unsigned char*>(m.mumble_link)+4,4);
                s.camera=*m.camera;
            }
            return s;
        }
    };
    struct Record {
        uint64_t world{};
        double ms{};
        Sample opaque,finish;
        DrawCamera::Ticket ticket;
        int first{-1};
    } records[24]{};
    unsigned frame{};
    Sample opaque{};
public:
    void sample(const good_render::Moment& m,uint64_t world,const DrawCamera::Ticket& ticket) noexcept {
        if(frame>=20000)return;
        if(m.moment==good_render::MOMENT_AFTER_OPAQUE)opaque=Sample::read(m);
        if(m.moment!=good_render::MOMENT_WORLD_FINISHED)return;
        const auto early=opaque;
        opaque={};
        if(!ticket)return;
        auto& r=records[frame%24];
        good_render::Camera draw{};
        for(unsigned i=1;i<=std::min(24u,frame);++i) {
            auto& old=records[(frame-i)%24];
            if(old.first<0 && old.ticket && old.ticket->apply(draw)!=DrawCamera::Result::Unavailable)
                old.first=int(i);
        }
        if(r.ticket) {
            draw={};
            const auto state=r.ticket->apply(draw);
            FILE* fp=nullptr;
            if(!fopen_s(&fp,GW2VR_AUDIT_DIR "view-timing.tsv","a") && fp) {
                if(frame==24)std::fprintf(fp,"index world ms opaque finished ready result ox oy oz odx ody odz x y z dx dy dz gx gy gz gdx gdy gdz\n");
                std::fprintf(fp,"%u %llu %.3f %u %u %d %u",frame-24,r.world,r.ms,r.opaque.tick,r.finish.tick,r.first,unsigned(state));
                auto pose=[&](const good_render::Camera& a) {
                    std::fprintf(fp," %.9g %.9g %.9g %.9g %.9g %.9g",a.position[0],a.position[1],a.position[2],
                                 a.front[0],a.front[1],a.front[2]);
                };
                pose(r.opaque.camera);pose(r.finish.camera);pose(draw);
                std::fputc('\n',fp);std::fclose(fp);
            }
        }
        r={world,CameraTrack::now(),early,Sample::read(m),ticket};
        ++frame;
    }
};
} // namespace vr::audit
#endif
