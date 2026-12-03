#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <iostream>
#include <chrono>
static void near(double a,double b,double e=1.e-5){if(std::abs(a-b)>e){std::cerr<<"Expected "<<b<<" got "<<a<<"\n";std::abort();}}
static s3g_thru_warp::Config config(){s3g_thru_warp::Config c;c.enabled=true;c.stages[0].type=1;c.stages[0].div=2;c.stages[0].shape=1.71f;c.stages[0].mix=.8f;c.stages[1].type=2;c.stages[1].from=.5f;c.stages[1].mix=.15f;return c;}
static void math(){
 using namespace s3g_thru_warp;Map m;for(double x=-8;x<12;x+=.01)near(m.map(x),x);
 auto cfg=config();assert(valid(cfg));m.compile(cfg);assert(m.active);assert(m.time(.25)>.25);
 for(int cycle=0;cycle<6;++cycle){cfg.cycle=cycle;m.compile(cfg);
  double last=-1.e9;for(double x=-12;x<70;x+=.0037){const auto y=m.map(x);assert(y>last);near(m.map(y,true),x,2.e-5);near(m.map(x+m.beats)-y,m.beats,2.e-5);last=y;}
  for(double duration:{37.,325.,700.,2000.,2345.,11000.})for(int n=0;n<=200;++n){const double x=duration*n/200,y=m.clip(x,duration,500.);near(m.clip(y,duration,500.,true),x,.0001);if(n==200)near(y,duration);}
 }
 // Extreme overlapping, almost-flat passes retain a unique bounded inverse.
 cfg.cycle=2;for(auto& p:cfg.stages){p.type=2;p.from=.13f;p.to=.99f;p.grid=64;p.pulses=1;p.mix=1;}m.compile(cfg);
 for(int i=1;i<=size;++i)assert(m.ramp[i]-m.ramp[i-1]>=.0624f/size);
 cfg.enabled=false;m.compile(cfg);assert(!m.active);near(m.map(1.123),1.123);for(int i=0;i<=size;++i)near(m.ramp[i],double(i)/size,1e-7);
}
static void scheduling(){
 using namespace s3g_thru_sequence;s3g_thru_warp::Map map;map.compile(config());Pattern p;p.active=true;
 for(int l=0;l<4;++l){auto& t=p.tracks[l];t.enabled=true;t.length=9+2*l;t.rate=4+l;t.direction=l;t.rotation=l;
  for(int n=0;n<32;++n){auto& s=t.trigs[n];s.enabled=n%3!=1;s.micro=n%2?.41f:-.37f;s.probability=.72f;s.cycleEvery=2;s.cycleHit=n%2+1;setCount(s,1+n%8);}}
 for(int sr:{44100,48000})for(double swing:{.5,.6,.75}){
  auto timeline=[&](int block){std::vector<std::array<std::int64_t,5>> all;EventList events;
   for(int n=0;n<sr*2;n+=block){schedule(p,n*2./sr,2./sr,std::min(block,sr*2-n),events,{},nullptr,swing,&map);assert(!events.overflow);
    for(int i=0;i<events.size;++i){const auto& e=events.items[i];all.push_back({n+e.offset,e.lane,e.step,e.child,e.tick});}}
   return all;};assert(timeline(1)==timeline(31));assert(timeline(31)==timeline(128));assert(timeline(128)==timeline(511));
 }
}
static void activeAudio(){
 auto t=std::make_unique<ThruInstance>();assert(t->prepare(nullptr));t->stopBackgroundWork();
 t->setPatternLookahead(0);t->setPerformanceMode(6);t->launchQuantize=LaunchQuantize::off;
 for(int p=0;p<4;++p){t->selectSplitPart(p,false);setParam(t.get(),"algorithm","17");auto& lane=t->sequenceLive.tracks[p];lane.enabled=true;lane.length=9+2*p;lane.rate=6;lane.timeMode=true;lane.timeMs=500;for(auto& trig:lane.trigs)trig.enabled=true;}
 t->commitSequenceEdit();auto& clip=*t->activeClipSlot();clip.warps=config();clip.warpMap.compile(clip.warps);
 t->setTimingBpm(180);t->setClipPlaying(true);std::array<int16_t,256> out{};double energy=0;int peakVoices=0;
 for(int n=0;n<700;++n){t->render(out.data(),128);std::array<int,4> count{};for(const auto& voice:t->voices)if(voice.active){assert(voice.part>=0&&voice.part<4);++count[voice.part];}int active=0;for(int value:count){assert(value<=2);active+=value;}peakVoices=std::max(peakVoices,active);for(auto value:out)energy+=double(value)*value;}
 assert(energy>1000&&peakVoices==8);for(int p=0;p<4;++p)assert(t->sequenceEventCount[p]>8);
 t->setClipPlaying(false);for(int n=0;n<50;++n)t->render(out.data(),128);for(const auto& voice:t->voices)assert(!voice.held);
 std::cout<<"Warp active audio: four FM lanes, eight-voice cap/stealing, repeated warped onsets, nonzero stereo output and Stop releases PASS\n";
}
static void bypass(){
 // Config is authoritative even if a copied compiled table is stale.
 {
  auto t=std::make_unique<ThruInstance>();assert(t->prepare(nullptr));t->stopBackgroundWork();auto& c=*t->activeClipSlot();c.timingMode=ClipTimingMode::beatSync;c.recordedTempoBpm=120;c.clipDurationMs=2000;c.warps=config();c.warpMap.compile(c.warps);assert(t->sequenceWarpMap());
  c.warps.enabled=false;assert(c.warpMap.active&&!t->sequenceWarpMap());near(t->clipSwingTime(c,321,false),321);near(t->clipSwingTime(c,321,true),321);
  c.warps.enabled=true;for(auto& p:c.warps.stages)p.type=0;assert(!t->sequenceWarpMap());near(t->clipSwingTime(c,321,false),321);
  c.warps=config();for(auto& p:c.warps.stages)p.mix=0;assert(!t->sequenceWarpMap());near(t->clipSwingTime(c,321,false),321);
  t->setTimingSwing(.64f);near(t->clipSwingTime(c,125,false),160,1e-4);assert(!t->sequenceWarpMap());
 }
 for(int method=0;method<3;++method)for(int rate:{3,4,6,8}){
  auto t=std::make_unique<ThruInstance>();assert(t->prepare(nullptr));t->stopBackgroundWork();t->setPatternLookahead(0);t->setPerformanceMode(6);t->setTimingBpm(240);t->launchQuantize=LaunchQuantize::off;
  t->selectSplitPart(0,false);setParam(t.get(),"algorithm","17");auto& lane=t->sequenceLive.tracks[0];lane.enabled=true;lane.length=9;lane.rate=rate;lane.timeMode=true;lane.timeMs=20;for(auto& trig:lane.trigs)trig.enabled=true;t->commitSequenceEdit();
  setParam(t.get(),"warp1_type","1");setParam(t.get(),"warp1_div","1");setParam(t.get(),"warp1_shape","2.5");setParam(t.get(),"warp2_type","2");setParam(t.get(),"warp2_mix",".15");setParam(t.get(),"warp_enabled","1");t->setClipPlaying(true);
  std::array<int16_t,256> out{};for(int n=0;n<511;++n)t->render(out.data(),128);
  const auto base=t->sequenceBeatOffsets;
  if(method==0)setParam(t.get(),"warp_enabled","0");
  else if(method==1){setParam(t.get(),"warp1_type","0");assert(t->activeClipSlot()->warpMap.active);setParam(t.get(),"warp2_type","0");}
  else{setParam(t.get(),"warp1_mix","0");assert(t->activeClipSlot()->warpMap.active);setParam(t.get(),"warp2_mix","0");}
  assert(!t->sequenceWarpMap()&&!t->activeClipSlot()->warpMap.active);assert((t->sequenceBeatOffsets==base&&t->sequenceWarpOffsets==std::array<double,4>{}));
  const double interval=t->sampleRate*60.*s3g_thru_sequence::rates[rate]/t->playbackTempoBpm();
  int lastEvent=-1,lastCursor=-1,events=0,cursors=0;auto count=t->sequenceEventCount[0];int cursor=t->sequencePublishedCursor[0].load();double energy=0;
  const int blocks=int(std::ceil(interval*14/128))+16;
  for(int n=0;n<blocks;++n){t->render(out.data(),128);const int now=n*128;
   if(t->sequenceEventCount[0]!=count){assert(t->sequenceEventCount[0]==count+1);if(lastEvent>=0)assert(std::abs((now-lastEvent)-interval)<=129);lastEvent=now;count=t->sequenceEventCount[0];++events;}
   const int next=t->sequencePublishedCursor[0].load();if(next!=cursor){if(cursors>1)assert(std::abs((now-lastCursor)-interval)<=129);lastCursor=now;cursor=next;++cursors;}
   for(auto x:out)energy+=double(x)*x;
  }
  assert(events>=12&&cursors>=12&&energy>1000);
 }
 std::cout<<"Warp bypass: global Off, all pass types Off, all mixes zero, 1/8..1/64, restored base phase, uniformly timed audio onsets and pad cursors PASS\n";
}
static void emptyMaster(){
 auto t=std::make_unique<ThruInstance>();assert(t->prepare(nullptr));t->stopBackgroundWork();t->setPerformanceMode(6);
 t->sequenceBeat=1.123;t->sequenceBeatOffsets={.1,-.2,.3,-.4};
 const auto offsets=t->sequenceBeatOffsets;const auto beat=t->sequenceBeat;
 const auto events=t->sequenceLastEvent;const auto emitted=t->sequenceEmittedTick;
 setParam(t.get(),"warp_enabled","1");
 assert(t->activeClipSlot()->warps.enabled&&!t->sequenceWarpMap());
 assert(t->sequenceBeatOffsets==offsets);assert(t->sequenceBeat==beat);assert(t->sequenceLastEvent==events&&t->sequenceEmittedTick==emitted);
 const auto revision=t->persistentRevision;for(int i=0;i<32;++i)setParam(t.get(),"warp_enabled","1");assert(t->persistentRevision==revision);
 for(const char* key:{"warp_cycle","warp1_shape","warp2_from","warp3_grid","warp4_mix"}){
  setParam(t.get(),key,!std::strcmp(key,"warp_cycle")?"5":!std::strcmp(key,"warp3_grid")?"16":!std::strcmp(key,"warp4_mix")?".5":!std::strcmp(key,"warp2_from")?".2":"2.8");
  assert(!t->sequenceWarpMap()&&t->sequenceBeatOffsets==offsets&&t->sequenceBeat==beat);
 }
 setParam(t.get(),"warp_enabled","0");assert(t->sequenceBeatOffsets==offsets);
 std::cout<<"Empty Warp master: unchanged exact phase/event state and no redundant saves PASS\n";
}
static std::unique_ptr<ThruInstance> referenceSequence(){
 auto t=std::make_unique<ThruInstance>();assert(t->prepare(nullptr));t->stopBackgroundWork();t->setPerformanceMode(6);t->setPatternLookahead(0);t->launchQuantize=LaunchQuantize::off;t->setTimingBpm(240);
 for(int p=0;p<4;++p){t->selectSplitPart(p,false);setParam(t.get(),"algorithm","17");setParam(t.get(),"fm_noise","0");auto& lane=t->sequenceLive.tracks[p];lane.enabled=true;lane.length=9+p*2;lane.rate=p%2?6:4;lane.timeMode=true;lane.timeMs=25;for(auto& trig:lane.trigs)trig.enabled=true;}
 t->commitSequenceEdit();t->setClipPlaying(true);return t;
}
static void restoreBaseTimeline(){
 for(int method=0;method<3;++method){
  auto test=referenceSequence(),reference=referenceSequence();std::array<int16_t,256>a{},b{};
  for(int n=0;n<127;++n){test->render(a.data(),128);reference->render(b.data(),128);assert(a==b);}
  setParam(test.get(),"warp_enabled","1");
  std::string view;for(const char* key:{"tempo_bpm","tempo_swing","midi_sync_source","midi_sync_transport","launch_quantize","pattern_fade_lookahead","warp_enabled","warp_cycle"}){const auto* p=midiParameterForKey(key);if(!view.empty())view+=';';view+=p?"-1:"+std::to_string(p->id):"-1:-1";}setParam(test.get(),"midi_view",view.c_str());
  std::array<char,8192> menu{};
  for(int n=0;n<333;++n){
   // Exact native traffic used by a playing TIMING page is read-only.
   assert(getParam(test.get(),"ui_poll_fast",menu.data(),menu.size())>0);assert(getParam(test.get(),n%2?"ui_poll_warps":"ui_poll_composition",menu.data(),menu.size())>0);
   test->render(a.data(),128);reference->render(b.data(),128);assert(a==b);for(int p=0;p<4;++p)assert(test->sequencePublishedCursor[p].load()==reference->sequencePublishedCursor[p].load());
  }
  setParam(test.get(),"warp1_type","1");setParam(test.get(),"warp1_shape","2.8");assert(test->sequenceWarpMap());
  for(int n=0;n<407;++n){test->render(a.data(),128);reference->render(b.data(),128);}
  // RATE/Swing edits must preserve the same underlying lane phase as the
  // reference, independently of the active Warp's continuity corrections.
  test->selectSplitPart(0,false);reference->selectSplitPart(0,false);setParam(test.get(),"seq_rate","6");setParam(reference.get(),"seq_rate","6");
  test->render(a.data(),128);reference->render(b.data(),128);test->setTimingSwing(.63f);reference->setTimingSwing(.63f);
  for(int n=0;n<211;++n){test->render(a.data(),128);reference->render(b.data(),128);}
  for(int p=0;p<4;++p)near(test->sequenceBeatOffsets[p],reference->sequenceBeatOffsets[p],1e-9);
  if(method==0)setParam(test.get(),"warp_enabled","0");else setParam(test.get(),method==1?"warp1_type":"warp1_mix","0");
  assert(!test->sequenceWarpMap());
  for(int p=0;p<4;++p){assert(test->sequenceWarpOffsets[p]==0);assert(test->sequencePublishedCursor[p].load()==reference->sequencePublishedCursor[p].load());}
  for(int n=0;n<1200;++n){const auto before=test->sequenceEventCount,base=reference->sequenceEventCount;test->render(a.data(),128);reference->render(b.data(),128);
   for(int p=0;p<4;++p){assert(test->sequenceEventCount[p]-before[p]==reference->sequenceEventCount[p]-base[p]);assert(test->sequencePublishedCursor[p].load()==reference->sequencePublishedCursor[p].load());}
  }
  test->setClipPlaying(false);for(int n=0;n<100;++n)test->render(a.data(),128);for(const auto& voice:test->voices)assert(!voice.held);
  auto copy=std::make_unique<ThruInstance>();assert(copy->prepare(nullptr));copy->stopBackgroundWork();test->sequenceWarpOffsets={.1,.2,.3,.4};test->copySequenceRuntimeTo(*copy);assert(copy->sequenceWarpOffsets==test->sequenceWarpOffsets);test->resetSequenceClock();assert((test->sequenceWarpOffsets==std::array<double,4>{}));
 }
 std::cout<<"Warp reference render: empty master is sample-identical; three bypass methods restore baseline RATE/Swing phases, every onset/cursor across odd-length lanes, releases and runtime copies PASS\n";
}

