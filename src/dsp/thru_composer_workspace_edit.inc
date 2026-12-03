static ClipPoint composerControlPoint(ThruInstance&,const MidiParameter&,int,float);
// Collect a bounded batch per callback, then publish a complete immutable set.
// The seqlock covers only publication, never several audio callbacks.
void captureComposerReadouts(ThruInstance& t){
 if(!t.composerWatchCount||!t.composerPanelWatching.load()||t.composerLease.load()<ThruInstance::composerClock())return;
 const int patch=t.tableEditLane(t.composerWatchFocus),mode=t.performanceMode();
 if(t.composerWatchCursor&&(t.composerWatchClip!=t.activeClip||t.composerWatchPatch!=patch||t.composerWatchMode!=mode))t.composerWatchCursor=0;
 if(t.composerWatchCursor==0){t.composerWatchClip=t.activeClip;t.composerWatchPatch=patch;t.composerWatchMode=mode;}
 const int end=std::min(t.composerWatchCount,t.composerWatchCursor+16);
 for(int i=t.composerWatchCursor;i<end;++i){const auto* p=s3g_thru_midi::find(t.composerWatchIds[i]);float value=0;const bool valid=p&&(t.composerWatchStep>=0&&t.sequenceLfoField(p->key)>=0?t.sequenceLfoReadout(t.composerWatchFocus,t.composerWatchStep,t.composerWatchChild,p->key,value):midiPlaybackReadout(t,*p,t.composerWatchFocus,value));t.composerWatchPendingIds[i]=t.composerWatchIds[i];t.composerWatchPendingValues[i]=value;t.composerWatchPendingValid[i]=valid;const auto route=p?composerControlPoint(t,*p,t.composerWatchFocus,0):ClipPoint{};t.composerWatchPendingRoutes[i]=p&&ThruInstance::clipPointLane(route)<kClipCurveLaneCount?(std::uint32_t(route.type)<<24)|(std::uint32_t(route.sourcePad)<<16)|route.parameter:0xffffffffu;}
 t.composerWatchCursor=end;if(end!=t.composerWatchCount)return;
 t.composerReadoutSequence.fetch_add(1,std::memory_order_acq_rel);
 auto hit=t.sequenceMode()?t.sequenceLastHits[t.composerWatchFocus]:ThruInstance::SequenceHitReadout{};
 if(hit.sourceRevision!=t.wavesetSourceRevisions[t.composerWatchFocus])hit={};
 const std::array<float,10> shown{float(hit.step),float(hit.child),float(hit.slice),float(hit.count),hit.position,hit.low,hit.high,hit.note,hit.velocity,hit.duration};
 for(std::size_t i=0;i<shown.size();++i)t.composerSequenceHit[i].store(shown[i]);
 t.composerSequenceHitSerial.store(hit.serial);
 for(int i=0;i<end;++i){t.composerReadoutIds[i].store(t.composerWatchPendingIds[i]);t.composerReadoutValues[i].store(t.composerWatchPendingValues[i]);t.composerReadoutValid[i].store(t.composerWatchPendingValid[i]);t.composerReadoutRoutes[i].store(t.composerWatchPendingRoutes[i]);}
 t.composerReadoutClip.store(t.activeClip);t.composerReadoutPart.store(t.composerWatchFocus);t.composerReadoutPatch.store(patch);t.composerReadoutStep.store(t.composerWatchStep);t.composerReadoutChild.store(t.composerWatchChild);t.composerReadoutCount.store(end);t.composerWatchCursor=0;t.composerReadoutSequence.fetch_add(1,std::memory_order_release);
}
// Bound authored piano-roll polyphony before touching notes, Undo or voices.
// Encoded edges sort note-offs before note-ons at the same time. Wrapping
// intervals include notes still held from the preceding clip repetition.
struct ComposerNoteBudget {
    std::array<std::uint32_t,kClipNoteCapacity*2> edges{};
    std::uint32_t span;std::size_t count=0;int active=0;
    explicit ComposerNoteBudget(std::uint32_t duration):span(std::max(1u,duration)){}
    void add(std::uint32_t at,std::uint32_t length){
        at%=span;length=std::clamp(length,1u,span);if(length==span){++active;return;}
        const auto end=at+length;if(end>span){++active;edges[count++]=(end-span)*2;}else edges[count++]=end*2;
        edges[count++]=at*2+1;
    }
    bool fits(){if(active>int(kVoiceCount))return false;std::sort(edges.begin(),edges.begin()+count);for(std::size_t i=0;i<count;++i){active+=(edges[i]&1u)?1:-1;if(active>int(kVoiceCount))return false;}return true;}
};
// Explicit event identities survive sorting, overlapping notes and repeated edits.
static bool composerWorkspaceReady(const ThruInstance& t,int clip){return clip==t.activeClip&&!t.composerOwned.load()&&t.composerLease.load()>=ThruInstance::composerClock()&&!t.projectLocked()&&!t.namingBusy()&&!t.clipPreparationInFlight()&&!t.audioRecording();}
static ClipPoint composerControlPoint(ThruInstance& t,const MidiParameter& p,int part,float value){
    ClipPoint x;x.value=value;const int patch=t.tableEditLane(part);int field=-1;x.sourcePad=255;
    if(!std::strcmp(p.key,"tempo_bpm")){x.type=ClipPointType::timing;x.parameter=0;x.sourcePad=0;return x;}
    const int sf=s3g_thru_source::index(p.key);if(sf>=0){x.type=ClipPointType::sourceParameter;x.parameter=std::uint16_t(sf);x.sourcePad=std::uint8_t(part);return x;}
    int lock=p.lock;if(!std::strcmp(p.key,"part_level"))lock=int(t.partLevelParameter(part));if(!std::strcmp(p.key,"part_delay"))lock=int(t.partDelayParameter(part));if(!std::strcmp(p.key,"part_reverb"))lock=int(t.partReverbParameter(part));
    if(lock>=0){x.type=t.splitEnabled&&ThruInstance::splitPartParameter(lock)?ClipPointType::partParameter:ClipPointType::parameter;x.parameter=std::uint16_t(lock);if(x.type==ClipPointType::partParameter)x.sourcePad=std::uint8_t(part);return x;}
#define COMPOSER_ROUTE(ns,kind) if((field=ns::index(p.key))>=0){x.type=ClipPointType::kind;x.parameter=std::uint16_t(field);x.sourcePad=std::uint8_t(part*4+patch);return x;}
    COMPOSER_ROUTE(s3g_thru_table,tableParameter) COMPOSER_ROUTE(s3g_thru_scanned,scannedParameter) COMPOSER_ROUTE(s3g_thru_fm,fmParameter) COMPOSER_ROUTE(s3g_thru_noise,noiseParameter) COMPOSER_ROUTE(s3g_thru_reson,resonParameter) COMPOSER_ROUTE(s3g_thru_partials,partialsParameter) COMPOSER_ROUTE(s3g_thru_lowform,lowformParameter) COMPOSER_ROUTE(s3g_thru_bore,boreParameter)
#undef COMPOSER_ROUTE
    if(!std::strcmp(p.key,"reson_density")){x.type=ClipPointType::resonDensity;x.sourcePad=std::uint8_t(part);return x;}
    if(!std::strcmp(p.key,"stack_scan_paused")){x.type=t.splitEnabled?ClipPointType::partHold:ClipPointType::stackHold;x.sourcePad=t.splitEnabled?std::uint8_t(part):255;return x;}
    if(!std::strncmp(p.key,"layers_",7)){const int index=t.layerAlias(p.key);if(index>=0){x.type=ClipPointType::layersParameter;x.parameter=std::uint16_t(index%192);x.sourcePad=std::uint8_t(index/192);return x;}}
    int lfoField=0;const int lfo=t.controlLfoKey(p.key,lfoField);if(lfo>=0&&lfoField<11){x.type=ClipPointType::pooledLfo;x.parameter=std::uint16_t(lfoField);x.sourcePad=std::uint8_t(lfo);return x;}
    const char* laneKeys[]{"seq_length","seq_rate","seq_rotation","seq_active","seq_mute","seq_velocity","seq_gate","seq_scale","seq_duration_mode","seq_time_ms","seq_direction","seq_path"};
    for(int i=0;i<12;++i)if(!std::strcmp(p.key,laneKeys[i])){x.type=ClipPointType::sequenceLane;x.parameter=std::uint16_t(i);x.sourcePad=std::uint8_t(part);return x;}
    for(int i=1;i<22;++i)if(!std::strcmp(p.key,ThruInstance::sequenceRecipeKeys[i])){x.type=ClipPointType::sequenceRecipe;x.parameter=std::uint16_t(i);x.sourcePad=std::uint8_t(part);return x;}
    // Unsupported settings remain ordinary controls, without an automation arm.
    x.parameter=65535;return x;
}
static void composerBeginParameterTouch(ThruInstance& t,const char* key){
    if(!t.clipRecording||!t.composerRecordSession)return;
    const int part=t.splitEnabled?t.splitFocus:0;if(t.sequenceSoundEditing(part))return;const auto* p=midiParameterForKey(key);if(!p||p->action)return;const auto route=composerControlPoint(t,*p,part,midiRead(t,*p,part));if(ThruInstance::clipPointLane(route)<kClipCurveLaneCount)t.composerBeginTouch(route,false,true);
}
template<class Finish>
bool composerWorkspaceEdit(ThruInstance& t,char** fields,int n,const std::array<double,25>& a,Finish finish){
    const std::string kind=fields[2];const auto integer=[](double v,int lo,int hi){return std::isfinite(v)&&v>=lo&&v<=hi&&v==std::floor(v);};
    const int part=int(a[1]);auto* c=t.activeClipSlot();const auto done=[&](bool ok){finish(ok);return true;};
    if((kind=="watch"&&n>=6)||(kind=="watchtrig"&&n>=8)){
        const bool trig=kind=="watchtrig";const int first=trig?5:3;
        if(!integer(a[2],0,1)||(trig&&(!t.sequenceMode()||!integer(a[3],0,31)||!integer(a[4],0,t.sequenceLive.tracks[part].trigs[int(a[3])].count))))return done(false);
        for(int i=first;i<n-3;++i)if(!integer(a[i],0,16383)||!s3g_thru_midi::find(int(a[i])))return done(false);
        const int step=trig?int(a[3]):-1,child=trig?int(a[4]):0;
        if(a[2]>0){t.composerWatchCount=0;t.composerWatchCursor=0;t.composerWatchFocus=part;t.composerWatchStep=step;t.composerWatchChild=child;}
        if(t.composerWatchFocus!=part||t.composerWatchStep!=step||t.composerWatchChild!=child||t.composerWatchCount+n-3-first>256)return done(false);
        for(int i=first;i<n-3;++i){t.composerWatchIds[t.composerWatchCount++]=int(a[i]);}
        return done(true);
    }
    if(kind=="recordmode"&&n==6){
        if(!integer(a[2],0,1)||t.clipRecording)return done(false);
        t.setClipRecordMode(static_cast<ClipRecordMode>(int(a[2])));
        return done(true);
    }
    if(kind=="record"&&(n==7||n==8)){
        if(!integer(a[2],0,1)||!integer(a[3],1,3)||(n==8&&!integer(a[4],0,1)))return done(false);
        if(a[2]>0){
            if(t.clipRecording)return done(true);
            if(n==8&&int(a[4])!=int(t.clipRecordMode)){
                finish(false,"Record mode changed on Move. Check Mode and press Record again.");return true;
            }
            t.composerRecordConfigured=true;
            t.composerRecordMask=int(a[3]);
            t.beginClipRecording();
            if(!t.clipRecording&&t.lastError[0]){finish(false,t.lastError.data());return true;}
            return done(t.clipRecording);
        }
        t.finishClipRecording();return done(!t.clipRecording);
    }
    if(kind=="armall"&&n==6){if(!integer(a[2],0,1))return done(false);t.composerRecordConfigured=true;t.composerArmAll=a[2]>0;return done(true);}
    if((kind=="arm"||kind=="touch")&&n==7){const auto* p=midiParameterForKey("");for(const auto& m:s3g_thru_midi::parameters)if(m.id==int(a[2]))p=&m;if(!p||!integer(a[3],0,1))return done(false);auto point=composerControlPoint(t,*p,part,midiRead(t,*p,part));const auto lane=ThruInstance::clipPointLane(point);if(lane>=kClipCurveLaneCount)return done(false);
        if(kind=="arm"){t.composerRecordConfigured=true;t.composerArms.set(lane,a[3]>0);}else if(a[3]>0)t.composerBeginTouch(point,true);else t.composerCloseTouch(t.composerTouchSlot(lane));return done(true);}
    if(kind=="key"&&n==8){if(!integer(a[2],0,127)||!integer(a[3],0,127)||!integer(a[4],0,1))return done(false);const int old=t.midiPart,focus=t.splitFocus;t.midiPart=part;if(t.splitEnabled)t.selectSplitPart(part,false);
        if(a[4]>0){const auto age=t.noteClock;t.composerKeyboardDown=true;t.composerKeyboardLease=ThruInstance::composerClock()+1500;t.noteOn(int(a[2]),int(a[3]),-2);for(std::size_t i=0;i<t.voices.size();++i)if(t.voices[i].age>age&&t.voices[i].part==part)t.composerKeyboardAges[i]=t.voices[i].age;}
        else{t.noteOff(int(a[2]),-2);for(auto& age:t.composerKeyboardAges)for(const auto& v:t.voices)if(v.age==age&&v.note==int(a[2])&&v.part==part)age=0;}
        if(t.splitEnabled)t.selectSplitPart(focus,false);
        t.midiPart=old;return done(true);}
    if(kind=="materialpad"&&n==10){
        if(!integer(a[2],1,kLaneCount)||!integer(a[3],0,31)||!integer(a[4],1,127)
            ||!integer(a[5],0,1)||!integer(a[6],1,2147483647))return done(false);
        if(!t.useBrowserMaterialPad(int(a[2])-1,int(a[3]),int(a[4]),a[5]>0,std::uint32_t(a[6]))){
            finish(false,"Material pad map or lane changed on Move");return true;
        }
        if(a[5]>0){t.composerKeyboardDown=true;t.composerKeyboardLease=ThruInstance::composerClock()+1500;}
        return done(true);
    }
    if(kind=="keysalive"&&n==6){if(t.composerKeyboardDown)t.composerKeyboardLease=ThruInstance::composerClock()+1500;return done(true);}
    if(kind=="gestureoff"&&n==6){for(int i=0;i<128;++i)if(t.composerTouchExplicit[i])t.composerCloseTouch(i);if(a[2]>0)t.composerReleaseKeyboard();return done(true);}
    if(kind=="keyboardoff"&&n==6){t.composerReleaseKeyboard();return done(true);}
    if(t.clipRecording)return kind=="note"||kind=="materialnote"||kind=="point"||kind=="points"||kind=="at"||kind=="phrase"||kind=="cliptool"||kind=="loop"?done(false):false;
    if(kind=="points"&&n>=7){
        if(!integer(a[2],0,2)||!integer(a[3],1,2147483647))return done(false);
        const int phase=int(a[2]);const auto token=std::uint64_t(a[3]);
        if(phase==0){if(n!=9||!integer(a[4],0,2)||!integer(a[5],1,int(ThruInstance::kComposerPointSelection)))return done(false);
            t.composerPointEditToken=token;t.composerPointEditCount=0;t.composerPointEditExpected=int(a[5]);t.composerPointEditOperation=int(a[4]);t.composerPointEditClip=t.activeClip;t.composerPointEditPart=part;t.composerPointEditOwner=t.composerPanelOwnerGeneration.load();t.composerPointEditRevision=t.persistentRevision;return done(true);}
        if(t.composerPointEditToken!=token||t.composerPointEditClip!=t.activeClip||t.composerPointEditPart!=part||t.composerPointEditOwner!=t.composerPanelOwnerGeneration.load()||t.composerPointEditRevision!=t.persistentRevision)return done(false);
        if(phase==2)return done(n==7&&t.composerApplyPointEdits());
        if(n<10||(n-7)%3||t.composerPointEditCount+(n-7)/3>t.composerPointEditExpected){t.composerPointEditClip=-1;return done(false);}
        for(int i=4;i<n-3;i+=3){if(!integer(a[i],1,2147483647)||!integer(a[i+1],0,kClipMaximumDurationMs)||!std::isfinite(a[i+2])){t.composerPointEditClip=-1;return done(false);}t.composerPointEdits[t.composerPointEditCount++]={std::uint32_t(a[i]),std::uint32_t(a[i+1]),float(a[i+2])};}return done(true);
    }
    if(kind=="at"&&n==12){
        if(!integer(a[2],0,16383)||!integer(a[3],0,kClipMaximumDurationMs)||!integer(a[5],0,3)||!integer(a[6],1,24)||!integer(a[7],1,2147483647))return done(false);
        const auto* p=s3g_thru_midi::find(int(a[2]));if(!p||p->action||a[4]<p->minimum||a[4]>midiMaximum(t,*p,part)||(p->integer&&a[4]!=std::floor(a[4])))return done(false);
        const auto& cfg=t.settingsForPart(part).engines;const int token=(cfg.enabled?16:0)+std::clamp(cfg.edit,0,t.engineSlotCount()-1)+1;
        if(t.tableEditLane(part)!=int(a[5])||token!=int(a[6]))return done(false);
        auto point=composerControlPoint(t,*p,part,float(a[4]));const auto lane=ThruInstance::clipPointLane(point);if(lane>=kClipCurveLaneCount)return done(false);
        const auto route=(std::uint32_t(point.type)<<24)|(std::uint32_t(point.sourcePad)<<16)|point.parameter;if(!integer(a[8],0,2147483647)||std::uint32_t(a[8])!=route)return done(false);
        if(!std::strcmp(p->key,"waveset_process"))point.value=float(Engine::wavesetProcessAt(std::size_t(a[4])));
        const double duration=std::max(kClipMinimumDurationMs,c->clipDurationMs?c->clipDurationMs:std::uint32_t(std::clamp(240000./t.tempoBpm,50.,120000.)));if(a[3]>=duration)return done(false);point.timeMs=std::uint32_t(a[3]);
        std::bitset<256> windowTakes;int take=0;const ClipTouchSpan* active=nullptr;for(int i=0;i<c->touchCount;++i){const auto& w=c->touchSpans[i];if(w.lane!=lane)continue;windowTakes.set(w.take);double elapsed=double(point.timeMs)-w.startMs;if(elapsed<0)elapsed+=duration;if(elapsed<w.durationMs&&(!active||w.take>=active->take))active=&w;}
        if(active)take=active->take;else for(int i=0;i<c->clipPointCount;++i)if(ThruInstance::clipPointLane(c->clipPoints[i])==lane&&!windowTakes.test(ThruInstance::clipPointTake(c->clipPoints[i])))take=std::max(take,int(ThruInstance::clipPointTake(c->clipPoints[i])));
        point.parameter=ThruInstance::clipPointDescriptor(point.parameter&255u,take);if(!ThruInstance::composerValidPoint(point,std::max(int(c->takeCount),take+1)))return done(false);
        int index=-1;bool found=false;for(int i=0;i<c->clipPointCount;++i){const auto& old=c->clipPoints[i];if(ThruInstance::clipPointLane(old)!=lane)continue;found=true;if(old.timeMs==point.timeMs&&ThruInstance::clipPointTake(old)==take)index=i;}
        const int needed=(index<0?1:0)+(!found&&point.timeMs>0?1:0);if(std::size_t(c->clipPointCount+needed)>kClipPointCapacity)return done(false);
        const bool same=t.composerAuthorOwnerGeneration==t.composerPanelOwnerGeneration.load()&&t.composerUndoPerformance&&!t.composerHistoryUndone&&t.undoAvailable&&t.undoClipIndex==t.activeClip&&t.composerAuthorClip==t.activeClip&&t.composerAuthorParameter==p->id&&t.composerAuthorGesture==std::uint64_t(a[7]);
        if(!same){t.composerPushUndo(3);}
        t.composerAuthorOwnerGeneration=t.composerPanelOwnerGeneration.load();t.composerAuthorClip=t.activeClip;t.composerAuthorParameter=p->id;t.composerAuthorGesture=std::uint64_t(a[7]);
        if(!found&&point.timeMs>0){auto baseline=composerControlPoint(t,*p,part,midiRead(t,*p,part));if(!std::strcmp(p->key,"waveset_process"))baseline.value=float(Engine::wavesetProcessAt(std::size_t(baseline.value)));baseline.timeMs=0;baseline.editorId=nextComposerEventId();c->clipPoints[c->clipPointCount++]=baseline;}
        if(index<0){index=c->clipPointCount++;point.editorId=nextComposerEventId();}else point.editorId=c->clipPoints[index].editorId;c->clipPoints[index]=point;c->takeCount=std::max<std::uint8_t>(c->takeCount,take+1);
        t.composerPrepareEmptyClip();ThruInstance::rebuildClipPointIndex(*c);t.composerPerformanceChanged();return done(true);
    }
    if(kind=="loop"&&n==7){if(!integer(a[2],kClipMinimumDurationMs,kClipMaximumDurationMs)||!integer(a[3],0,1))return done(false);ComposerNoteBudget budget{std::uint32_t(a[2])};for(int i=0;i<c->clipNoteCount;++i)budget.add(c->clipNotes[i].startMs,c->clipNotes[i].durationMs);if(!budget.fits())return done(false);t.composerPushUndo(4);c->clipDurationMs=std::uint32_t(a[2]);if(!c->clipRecorded)c->recordedTempoBpm=t.tempoBpm;c->recordedBeats=float(c->clipDurationMs*c->recordedTempoBpm/60000.);c->timingMode=a[3]>0?ClipTimingMode::beatSync:ClipTimingMode::free;
        for(int i=0;i<c->clipNoteCount;++i){c->clipNotes[i].startMs%=c->clipDurationMs;c->clipNotes[i].durationMs=std::min(c->clipNotes[i].durationMs,c->clipDurationMs);}for(int i=0;i<c->clipPointCount;++i)c->clipPoints[i].timeMs%=c->clipDurationMs;for(int i=0;i<c->touchCount;++i)c->touchSpans[i].startMs%=c->clipDurationMs;t.clipPositionMs=std::fmod(t.clipPositionMs,c->clipDurationMs);ThruInstance::rebuildClipPointIndex(*c);auto ids=t.composerVoiceIds();t.composerCommitNotes(ids);return done(true);}
    if((kind=="note"||kind=="materialnote")&&n==13){
        const bool material=kind=="materialnote";
        const bool deleted=a[material?7:8]>0;
        if(!integer(a[2],0,2147483647)||!integer(a[3],0,kClipMaximumDurationMs)
            ||!integer(a[4],1,kClipMaximumDurationMs)||!integer(a[material?5:6],1,127)
            ||!integer(a[material?6:7],0,material?31:255)||!integer(a[material?7:8],0,1))return done(false);
        if(material){
            if(!t.materialMode||!integer(a[8],1,kLaneCount)||!integer(a[9],0,2147483647))return done(false);
        }else if(!integer(a[5],0,127)||!(integer(a[9],0,t.engineSlotCount()-1)||a[9]==255))return done(false);

        const int pad=int(a[material?6:7]);
        const int lane=material?int(a[8])-1:-1;
        const int velocity=int(a[material?5:6]);
        const auto id=std::uint32_t(a[2]);
        int index=-1;
        for(int i=0;i<c->clipNoteCount;++i)if(id&&c->clipNotes[i].editorId==id)index=i;
        if((id&&index<0)||(!id&&(deleted||c->clipNoteCount>=kClipNoteCapacity)))return done(false);
        const auto old=index>=0?c->clipNotes[index]:ClipNote{};
        const auto start=std::uint32_t(a[3]),length=std::uint32_t(a[4]);
        const auto span=c->clipDurationMs?c->clipDurationMs:std::uint32_t(std::clamp(240000./t.tempoBpm,50.,120000.));
        if(start>=span||length>span)return done(false);
        if(material&&id&&(old.materialLane>=kLaneCount||old.sourcePad>=32))return done(false);
        if(!material&&t.materialMode&&(!id||old.materialLane<kLaneCount))return done(false);
        const bool readdress=material&&!deleted&&(!id||old.sourcePad!=pad||old.materialLane!=lane);
        if(readdress&&(!t.materialMapAvailable(lane)||!a[9]
            ||t.materialMaps[lane].token!=std::uint32_t(a[9])
            ||!t.materialMaps[lane].arrangement.grid[s3g_thru_material::gridIndex(pad)].occupied())){
            finish(false,"Choose a mapped pad in the current Material lane");return true;
        }
        if(!deleted){
            ComposerNoteBudget budget{span};
            for(int i=0;i<c->clipNoteCount;++i)if(i!=index)budget.add(c->clipNotes[i].startMs,c->clipNotes[i].durationMs);
            budget.add(start,length);
            if(!budget.fits()){finish(false,"Eight simultaneous gestures maximum, including across the clip boundary");return true;}
        }

        // Pressure curves use pad and take addresses. Move the points inside the
        // original gate with the gesture when ownership is unambiguous.
        std::bitset<kClipPointCapacity> pressure;
        if(material&&id&&(deleted||pad!=old.sourcePad||start!=old.startMs||length!=old.durationMs)){
            const auto distance=[span](std::uint32_t time,std::uint32_t begin){return (time%span+span-begin%span)%span;};
            const auto overlaps=[&](std::uint32_t aStart,std::uint32_t aLength,std::uint32_t bStart,std::uint32_t bLength){
                return distance(aStart,bStart)<bLength||distance(bStart,aStart)<aLength;
            };
            const auto route=kClipPressureLaneOffset+old.sourcePad;
            for(int i=c->clipPointStarts[route];i<int(c->clipPointStarts[route]+c->clipPointCounts[route]);++i){
                const auto& point=c->clipPoints[i];
                if(ThruInstance::clipPointTake(point)==old.take&&distance(point.timeMs,old.startMs)<old.durationMs)
                    pressure.set(i);
            }
            if(pressure.any()){
                for(int i=0;i<c->clipNoteCount;++i){
                    if(i==index)continue;
                    const auto& other=c->clipNotes[i];
                    if(other.take!=old.take)continue;
                    const bool shared=other.sourcePad==old.sourcePad&&overlaps(old.startMs,old.durationMs,other.startMs,other.durationMs);
                    const bool collision=!deleted&&other.sourcePad==pad&&overlaps(start,length,other.startMs,other.durationMs);
                    if(!shared&&!collision)continue;
                    if(deleted){pressure.reset();break;}
                    finish(false,"This edit would mix pressure from overlapping hits on the same pad and take");return true;
                }
            }
        }

        t.composerPushUndo(2);
        auto ids=t.composerVoiceIds();
        if(id)t.composerProtectNote(id);
        if(deleted){
            t.releaseClipVoice(std::size_t(index));
            std::move(c->clipNotes.begin()+index+1,c->clipNotes.begin()+c->clipNoteCount,c->clipNotes.begin()+index);
            --c->clipNoteCount;
        }else{
            if(index<0){index=c->clipNoteCount++;c->clipNotes[index]={};c->clipNotes[index].editorId=nextComposerEventId();}
            auto& event=c->clipNotes[index];
            event.startMs=start;event.durationMs=length;event.velocity=std::uint8_t(velocity);
            event.sourcePad=std::uint8_t(pad);event.part=t.splitEnabled?std::uint8_t(part+1):0;
            if(material){
                if(!id||old.materialLane!=lane){
                    const auto& program=t.materialPrograms[lane];
                    const auto algorithm=lane==int(t.selectedLane)||!program.initialized?t.controls.algorithm:
                        static_cast<Engine::PlaybackAlgorithm>(int(program.values[int(LockParameter::algorithm)]));
                    const auto sampleMode=lane==int(t.selectedLane)||!program.initialized?t.controls.sampleMode:
                        static_cast<Engine::SampleMode>(int(program.values[int(LockParameter::sampleMode)]));
                    event.note=std::uint8_t(t.settingsForPart(0).root);
                    event.materialLane=std::uint8_t(lane);
                    event.materialLegato=algorithm!=Engine::PlaybackAlgorithm::sample||sampleMode==Engine::SampleMode::loop;
                    event.engineSlot=255;event.engineAlgorithm=std::uint8_t(algorithm);
                }
            }else{
                event.note=std::uint8_t(a[5]);
                if(event.engineSlot!=int(a[9])){
                    event.engineSlot=std::uint8_t(a[9]);
                    if(a[9]<8){const auto& cfg=t.settingsForPart(part).engines;event.engineAlgorithm=cfg.engines[int(a[9])];event.engineVariation=cfg.variations[int(a[9])];}
                    else event.engineAlgorithm=255;
                }
            }
        }
        if(pressure.any()){
            std::uint16_t out=0;
            for(int i=0;i<c->clipPointCount;++i){
                auto point=c->clipPoints[i];
                if(pressure.test(i)){
                    if(deleted)continue;
                    const auto offset=(point.timeMs%span+span-old.startMs%span)%span;
                    const auto scaled=std::min<std::uint64_t>(length-1,(std::uint64_t(offset)*length)/std::max(1u,old.durationMs));
                    point.sourcePad=std::uint8_t(pad);
                    point.timeMs=std::uint32_t((start+scaled)%span);
                }
                c->clipPoints[out++]=point;
            }
            c->clipPointCount=out;
            ThruInstance::rebuildClipPointIndex(*c);
        }
        t.composerCommitNotes(ids,id,deleted);
        return done(true);
    }
    if(kind=="point"&&n==13){if(!integer(a[2],0,2147483647)||!integer(a[3],0,int(ClipPointType::sourceParameter))||!integer(a[4],0,255)||!integer(a[5],0,255)||!integer(a[6],0,kClipTakeLimit-1)||!integer(a[7],0,kClipMaximumDurationMs)||!integer(a[9],0,1))return done(false);
        const auto id=std::uint32_t(a[2]);int index=-1;for(int i=0;i<c->clipPointCount;++i)if(c->clipPoints[i].editorId==id&&id)index=i;
        if((id&&index<0)||(!id&&(a[9]>0||c->clipPointCount>=kClipPointCapacity)))return done(false);
        ClipPoint next=index>=0?c->clipPoints[index]:ClipPoint{};next.type=static_cast<ClipPointType>(int(a[3]));next.parameter=ThruInstance::clipPointDescriptor(int(a[4]),int(a[6]));next.sourcePad=std::uint8_t(a[5]);next.timeMs=std::uint32_t(a[7]);next.value=a[8];
        if(ThruInstance::clipPointLane(next)>=kClipCurveLaneCount||!ThruInstance::composerValidPoint(next,std::max(1,int(a[6])+1))|| (c->clipDurationMs&&next.timeMs>=c->clipDurationMs))return done(false);
        if(index>=0&&(next.type!=c->clipPoints[index].type||next.parameter!=c->clipPoints[index].parameter||next.sourcePad!=c->clipPoints[index].sourcePad))return done(false);
        if(a[9]==0&&!ThruInstance::composerPointInTake(*c,next))return done(false);
        t.composerPushUndo(1);
        if(a[9]>0){std::move(c->clipPoints.begin()+index+1,c->clipPoints.begin()+c->clipPointCount,c->clipPoints.begin()+index);--c->clipPointCount;}
        else{if(index<0){index=c->clipPointCount++;next.editorId=nextComposerEventId();}c->clipPoints[index]=next;c->takeCount=std::max<std::uint8_t>(c->takeCount,int(a[6])+1);}
        t.composerPrepareEmptyClip();ThruInstance::rebuildClipPointIndex(*c);t.composerPerformanceChanged();return done(true);}
    if(kind=="cliptool"&&n==7){if(!integer(a[2],0,9)||!integer(a[3],0,63))return done(false);const int operation=int(a[2]),destination=int(a[3]);t.clearError();
        if(operation==0)t.copyClipToClipboard(t.activeClip);
        else if(operation==1)t.pasteClipFromClipboard(destination);
        else if(operation==2){if(destination==t.activeClip||t.clipSlots[destination].occupied)return done(false);t.copyClipToClipboard(t.activeClip);t.pasteClipFromClipboard(destination);}
        else if(operation==3){if(t.composerUndoPerformance)t.composerRestorePerformanceUndo();else t.restoreUndo();}
        else if(operation==4){t.undoLastClipTake();t.composerUndoPerformance=false;t.composerHistoryClip=-1;}
        else if(operation==9){if(!t.composerHistoryValid()||!t.composerHistoryUndone)return done(false);t.composerRestorePerformanceUndo(true);}
        else {if(operation==8&&!t.sequenceMode())return done(false);t.composerPushUndo(6);if(operation==5){t.releaseClipVoices();c->clipNoteCount=0;}if(operation==6){c->clipPointCount=0;c->touchCount=0;ThruInstance::indexSortedClipPoints(*c);}if(operation==7){t.releaseClipVoices();c->clipNoteCount=c->clipPointCount=c->touchCount=0;ThruInstance::indexSortedClipPoints(*c);}if(operation==8){if(!t.sequenceMode())return done(false);for(auto& lane:t.sequenceLive.tracks){lane.trigs={};lane.generator={};}t.sequenceLive.soundLocks.count=0;t.sequencePlayback=t.sequenceLive;c->sequence=t.sequenceLive;t.invalidateSequenceRecipePlayback();}t.composerPerformanceChanged();}
        return done(!t.lastError[0]);}
    if(kind=="phrase"&&n==13){if(!integer(a[2],0,6)||a[3]<0||a[4]<=a[3]||a[4]>kClipMaximumDurationMs||!std::isfinite(a[5])||!integer(a[6],0,1)||!integer(a[7],0,1)||!integer(a[8],0,1)||!integer(a[9],1,16))return done(false);
        const int op=int(a[2]),copies=int(a[9]);const double start=a[3],end=a[4],amount=a[5],span=end-start;const bool notes=a[6]>0,curves=a[7]>0,allParts=a[8]>0;
        if((op==2&& (amount<.0625||amount>16))||(op==3&&(t.materialMode||!integer(float(amount),-48,48))))return done(false);
        const auto belongs=[&](const ClipNote& note){return allParts||int(note.part?note.part-1:0)==part;};int countNotes=0,countPoints=0;std::bitset<kClipCurveLaneCount> selectedRoutes;
        for(int i=0;i<c->clipNoteCount;++i)if(notes&&belongs(c->clipNotes[i])&&c->clipNotes[i].startMs>=start&&c->clipNotes[i].startMs<end)++countNotes;
        for(int i=0;i<c->clipPointCount;++i)if(curves&&c->clipPoints[i].timeMs>=start&&c->clipPoints[i].timeMs<end&&t.composerPointPart(c->clipPoints[i],part,allParts)){++countPoints;selectedRoutes.set(ThruInstance::clipPointLane(c->clipPoints[i]));}
        if((op==0||op==5)&&(std::size_t(c->clipNoteCount+countNotes*copies)>kClipNoteCapacity||std::size_t(c->clipPointCount+countPoints*copies)>kClipPointCapacity))return done(false);
        const double maxTime=std::max(double(c->clipDurationMs),op==0?end+span*copies:op==2?start+span*amount:op==1||op==5?end+std::max(0.,amount)*(op==5?copies:1):double(c->clipDurationMs));if(maxTime>kClipMaximumDurationMs)return done(false);
        std::array<ClipTouchSpan,128> transformedWindows{};int windowCount=0;bool windowsFit=true;
        const auto addWindow=[&](ClipTouchSpan w,double from,double length){if(length<=0)return;if(windowCount>=128){windowsFit=false;return;}w.startMs=std::uint32_t(std::max(0.,from));w.durationMs=std::uint32_t(std::max(1.,length));transformedWindows[windowCount++]=w;};
        for(int i=0;i<c->touchCount;++i){const auto w=c->touchSpans[i];if(!curves||op==3||!selectedRoutes.test(w.lane)){addWindow(w,w.startMs,w.durationMs);continue;}
            const double oldDuration=std::max(1u,c->clipDurationMs);const int pieces=w.durationMs>=oldDuration?1:double(w.startMs)+w.durationMs>oldDuration?2:1;
            for(int piece=0;piece<pieces;++piece){const double lo=w.durationMs>=oldDuration?0:piece?0:w.startMs,hi=w.durationMs>=oldDuration?oldDuration:piece?double(w.startMs)+w.durationMs-oldDuration:std::min(oldDuration,double(w.startMs)+w.durationMs);const double a=std::max(lo,start),b=std::min(hi,end);
                if(a>=b){addWindow(w,lo,hi-lo);continue;}if(op==0||op==5){addWindow(w,lo,hi-lo);for(int copy=1;copy<=copies;++copy)addWindow(w,a+(op==0?span*copy:amount*copy),b-a);}
                else{addWindow(w,lo,a-lo);addWindow(w,b,hi-b);if(op==2)addWindow(w,start+(a-start)*amount,(b-a)*amount);else if(op==4)addWindow(w,start+end-b,b-a);else if(op==6){const double grid=std::max(1.,amount),at=std::round(a/grid)*grid,to=std::round(b/grid)*grid;addWindow(w,at,std::max(1.,to-at));}else addWindow(w,a+amount,b-a);}
            }
        }
        if(!windowsFit)return done(false);
        if(notes){ComposerNoteBudget budget{std::uint32_t(maxTime)};
            for(int i=0;i<c->clipNoteCount;++i){const auto& event=c->clipNotes[i];double at=event.startMs,length=event.durationMs;const bool selected=belongs(event)&&at>=start&&at<end;
                if(selected&&(op==0||op==5)){for(int copy=1;copy<=copies;++copy)budget.add(std::uint32_t(std::max(0.,at+(op==0?span*copy:amount*copy))),std::uint32_t(length));}
                else if(selected&&op!=3){if(op==2){at=start+(at-start)*amount;length=std::max(1.,length*amount);}else if(op==4)at=std::max(start,start+end-at-length);else if(op==6)at=std::round(at/std::max(1.,amount))*std::max(1.,amount);else at+=amount;}
                budget.add(std::uint32_t(std::max(0.,at)),std::uint32_t(length));
            }if(!budget.fits())return done(false);
        }
        t.composerPushUndo(5);auto ids=t.composerVoiceIds();const auto noteCount=c->clipNoteCount,pointCount=c->clipPointCount;
        auto time=[&](double x,double offset){return op==2?start+(x-start)*amount:op==4?start+end-x:op==6?std::round(x/std::max(1.,amount))*std::max(1.,amount):x+offset;};
        for(int i=0;i<noteCount;++i){auto& event=c->clipNotes[i];if(!notes||!belongs(event)||event.startMs<start||event.startMs>=end)continue;t.composerProtectNote(t.composerNoteId(event));
            if(op==0||op==5){for(int copy=1;copy<=copies;++copy){auto n=event;n.editorId=nextComposerEventId();n.startMs=std::uint32_t(std::max(0.,double(n.startMs)+(op==0?span*copy:amount*copy)));c->clipNotes[c->clipNoteCount++]=n;}}
            else if(op==3)event.note=std::uint8_t(std::clamp(int(event.note)+int(amount),0,127));
            else{event.startMs=std::uint32_t(std::max(0.,op==4?std::max(start,start+end-event.startMs-event.durationMs):time(event.startMs,amount)));if(op==2)event.durationMs=std::uint32_t(std::max(1.,event.durationMs*amount));}
        }
        for(int i=0;i<pointCount;++i){auto& event=c->clipPoints[i];if(!curves||event.timeMs<start||event.timeMs>=end||!t.composerPointPart(event,part,allParts))continue;
            if(op==0||op==5){for(int copy=1;copy<=copies;++copy){auto p=event;p.editorId=nextComposerEventId();p.timeMs=std::uint32_t(std::max(0.,double(p.timeMs)+(op==0?span*copy:amount*copy)));c->clipPoints[c->clipPointCount++]=p;}}
            else if(op!=3)event.timeMs=std::uint32_t(std::max(0.,time(event.timeMs,amount)));
        }
        // Transform selected window sections and retain ownership outside the
        // selected phrase. Preparation below was capacity-checked before edits.
        c->touchCount=std::uint16_t(windowCount);c->touchSpans=transformedWindows;
        c->clipDurationMs=std::uint32_t(maxTime);c->recordedBeats=float(maxTime*c->recordedTempoBpm/60000.);for(int i=0;i<c->clipNoteCount;++i){c->clipNotes[i].startMs%=c->clipDurationMs;c->clipNotes[i].durationMs=std::min(c->clipNotes[i].durationMs,c->clipDurationMs);}for(int i=0;i<c->touchCount;++i)c->touchSpans[i].startMs%=c->clipDurationMs;for(int i=0;i<c->clipPointCount;++i)c->clipPoints[i].timeMs%=c->clipDurationMs;ThruInstance::rebuildClipPointIndex(*c);t.composerCommitNotes(ids);return done(true);
    }
    return false;
}
