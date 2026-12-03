std::bitset<16 * s3g_thru_bore::fields> boreOverrides{};

static bool writeBorePrograms(std::FILE* file,const std::array<ClipSlot,kClipSlotCount>& clips) {
    if(!writeU32(file,0x31455242u))return false;
    for(const auto& clip:clips)
        for(const auto& program:clip.borePrograms)
            for(const auto& patch:program.patches)
                for(float value:patch.v)if(!writeF32(file,value))return false;
    return true;
}

static bool readBorePrograms(std::FILE* file,std::array<ClipSlot,kClipSlotCount>& clips,
                             std::uint32_t version) {
    using namespace s3g_thru_bore;
    std::uint32_t tag=0;
    if(!readU32(file,tag)||tag!=0x31455242u)return false;
    const int count=boreFieldsForClipVersion(version);
    for(auto& clip:clips)
        for(auto& program:clip.borePrograms)
            for(auto& patch:program.patches) {
                fillUnstoredFields(patch,count);
                for(int field=0;field<count;++field) {
                    float value;
                    if(!readF32(file,value)||!set(patch,field,value)||patch.v[field]!=value)return false;
                }
            }
    return true;
}

void captureBorePrograms(ClipSlot& clip) const {
    clip.borePrograms[0]=(splitEnabled?splitSingleControls:controls).bore;
    for(int part=0;part<4;++part)clip.borePrograms[part+1]=liveControlsForPart(part).bore;
}

void restoreBorePrograms(const ClipSlot& clip) {
    splitSingleControls.bore=clip.borePrograms[0];
    for(int part=0;part<4;++part)splitParts[part].controls.bore=clip.borePrograms[part+1];
    controls.bore=clip.borePrograms[splitEnabled?splitFocus+1:0];
}

bool setBoreParam(const char* key,const char* text) {
    using namespace s3g_thru_bore;
    const int field=index(key);
    if(field<0)return false;
    const int part=splitEnabled?splitFocus:0,lane=tableEditLane(part),owner=part*4+lane;
    auto& patch=controls.bore.patches[lane];
    if(!set(patch,field,parseFloat(text,NAN)))return true;
    const auto route=std::size_t(owner*fields+field);
    boreOverrides.set(route);
    if(sequenceMode()&&!clipRecording)
        replaceSequenceAutomation(std::array<std::size_t,1>{kClipBoreOffset+route},true);
    if(clipRecording)captureClipPoint(ClipPointType::boreParameter,field,owner,patch.v[field]);
    if(auto* clip=activeClipSlot())captureBorePrograms(*clip);
    markPersistentStateDirty();++midiRevision;
    return true;
}

bool boreParameterValue(const char* key,int part,float& value) const {
    const int field=s3g_thru_bore::index(key);
    if(field<0)return false;
    value=liveControlsForPart(part).bore.patches[tableEditLane(part)].v[field];
    return true;
}

void seedBoreRecording() {
    using namespace s3g_thru_bore;
    const auto* clip=activeClipSlot();
    if(!clipRecording||!clip)return;
    const int parts=splitEnabled?partCount():1;
    for(int part=0;part<parts;++part) {
        const auto& c=liveControlsForPart(part);
        const auto cfg=settingsForPart(part).engines;
        bool used=c.algorithm==Engine::PlaybackAlgorithm::bore;
        if(cfg.enabled&&cfg.configured)
            for(int entry=0;entry<engineSlotCount();++entry)
                used|=cfg.engines[entry]==int(Engine::PlaybackAlgorithm::bore);
        if(!used)continue;
        const int first=splitEnabled&&!sharedDual?firstLaneForPart(part):0;
        const int last=splitEnabled&&!sharedDual?first+(isQuad()?0:1):3;
        for(int lane=first;lane<=last;++lane)
            for(int field=0;field<fields;++field) {
                const auto route=kClipBoreOffset+(part*4+lane)*fields+field;
                if(clipReplacing||!clip->clipPointCounts[route])
                    captureClipPoint(ClipPointType::boreParameter,field,part*4+lane,c.bore.patches[lane].v[field],0,true);
            }
    }
}

int formatBoreState(char* out,int capacity) const {
    using namespace s3g_thru_bore;
    const int part=splitEnabled?splitFocus:0,edit=tableEditLane(part);
    const auto& c=liveControlsForPart(part);
    const float breath=borePartGesture[part][s3g_thru_bore::breath];
    const auto& v=c.bore.patches[edit].v;
    if(capacity<=0)return -1;
    int written=std::snprintf(out,capacity,"{\"part\":%d,\"edit\":%d,\"breath\":%.5g,\"v\":[",
        part,edit,double(breath));
    if(written<0||written>=capacity)return -1;
    for(int field=0;field<fields;++field) {
        const int count=std::snprintf(out+written,capacity-written,"%s%.7g",field?",":"",double(v[field]));
        if(count<0||count>=capacity-written)return -1;
        written+=count;
    }
    if(capacity-written<3)return -1;
    std::memcpy(out+written,"]}",3);
    return written+2;
}

bool restoreBoreJson(const char* json) {
    using namespace s3g_thru_bore;
    const char* at=std::strstr(json,"\"bore_programs\"");
    if(!at)return true;
    at=std::strchr(at,'[');
    if(!at)return false;
    ++at;
    const char* endArray=std::strchr(at,']');
    if(!endArray)return false;
    std::array<Program,5> programs{};
    const auto size=std::size_t(1+std::count(at,endArray,','));
    const auto patchCount=programs.size()*programs.front().patches.size();
    const int count=storedFields(int(size/patchCount));
    if(!count||size!=patchCount*count)return false;
    bool first=true;
    for(auto& program:programs)
        for(auto& patch:program.patches) {
            fillUnstoredFields(patch,count);
            for(int field=0;field<count;++field) {
                if(!first&&*at++!=',')return false;
                first=false;
                char* end=nullptr;
                const float value=std::strtof(at,&end);
                if(end==at||!set(patch,field,value)||patch.v[field]!=value)return false;
                at=end;
            }
        }
    if(*at!=']')return false;
    splitSingleControls.bore=programs[0];
    for(int part=0;part<4;++part)splitParts[part].controls.bore=programs[part+1];
    controls.bore=programs[splitEnabled?splitFocus+1:0];
    return true;
}