static void sharedLaneCycles(){
 using namespace s3g_thru_sequence;
 auto t=referenceSequence();
 t->setClipPlaying(false);
 for(int p=0;p<4;++p){
  auto& track=t->sequenceLive.tracks[p];
  track.length=p==0?13:10;
  track.rate=4;
 }
 t->commitSequenceEdit();
 setParam(t.get(),"warp1_type","1");
 setParam(t.get(),"warp1_shape","2.5");
 setParam(t.get(),"warp_enabled","1");
 setParam(t.get(),"warp_cycle","6");
 t->setTimingSwing(.66f);
 t->setClipPlaying(true);
 std::array<int16_t,256> audio{};
 for(int i=0;i<10;++i)t->render(audio.data(),128);
 near(t->sequenceSharedWarp.period,3.25);
 near(t->sequenceSharedWarp.timeOrigin,0);
 const auto timing=t->sequenceTiming(t->tempoSwing);
 near(timing.elapsed(13*.25,0,.25),3.25);
 near(timing.elapsed(26*.25,0,.25),6.5);
 assert(std::abs(timing.elapsed(20*.25,0,.25)-timing.elapsed(10*.25,0,.25)-2.5)>.01);
 near(timing.elapsed(1.5+.25,.25,.25),timing.elapsed(1.5,0,.25));
 near(timing.elapsed(1.5,0,.25),timing.elapsed(1.5,0,.125));
 for(double beat=-.6;beat<14;beat+=.013)
  near(timing.authored(timing.elapsed(beat,.375,.125),.375,.125),beat,1.e-6);

 auto phase=[&](int p){const auto step=rates[t->sequencePlayback.tracks[p].rate];return t->sequenceMusicalBeat(p,step)/step;};
 const double a=phase(0),b=phase(1);
 t->selectSplitPart(3,false);
 assert(t->activeClipSlot()->warps.cycle==6);
 setParam(t.get(),"warp_cycle","7");
 near(t->sequenceSharedWarp.period,2.5);
 near(phase(0),a);near(phase(1),b);
 t->selectSplitPart(1,false);
 setParam(t.get(),"seq_rate","3");
 t->refreshSequencePlayback();
 t->syncSequenceRatePhases();
 near(phase(1),b);
 t->syncSequenceWarpReference();
 near(t->sequenceSharedWarp.period,5.);
 near(phase(0),a);near(phase(1),b);
 const auto ratesBefore=t->sequenceBeatOffsets;
 t->setTimingSwing(.74f);near(phase(0),a);near(phase(1),b);
 t->syncSequenceWarpReference();near(phase(0),a);near(phase(1),b);
 assert(t->sequenceBeatOffsets!=ratesBefore);
 double energy=0;
 const auto count=t->sequenceEventCount;
 setParam(t.get(),"seq_direction","2");
 for(int i=0;i<550;++i){
  t->render(audio.data(),128);
  for(auto sample:audio)energy+=double(sample)*sample;
 }
 near(t->sequenceSharedWarp.period,9.);
 for(int p=0;p<4;++p)assert(t->sequenceEventCount[p]>count[p]+3);
 assert(energy>1000);

 const auto& clip=*t->activeClipSlot();
 const auto packed=ThruInstance::composerClip(clip,0);
 assert(packed.at("warps").at("cycle").string()=="lane-b");
 const auto doc=ThruInstance::composerObject({{"format","s3g-thrupack"},{"version",1},{"title","Lane warp"},{"tempo",120},
      {"assets",s3g_thru_json::Value::array()},{"clips",s3g_thru_json::Value::Array{packed}}});
 s3g_thru_pack::validate(doc);
 auto restored=std::make_unique<ClipSlot>();
 ThruInstance::composerDefaultClip(*restored);
 ThruInstance::composerReadClip(*restored,packed,120);
 assert(restored->warps.cycle==7&&restored->warpMap.active&&restored->sequence.tracks[1].direction==2);
 auto loaded=std::make_unique<std::array<ClipSlot,kClipSlotCount>>();
 std::FILE* file=std::tmpfile();assert(file);
 assert(t->writeTimingWarps(file,t->clipSlots));std::rewind(file);assert(t->readTimingWarps(file,*loaded));std::fclose(file);
 assert((*loaded)[t->activeClip].warps.cycle==7);
 t->composerPanelWatching.store(true);t->composerLease.store(ThruInstance::composerClock()+1000000);
 t->captureComposerClock();
 const auto browser=t->composerClockJson();
 near(browser.at("warpCycleBeats").number(),9.);
 near(browser.at("warpStepBeats").number(),.5);
 std::array<char,1024> oled{};
 assert(t->formatWarpState(oled.data(),oled.size())>0);
 near(s3g_thru_json::parse(oled.data()).at("cycleBeats").number(),9.);
 t->setPerformanceMode(0);
 assert(t->sequenceSharedWarp.period==0);
 assert(t->activeClipSlot()->warps.cycle==7);
 near(t->warpDisplayBeats(t->activeClipSlot()->warps),4.);
 std::cout<<"Shared lane Warp: 13/10-step polymeter, shared swing, live reference/rate/direction changes, audio and native/portable recall PASS\n";
}
int main(int argc,char**argv){
 if(argc>1&&std::string(argv[1])=="--lane"){sharedLaneCycles();return 0;}
 sharedLaneCycles();
 if(argc>1&&std::string(argv[1])=="--restore"){restoreBaseTimeline();return 0;}
 restoreBaseTimeline();
 if(argc>1&&std::string(argv[1])=="--empty"){emptyMaster();return 0;}
 emptyMaster();
 if(argc>1&&std::string(argv[1])=="--bypass"){bypass();return 0;}
 bypass();
 math();scheduling();activeAudio();char folder[]="/tmp/thru-warps.XXXXXX";assert(mkdtemp(folder));auto t=std::make_unique<ThruInstance>();assert(t->prepare(folder));t->stopBackgroundWork();
 t->setPerformanceMode(6);t->sequenceLive.tracks[0].rate=4;t->commitSequenceEdit();t->resetSequenceClock();t->sequenceBeat=1.123;
 const auto phase=t->sequenceLaneTick(0,4);setParam(t.get(),"warp1_type","1");setParam(t.get(),"warp1_shape","1.71");setParam(t.get(),"warp_enabled","1");assert(t->sequenceLaneTick(0,4)==phase);
 auto& clip=*t->activeClipSlot();assert(clip.warpMap.active);const double before=t->sequenceWarpBeat(t->sequenceLocalBeat(0),true);
 setParam(t.get(),"warp2_type","2");setParam(t.get(),"warp2_mix","0.15");near(t->sequenceWarpBeat(t->sequenceLocalBeat(0),true),before,1.e-5);
 t->sequenceLastRate[0]=4;t->sequencePlayback.tracks[0].rate=6;t->syncSequenceRatePhases();near(t->sequenceWarpBeat(t->sequenceLocalBeat(0),true)/.125,before/.25);
 t->setTimingSwing(.66f);assert(t->sequenceLaneTick(0,6)==phase);
 // Invalid text cannot damage the ramp or the saved clip.
 setParam(t.get(),"warp1_from","nan");assert(s3g_thru_warp::valid(clip.warps));setParam(t.get(),"warp1_from",".99");setParam(t.get(),"warp1_to",".01");assert(s3g_thru_warp::valid(clip.warps));setParam(t.get(),"warp1_from","0");setParam(t.get(),"warp1_to","1");
 const auto& param=*midiParameterForKey("warp1_shape");midiWrite(*t,param,-1,2);near(midiRead(*t,param,-1),2);assert(param.lock<0&&!param.part);
 // Beat clips apply the ramp to notes and gestures; Free clips remain literal ms.
 clip.clipDurationMs=2345;clip.recordedTempoBpm=120;clip.timingMode=ClipTimingMode::beatSync;
 for(double x=0;x<2345;x+=13.7)near(t->clipSwingTime(clip,t->clipSwingTime(clip,x,false),true),x,.0001);
 clip.timingMode=ClipTimingMode::free;near(t->clipSwingTime(clip,321,false),321);
 // Browser edits use normal scoped controls and leave Move's focus unchanged.
 std::snprintf(t->composerPanelOwner.data(),65,"test");t->composerLease.store(ThruInstance::composerClock()+1000000);t->selectSplitPart(2,false);
 setParam(t.get(),"composer_edit","test|1|p|0|0|5314|1.5");assert(t->composerEditReceipts[1].load()==3);near(clip.warps.stages[0].shape,1.5);assert(t->splitFocus==2);
 // The OLED receives one clip-owned fixed-size snapshot, including browser edits.
 std::array<char,1024> warpState{};const int warpLength=getParam(t.get(),"warp_state",warpState.data(),warpState.size());assert(warpLength>0&&warpLength<1024);
 const auto warpDoc=s3g_thru_json::parse(warpState.data());assert(warpDoc.at("clip").number()==t->activeClip);near(warpDoc.at("swing").number(),66,1e-4);const auto& warpValues=warpDoc.at("values").arrayValue();assert(warpValues.size()==34);near(warpValues[6].number(),1.5);
 std::array<char,8192> poll{};assert(getParam(t.get(),"ui_poll_warps",poll.data(),poll.size())>0);assert(s3g_thru_json::parse(poll.data()).at("values").at("warp_state").string()==warpState.data());
 assert(getParam(t.get(),"ui_poll_composition",poll.data(),poll.size())>0);assert(s3g_thru_json::parse(poll.data()).at("values").at("warp_state").string()==warpState.data());
 std::array<char,12> tiny{};tiny.fill('!');assert(getParam(t.get(),"warp_state",tiny.data(),8)<0);assert(tiny[0]==0&&tiny[8]=='!');
 if(argc>2){std::ofstream f(argv[2]);f<<warpState.data();}
 auto doc=ThruInstance::composerObject({{"format","s3g-thrupack"},{"version",1},{"title","Warps"},{"tempo",120},{"assets",s3g_thru_json::Value::array()},{"clips",s3g_thru_json::Value::Array{ThruInstance::composerClip(clip,0)}}});s3g_thru_pack::validate(doc);
 auto restored=std::make_unique<ClipSlot>();ThruInstance::composerDefaultClip(*restored);ThruInstance::composerReadClip(*restored,doc.at("clips").arrayValue()[0],120);assert(restored->warps.enabled&&restored->warpMap.active);near(restored->warpMap.time(.25),clip.warpMap.time(.25));
 for(int bad=0;bad<5;++bad){auto invalid=doc;auto& w=invalid["clips"].arrayValue()[0]["warps"];if(bad==0)w["cycle"]=3;if(bad==1)w["passes"].arrayValue()[0]["from"]=1;if(bad==2)w["passes"].arrayValue()[0]["mix"]=2;if(bad==3)w["passes"].arrayValue()[0]["type"]="bad";if(bad==4)w["passes"].arrayValue().pop_back();bool rejected=false;try{s3g_thru_pack::validate(invalid);}catch(...){rejected=true;}assert(rejected);}
 std::array<char,16384> snapshot{};const int snapshotLength=getParam(t.get(),"ui_editor_state",snapshot.data(),snapshot.size());assert(snapshotLength>0&&snapshotLength<8192&&std::strstr(snapshot.data(),"\"warps\":[1,2"));
 bool foundWarp=false;for(int chunk=0;chunk<16;++chunk){char key[64]{};std::snprintf(key,sizeof(key),"ui_editor_chunk:%d",chunk);const int length=getParam(t.get(),key,snapshot.data(),snapshot.size());if(length<0)break;float shape=0;if(jsonNumber(snapshot.data(),"warp1_shape",shape)){near(shape,1.5);foundWarp=true;}}assert(foundWarp);
 t->captureActiveClip(true);assert(t->writeMetadataFiles());auto next=std::make_unique<ThruInstance>();assert(next->prepare(folder));next->stopBackgroundWork();assert(next->activeClipSlot()->warpMap.active);near(next->activeClipSlot()->warps.stages[0].shape,1.5);
 t->composerPanelWatching.store(true);t->composerLease.store(ThruInstance::composerClock()+1000000);t->captureComposerClock();assert(t->composerClockJson().at("warps").arrayValue().size()==34);
 if(argc>1){auto fixture=doc;auto samples=s3g_thru_json::Value::array();for(int i=0;i<=512;++i)samples.push(double(clip.warpMap.ramp[i]));fixture["nativeRamp"]=std::move(samples);std::ofstream f(argv[1]);f<<s3g_thru_json::stringify(fixture);}
 auto cfg=config();s3g_thru_warp::Map map;const auto start=std::chrono::steady_clock::now();for(int i=0;i<200;++i){cfg.stages[0].shape=1.f+float(i%100)*.01f;map.compile(cfg);}const double micros=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()/200;
 std::cout<<"Timing Warps: inverse/monotonic bounds, partial cycles, sample-exact block invariance, phases through RATE/Swing/live edits, scoped browser/MIDI, strict portable and native recall PASS; host map compile "<<micros<<" us\n";
 next.reset();t.reset();std::filesystem::remove_all(folder);
}
