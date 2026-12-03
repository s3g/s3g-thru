// One shared clock. The persisted/manual BPM never contains modulation output.
float effectiveTempoBpm=120, timingAutomationBpm=120, timingRecordStartBpm=120;
float timingRecordReferenceBpm=120;
bool timingBpmApplied=false,timingCurveActive=false,timingLfoActive=false;
bool timingRecordBeatSync=false,timingTakeCaptured=false,timingClockOverride=false;
bool timingExternallyOwned()const{return (midiSyncSource&&midiClockLocked)||(patternRenderOnly&&timingClockOverride);}
float playbackTempoBpm()const{return timingBpmApplied?effectiveTempoBpm:tempoBpm;}
int timingFlags()const{return (timingCurveActive?1:0)|(timingLfoActive?2:0)|(timingExternallyOwned()?4:0);}
void resolveSharedTiming(){
 timingAutomationBpm=tempoBpm;timingCurveActive=timingLfoActive=timingBpmApplied=false;
 if(!timingExternallyOwned()){
  const auto* c=activeClipSlot();float value=0;
  if(clipPlaying&&!(clipRecording&&timingTakeCaptured)&&c&&c->clipPointCounts[kClipTimingOffset]&&sampleClipCurve(*c,kClipTimingOffset,clipPositionMs,true,value)){
   timingAutomationBpm=clampValue(value,1.f,999.f);timingCurveActive=true;
  }
  constexpr int dest=388;
  static_assert(s3g_thru_lfo::destinations[dest].parameter==-12,"Stable tempo destination changed");
  if(dest&&controlLfoRouted){const auto modulation=controlLfoModulation(4,dest,-1);timingLfoActive=modulation.routed;
   effectiveTempoBpm=s3g_thru_lfo::mapped(s3g_thru_lfo::destinations[dest],timingAutomationBpm,modulation);
  }else effectiveTempoBpm=timingAutomationBpm;
 }else effectiveTempoBpm=tempoBpm;
 effectiveTempoBpm=clampValue(effectiveTempoBpm,1.f,999.f);
 timingBpmApplied=timingCurveActive||timingLfoActive;
}
void beginTimingRecording(){
 timingTakeCaptured=false;timingRecordStartBpm=tempoBpm;
 timingRecordReferenceBpm=playbackTempoBpm();
 const auto* c=activeClipSlot();timingRecordBeatSync=c&&c->timingMode==ClipTimingMode::beatSync;
 if(clipReplacing&&c)activeClipSlot()->recordedTempoBpm=timingRecordReferenceBpm;
}
void clearTimingAutomation(){
 auto* c=activeClipSlot();if(!c||clipRecording||!c->clipPointCounts[kClipTimingOffset])return;
 pushClipUndo(activeClip);std::size_t to=0;
 for(int i=0;i<c->clipPointCount;++i)if(c->clipPoints[i].type!=ClipPointType::timing)c->clipPoints[to++]=c->clipPoints[i];
 c->clipPointCount=std::uint16_t(to);to=0;
 for(int i=0;i<c->touchCount;++i)if(c->touchSpans[i].lane!=kClipTimingOffset)c->touchSpans[to++]=c->touchSpans[i];
 c->touchCount=std::uint16_t(to);rebuildTouchLanes(*c);indexSortedClipPoints(*c);composerPerformanceChanged();
}
bool setTimingBpm(float value){
 if(!std::isfinite(value)||timingExternallyOwned())return false;
 value=clampValue(value,1.f,999.f);if(value==tempoBpm){if(!clipRecording){clearTimingAutomation();resolveSharedTiming();}return true;}
 const float before=tempoBpm;
 if(clipRecording){
  const auto time=clipCaptureTimeMs();const auto* c=activeClipSlot();
  if(!timingTakeCaptured){
   if(c&&!c->clipPointCounts[kClipTimingOffset])captureClipPoint(ClipPointType::timing,0,0,timingRecordStartBpm,0,true);
   if(time>0)captureClipPoint(ClipPointType::timing,0,0,!clipReplacing&&timingCurveActive?timingAutomationBpm:before,time-1,true);
   timingTakeCaptured=true;
  }
  captureClipPoint(ClipPointType::timing,0,0,value);
 }else clearTimingAutomation();
 tempoBpm=value;resolveSharedTiming();markPersistentStateDirty();
 postPatternCommand(7,int(std::lround(value*1000)));
 return true;
}

