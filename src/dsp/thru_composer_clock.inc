// Predict from the sequencer's own applied phase and traversal, never UI RATE.
std::atomic<std::uint32_t> composerClockSequence{0};
std::atomic<double> composerClockAt{0},composerClockPosition{0},composerClockSpeed{1};
std::atomic<int> composerClockTransport{0},composerTimingFlags{0};
std::atomic<double> composerTempo{120},composerSwing{.5},composerClipSubdivision{0};
std::atomic<int> composerClockClip{-1},composerClockRunning{0};
std::atomic<std::uint64_t> composerClockLaunch{0};
std::array<std::atomic<double>,4> composerClockPhases{},composerClockSpans{},composerClockRateBeats{};
std::array<std::atomic<float>,34> composerClockWarps{};
std::atomic<double> composerWarpBeats{4},composerWarpStep{0},composerWarpTime{0};
std::array<std::array<std::atomic<int>,16>,4> composerClockCells{};
std::uint64_t composerClockLastFrame=0;
void captureComposerClock(){
    if(!composerPanelWatching.load()||composerLease.load()<composerClock())return;
    const bool transport=clipPlaying&&(!midiSyncSource||!midiClockStopped);const bool sequence=sequenceRunning()&&(!midiSyncSource||!midiClockStopped);const auto frame=renderClockSamples.load();if(frame-composerClockLastFrame<std::uint64_t(sampleRate*.016)&&composerClockClip.load()==activeClip&&composerClockRunning.load()==int(sequence)&&composerClockTransport.load()==int(transport))return;composerClockLastFrame=frame;
    composerClockSequence.fetch_add(1,std::memory_order_acq_rel);composerClockAt.store(double(composerClock()));composerTempo.store(playbackTempoBpm());composerSwing.store(tempoSwing);composerTimingFlags.store(timingFlags());composerClockClip.store(activeClip);composerClockLaunch.store(clipLaunchSerial);const bool running=sequence;composerClockRunning.store(running);composerClockTransport.store(transport);composerClockPosition.store(clipPositionMs);const auto* clip=activeClipSlot();composerClipSubdivision.store(clip&&clip->timingMode==ClipTimingMode::beatSync?15000./std::max(1.f,clip->recordedTempoBpm):0.);composerClockSpeed.store(clip?double(clip->clipRate)*(clip->timingMode==ClipTimingMode::beatSync?double(playbackTempoBpm())/std::max(1.,double(clip->recordedTempoBpm)):1.):1.);
    const auto* warpClip=activeClipSlot();const s3g_thru_warp::Config straight{};const auto& warp=warpClip?warpClip->warps:straight;
    composerClockWarps[0].store(warp.enabled);composerClockWarps[1].store(warp.cycle);for(int p=0;p<4;++p)for(int f=0;f<8;++f)composerClockWarps[2+p*8+f].store(s3g_thru_warp::value(warp.stages[p],f));
    const bool sharedWarp=running&&sequenceSharedWarp.period>0&&sequenceWarpMap();
    composerWarpBeats.store(warpDisplayBeats(warp));
    composerWarpStep.store(sharedWarp?sequenceSharedWarp.step:0);
    composerWarpTime.store(sharedWarp?sequenceBeat-sequenceSharedWarp.timeOrigin:0);
    for(int p=0;p<4;++p){
        const auto& lane=sequencePlayback.tracks[p];
        const auto span=s3g_thru_sequence::rates[lane.rate];
        composerClockRateBeats[p].store(span);
        const double beat=sharedWarp?sequenceMusicalBeat(p,span):sequenceLocalBeat(p);
        composerClockPhases[p].store(std::max(0.,beat/span));
        composerClockSpans[p].store(60000.*span/std::max(1.,double(playbackTempoBpm())*(clip?clip->clipRate:1.)));
        const auto tick=sequenceLaneTick(p,lane.rate);
        for(int next=0;next<16;++next){const auto step=sequenceDirections[p].at(lane,tick+next).step;composerClockCells[p][next].store(running&&step<lane.length?step:-1);}
    }
    composerClockSequence.fetch_add(1,std::memory_order_release);
}
ComposerJson composerClockJson()const{
    for(int attempt=0;attempt<3;++attempt){const auto begin=composerClockSequence.load(std::memory_order_acquire);if(begin&1u)continue;auto lanes=ComposerJson::array();for(int p=0;p<4;++p){auto cells=ComposerJson::array();for(const auto& c:composerClockCells[p])cells.push(c.load());lanes.push(composerObject({{"phase",composerClockPhases[p].load()},{"stepMs",composerClockSpans[p].load()},{"rateBeats",composerClockRateBeats[p].load()},{"cells",std::move(cells)}}));}
        auto warps=ComposerJson::array();for(const auto& v:composerClockWarps)warps.push(v.load());
        auto out=composerObject({{"warps",std::move(warps)},{"warpCycleBeats",composerWarpBeats.load()},{"warpStepBeats",composerWarpStep.load()},
            {"warpTime",composerWarpTime.load()},{"at",composerClockAt.load()},{"bpm",composerTempo.load()},{"swing",composerSwing.load()},{"subdivisionMs",composerClipSubdivision.load()},{"timingFlags",composerTimingFlags.load()},{"clip",composerClockClip.load()},{"launch",double(composerClockLaunch.load())},{"running",bool(composerClockRunning.load())},{"transport",bool(composerClockTransport.load())},{"positionMs",composerClockPosition.load()},{"speed",composerClockSpeed.load()},{"lanes",std::move(lanes)}});if(begin==composerClockSequence.load(std::memory_order_acquire))return out;
    }return ComposerJson();
}
