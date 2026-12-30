#ifndef GW2VR_BENCH_PLAYER
#error "Guarded benchmark only"
#endif
    unsigned samples{};
    audit::TimingMap destination{};
    ULONGLONG nextCheck{},inGame{};
    void motionTrial() {
        start=false;
        const auto now=GetTickCount64();
        if(xr.active() || cleanup || samples>=6 || now<nextCheck)return;
        nextCheck=now+250;
        const auto* data=api->DataLink_Get ? static_cast<NexusLinkData_t*>(api->DataLink_Get(DL_NEXUS_LINK)) : nullptr;
        destination.read(GW2VR_AUDIT_DIR);
        const auto game=GameLink::read(api->DataLink_Get ? api->DataLink_Get(DL_MUMBLE_LINK) : nullptr);
        const bool current=game.pid==GetCurrentProcessId() && phase.playing() && phase.tickAge()<=300;
        if(!data || !data->IsGameplay || !labControl.lastWorld || !destination.target ||
           !destination.allows(game.map,current)) {inGame=0;return;}
        if(!inGame)inGame=now;
        if(now-inGame<4500 || audit::storage::stopped() ||
           GetFileAttributesA(GW2VR_AUDIT_DIR "stop")!=INVALID_FILE_ATTRIBUTES)return;
        if(samples && !audit::claim(GW2VR_AUDIT_DIR,std::time(nullptr)))return;
        const unsigned scale=audit::timingScale(GW2VR_AUDIT_DIR,samples+1);
        if(!scale || GetFileAttributesA(GW2VR_AUDIT_DIR "worker")==INVALID_FILE_ATTRIBUTES) {
            samples=6;
            if(api->Log)api->Log(LOGL_WARNING,title,"Timing stopped. Invalid player comparison request.");
            return;
        }
        ++samples;
        settings.headThread=true;
        settings.renderScale=float(scale)/100.f;settings.eyePixels=0;settings.hudAspect=0;
        settings.autoStart=settings.panes=visible=false;
        choose(GetFileAttributesA(GW2VR_AUDIT_DIR "orbit")!=INVALID_FILE_ATTRIBUTES?Mode::Orbit:Mode::Fixed,true);
        if(api->Log) {
            char line[104];
            snprintf(line,sizeof line,"Timing worker. Take %u, map %u, target %u, current %u.",
                     samples,game.map,destination.target,unsigned(current));
            api->Log(LOGL_INFO,title,line);
        }
    }