// Shared groove changes scheduling, never the audio reader's playback speed.
void setTimingSwing(float value) {
 if(!std::isfinite(value))return;
 const float next=clampValue(value,.5f,.75f);
 if(next==tempoSwing)return;
 for(int p=0;p<4;++p){
  const auto rate=clampValue(sequenceLastRate[p]>=0?sequenceLastRate[p]:sequencePlayback.tracks[p].rate,0,int(s3g_thru_sequence::rates.size())-1);
  const double span=s3g_thru_sequence::rates[rate];
  const double base=sequenceBeat+sequenceBeatOffsets[p];
  const double phase=sequenceMusicalBeat(p,span);
  const double unwarped=s3g_thru_swing::unwarp(base/span,tempoSwing);
  sequenceBeatOffsets[p]=s3g_thru_swing::warp(unwarped,next)*span-sequenceBeat;
  retainSequenceWarpPhase(p,phase,span,next);
 }
 tempoSwing=next;markPersistentStateDirty();
 postPatternCommand(9,int(std::lround(next*1000000)));
}
double clipSwingTime(const ClipSlot& clip,double position,bool inverse)const{
 if(clip.timingMode!=ClipTimingMode::beatSync)return position;
 const double beatMs=60000./std::max(1.f,clip.recordedTempoBpm);
 const bool warp=s3g_thru_warp::enabled(clip.warps);
 const double period=sequenceSharedWarp.period>0&&(&clip==activeClipSlot())?sequenceSharedWarp.period:0;
 if(inverse&&warp)position=clip.warpMap.clip(position,clip.clipDurationMs,beatMs,true,period);
 position=s3g_thru_swing::clip(position,clip.clipDurationMs,beatMs/4,tempoSwing,inverse);
 return inverse||!warp?position:clip.warpMap.clip(position,clip.clipDurationMs,beatMs,false,period);
}

