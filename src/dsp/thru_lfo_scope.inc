// Transient display telemetry. Capture only while the scope is open. Fixed
// 32 ms min/max bins preserve fast movement without an audio-rate UI stream.
struct LfoScope {
    static constexpr int columns=64;
    struct Slot {
        int target=0,dest=0,engine=-1,valid=0,slice=0,count=0;
        bool available=false,running=false,pendingHit=false;
        float phase=0,output=0,low=1,high=-1,rate=1,depth=0;int clock=0;
        std::uint64_t hit=0,sourceRevision=0;
        std::array<std::array<std::int8_t,2>,columns> history{};
        std::array<bool,columns> hits{};
    };
    bool enabled=false;
    int clip=-1,mode=-1,write=0;
    std::uint32_t epoch=0,tick=0;
    double elapsed=0;
    std::array<Slot,8> slots{};
    void clear(){slots={};write=0;tick=0;elapsed=0;++epoch;}
} lfoScope;
void setLfoScopeEnabled(bool enabled) {
    if(lfoScope.enabled==enabled)return;
    lfoScope.enabled=enabled;lfoScope.clear();
    lfoScope.clip=activeClip;lfoScope.mode=performanceMode();
}
void captureLfoScope(std::size_t frames,std::uint32_t availableMask) {
    if(!lfoScope.enabled)return;
    using namespace s3g_thru_lfo;
    if(lfoScope.clip!=activeClip||lfoScope.mode!=performanceMode()){
        lfoScope.clear();lfoScope.clip=activeClip;lfoScope.mode=performanceMode();
    }
    for(int i=0;i<8;++i){
        const auto& c=controlLfoEffective[i];const auto& r=controlLfoRuntime[i];auto& s=lfoScope.slots[i];
        const int dest=std::clamp(int(c.v[destination]),0,int(destinations.size())-1);
        const bool available=(availableMask&(1u<<i))!=0;
        if(s.dest!=dest||s.target!=c.target||s.engine!=c.engine||s.available!=available){
            s={};s.dest=dest;s.target=c.target;s.engine=c.engine;s.available=available;
        }
        if(s.target>=0&&s.target<4&&s.sourceRevision!=wavesetSourceRevisions[s.target]){
            s.sourceRevision=wavesetSourceRevisions[s.target];s.hit=0;s.slice=s.count=0;s.hits={};s.pendingHit=false;
        }
        s.phase=float(r.position);s.output=available?r.output:0;
        s.rate=r.overrides&1?r.rateOverride:c.v[s3g_thru_lfo::rate];s.clock=int(c.v[s3g_thru_lfo::clock]);s.depth=r.overrides&2?r.depthOverride:c.v[s3g_thru_lfo::depth];
        const int run=int(c.v[mode]);s.running=available&&(run==freeRun||run==noteRestart||(run==transport&&(clipPlaying||clipRecording))||(run==oneShot&&r.running));
        const float a=available?r.from:0,b=s.output;
        s.low=std::min(s.low,std::min(a,b));s.high=std::max(s.high,std::max(a,b));
    }
    lfoScope.elapsed+=double(frames)*1000.0/std::max(1.f,sampleRate);
    if(lfoScope.elapsed<32)return;
    lfoScope.elapsed=std::fmod(lfoScope.elapsed,32.0);
    for(auto& s:lfoScope.slots){
        if(!s.available){s.low=1;s.high=-1;continue;}
        const auto quantize=[](float x){return std::int8_t(std::lround(clampValue(x,-1.f,1.f)*127.f));};
        s.history[lfoScope.write]={quantize(s.low),quantize(s.high)};s.hits[lfoScope.write]=s.pendingHit;
        s.pendingHit=false;s.low=1;s.high=-1;s.valid=std::min(s.valid+1,LfoScope::columns);
    }
    lfoScope.write=(lfoScope.write+1)%LfoScope::columns;++lfoScope.tick;
}
void captureLfoScopeSliceHit(int part,const SequenceHitReadout& hit) {
    if(!lfoScope.enabled||hit.slice<1||hit.count<1)return;
    for(int i=0;i<8;++i){auto& s=lfoScope.slots[i];
        if(!s.available||s.target!=part||s.dest!=301)continue;
        bool routed=false;for(const auto& route:controlLfoRuntime[i].routes)
            if(route.id.part==part&&route.id.dest==301&&(route.id.engine<0||route.id.engine==5))routed=true;
        if(!routed)continue;
        s.pendingHit=true;s.hit=hit.serial;s.slice=hit.slice;s.count=hit.count;s.sourceRevision=hit.sourceRevision;
    }
}
int formatLfoScope(char* out,int capacity) const {
    int at=std::snprintf(out,capacity,"{\"v\":1,\"enabled\":%d,\"epoch\":%u,\"tick\":%u,\"clip\":%d,\"mode\":%d,\"ms\":32,\"rows\":[",lfoScope.enabled?1:0,lfoScope.epoch,lfoScope.tick,lfoScope.clip,lfoScope.mode);
    const auto add=[&](const char* fmt,auto... args){if(at<0||at>=capacity)return;int n=std::snprintf(out+at,capacity-at,fmt,args...);at=n<0||n>=capacity-at?capacity:at+n;};
    static constexpr char hex[]="0123456789abcdef";
    for(int i=0;i<8;++i){const auto& s=lfoScope.slots[i];
        char history[LfoScope::columns*4+1]{},hits[LfoScope::columns+1]{};
        for(int j=0;j<s.valid;++j){const int k=(lfoScope.write+LfoScope::columns-s.valid+j)%LfoScope::columns;
            for(int side=0;side<2;++side){const auto value=std::uint8_t(s.history[k][side]);history[j*4+side*2]=hex[value>>4];history[j*4+side*2+1]=hex[value&15];}
            hits[j]=s.hits[k]?'1':'0';
        }
        add("%s{\"target\":%d,\"dest\":%d,\"engine\":%d,\"available\":%d,\"running\":%d,\"phase\":%.7g,\"output\":%.7g,\"rate\":%.7g,\"clock\":%d,\"depth\":%.7g,\"slice\":%d,\"count\":%d,\"hit\":\"%llu\",\"history\":\"%s\",\"hits\":\"%s\"}",i?",":"",s.target,s.dest,s.engine,s.available?1:0,s.running?1:0,double(s.phase),double(s.output),double(s.rate),s.clock,double(s.depth),s.slice,s.count,static_cast<unsigned long long>(s.hit),history,hits);
    }
    add("%s", "]}");if(at<0||at>=capacity){if(capacity>0)out[0]=0;return -1;}return at;
}