const s3g_thru_warp::Map* sequenceWarpMap()const{
 const auto* c=activeClipSlot();return c&&s3g_thru_warp::enabled(c->warps)&&c->warpMap.active?&c->warpMap:nullptr;
}
double sequenceWarpBeat(double beat,bool inverse=false)const{
 const auto* map=sequenceWarpMap();return map?map->map(beat,inverse):beat;
}
double sequenceLocalBeat(int part)const{
 return sequenceBeat+(sequenceBeatOffsets[part]+(sequenceWarpMap()?sequenceWarpOffsets[part]:0));
}
std::array<double,4> sequenceSchedulingOffsets()const{
 auto offsets=sequenceBeatOffsets;if(sequenceWarpMap())for(int p=0;p<4;++p)offsets[p]+=sequenceWarpOffsets[p];return offsets;
}
s3g_thru_sequence::Timing sequenceTiming(float swing)const{
 const auto* map=sequenceWarpMap();
 return {map,map?sequenceSharedWarp:s3g_thru_sequence::SharedWarp{},swing};
}
double sequenceMusicalBeat(int part,double step)const{
 const auto timing=sequenceTiming(tempoSwing);
 return timing.authored(sequenceBeat,sequenceBeatOffsets[part]+(timing.map?sequenceWarpOffsets[part]:0),step);
}
void retainSequenceWarpPhase(int part,double beat,double step,float swing){
 const auto timing=sequenceTiming(swing);
 if(!timing.map)sequenceWarpOffsets[part]=0;
 else if(timing.shared.period>0)
  sequenceWarpOffsets[part]=beat-timing.authored(sequenceBeat,0,step)-sequenceBeatOffsets[part];
 else sequenceWarpOffsets[part]=timing.elapsed(beat,0,step)-sequenceBeat-sequenceBeatOffsets[part];
}
void syncSequenceWarpReference(){
 using namespace s3g_thru_sequence;
 const auto* clip=activeClipSlot();
 const int reference=clip&&sequenceMode()?s3g_thru_warp::referenceLane(clip->warps.cycle):-1;
 if(reference<0){sequenceSharedWarp={};return;}
 const auto current=sequenceTiming(tempoSwing);
 if(!current.map){sequenceSharedWarp={};return;}
 const auto& lane=sequencePlayback.tracks[reference];
 const auto [origin,steps]=sequenceDirections[reference].cycleGrid(lane,sequenceLaneTick(reference,lane.rate));
 const double step=rates[lane.rate];
 const double beatOrigin=origin*step-sequenceSchedulingOffsets()[reference];
 const double period=steps*step;
 if(period==sequenceSharedWarp.period&&step==sequenceSharedWarp.step
     &&std::abs(beatOrigin-sequenceSharedWarp.beatOrigin)<1e-10)return;
 const double beat=current.shared.period>0?current.authored(sequenceBeat,0,step):sequenceBeat;
 const Timing next{current.map,{period,step,beatOrigin,0},tempoSwing};
 sequenceSharedWarp=next.shared;
 sequenceSharedWarp.timeOrigin=sequenceBeat-next.elapsed(beat,0,step);
}
void returnToUnwarpedSequence(){
 sequenceWarpOffsets.fill(0);
 sequenceSharedWarp={};
 // Returning to the base clock can move backwards. Do not let future tick
 // history suppress new onsets; retained voices keep their timed releases.
 sequenceEmittedTick.fill(-1);sequenceWindowStarts={};sequenceLastHits={};
 for(auto& lane:sequenceLastEvent)for(auto& step:lane)step.fill(-1);
 for(int p=0;p<4;++p){
  const auto& lane=sequenceRunning()?sequencePlayback.tracks[p]:sequenceLive.tracks[p];
  sequenceDirections[p].reset(lane);sequenceCursor[p]=sequenceLaneCursor(p,lane);
  sequencePublishedCursor[p].store(sequenceCursor[p],std::memory_order_release);
 }
}
static int warpKey(const char* key,int& pass){
 pass=-1;if(!std::strcmp(key,"warp_enabled"))return 8;if(!std::strcmp(key,"warp_cycle"))return 9;
 if(std::strncmp(key,"warp",4)||key[4]<'1'||key[4]>'4'||key[5]!='_')return -1;
 const char* fields[]{"type","from","to","div","shape","grid","pulses","mix"};
 for(int i=0;i<8;++i)if(!std::strcmp(key+6,fields[i])){pass=key[4]-'1';return i;}
 return -1;
}
bool warpParameterValue(const char* key,float& v)const{
 int pass=0;const int f=warpKey(key,pass);if(f<0)return false;
 const auto* c=activeClipSlot();const s3g_thru_warp::Config blank{};const auto& cfg=c?c->warps:blank;
 v=f==8?float(cfg.enabled):f==9?float(cfg.cycle):s3g_thru_warp::value(cfg.stages[pass],f);return true;
}
double warpDisplayBeats(const s3g_thru_warp::Config& cfg)const{
 const int reference=s3g_thru_warp::referenceLane(cfg.cycle);
 if(reference<0||!sequenceMode())return s3g_thru_warp::fixedBeats(cfg.cycle);
 if(sequenceSharedWarp.period>0)return sequenceSharedWarp.period;
 const auto& lane=sequenceLive.tracks[reference];
 return s3g_thru_sequence::directionPeriod(lane,lane.direction)*s3g_thru_sequence::rates[lane.rate];
}
int formatWarpState(char* buffer,int capacity)const{
 if(!buffer||capacity<1)return -1;
 const auto* clip=activeClipSlot();const s3g_thru_warp::Config straight{};const auto& cfg=clip?clip->warps:straight;
 int at=0;
 const auto append=[&](const char* format,auto... args){if(at<0)return;const int n=std::snprintf(buffer+at,capacity-at,format,args...);if(n<0||n>=capacity-at){at=-1;buffer[0]=0;}else at+=n;};
 append("{\"v\":1,\"clip\":%d,\"swing\":%.8g,\"cycleBeats\":%.8g,\"values\":[%d,%d",
      activeClip,double(tempoSwing)*100,warpDisplayBeats(cfg),cfg.enabled?1:0,cfg.cycle);
 for(const auto& pass:cfg.stages)for(int f=0;f<8;++f)append(",%.8g",double(s3g_thru_warp::value(pass,f)));
 append("%s","]}");return at;
}
bool setWarpParameter(const char* key,const char* text){
 int pass=0;const int f=warpKey(key,pass);if(f<0)return false;
 char* end=nullptr;const float v=std::strtof(text,&end);if(end==text||*end||!std::isfinite(v))return true;
 auto* c=activeClipSlot();if(!c)return true;
 auto cfg=c->warps;
 if(f==8)cfg.enabled=v>=.5f;else if(f==9)cfg.cycle=int(std::round(clampValue(v,0.f,float(s3g_thru_warp::cycleCount-1))));
 else s3g_thru_warp::set(cfg.stages[pass],f,v);
 bool unchanged=cfg.enabled==c->warps.enabled&&cfg.cycle==c->warps.cycle;
 for(int p=0;p<4&&unchanged;++p)for(int f=0;f<8;++f)if(s3g_thru_warp::value(cfg.stages[p],f)!=s3g_thru_warp::value(c->warps.stages[p],f))unchanged=false;
 if(unchanged)return true;
 s3g_thru_warp::Map next;next.compile(cfg);
 const auto previous=sequenceTiming(tempoSwing);
 const bool wasActive=previous.map!=nullptr;
 const bool retime=wasActive!=next.active||(wasActive&&next.active&&
     (cfg.cycle!=c->warps.cycle||previous.map->ramp!=next.ramp));
 std::array<double,4> phase{},steps{};
 const double sharedBeat=previous.shared.period>0?previous.authored(sequenceBeat,0,1):sequenceBeat;
 if(retime&&next.active)for(int p=0;p<4;++p){
  const int rate=sequenceLastRate[p]>=0?sequenceLastRate[p]:sequencePlayback.tracks[p].rate;
  steps[p]=s3g_thru_sequence::rates[rate];
  phase[p]=sequenceMusicalBeat(p,steps[p]);
 }
 c->warps=cfg;c->warpMap=next;
 if(retime&&next.active){
  sequenceSharedWarp={};
  const int reference=sequenceMode()?s3g_thru_warp::referenceLane(cfg.cycle):-1;
  if(reference>=0){
   const auto& lane=sequencePlayback.tracks[reference];
   sequenceSharedWarp={s3g_thru_sequence::directionPeriod(lane,lane.direction)*steps[reference],
       steps[reference],sharedBeat,sequenceBeat};
  }
  for(int p=0;p<4;++p)retainSequenceWarpPhase(p,phase[p],steps[p],tempoSwing);
  syncSequenceWarpReference();
 }else if(retime)returnToUnwarpedSequence();

 c->occupied=activeClipOccupied=true;markPersistentStateDirty();
 // Outgoing fade playback keeps its own saved ramp; edits target this clip.
 return true;
}
static bool writeTimingWarps(std::FILE* file,const std::array<ClipSlot,kClipSlotCount>& clips){
 if(!writeU32(file,0x31505257u))return false;
 for(const auto& c:clips){if(!s3g_thru_warp::valid(c.warps)||!writeU32(file,c.warps.enabled?1:0)||!writeU32(file,c.warps.cycle))return false;
  for(const auto& p:c.warps.stages)for(int f=0;f<8;++f)if(!writeF32(file,s3g_thru_warp::value(p,f)))return false;
 }return true;
}
static bool readTimingWarps(std::FILE* file,std::array<ClipSlot,kClipSlotCount>& clips){
 std::uint32_t magic=0;if(!readU32(file,magic)||magic!=0x31505257u)return false;
 for(auto& c:clips){std::uint32_t on=0,cycle=0;if(!readU32(file,on)||on>1||!readU32(file,cycle)||cycle>=s3g_thru_warp::cycleCount)return false;c.warps.enabled=on;c.warps.cycle=int(cycle);
  for(auto& p:c.warps.stages){std::array<float,8> v{};for(auto& x:v)if(!readF32(file,x)||!std::isfinite(x))return false;
   if(v[0]<0||v[0]>2||v[0]!=std::floor(v[0]))return false;
   p={int(v[0]),v[1],v[2],v[3],v[4],v[5],v[6],v[7]};if(!s3g_thru_warp::valid(p))return false;
  }c.warpMap.compile(c.warps);
 }return true;
}
