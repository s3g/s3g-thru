#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <iostream>
#include <set>
static void near(double a,double b,double epsilon=1e-7){if(std::abs(a-b)>epsilon){std::cerr<<"Expected "<<b<<" got "<<a<<"\n";std::abort();}}
static void testMath(){
 using namespace s3g_thru_swing;
 near(warp(1,.75),1.5);near(warp(2,.75),2);near(warp(3,.6),3.2);near(unwarp(1,.75),2./3);
 for(double swing:{.5,.55,.6666667,.75}){
  for(double x=-10;x<100;x+=.03125){near(unwarp(warp(x,swing),swing),x);near(warp(x+2,swing)-warp(x,swing),2);}
  for(double duration:{40.,100.,125.,180.,250.,325.,1000.,2345.}){
   double last=-1;
   for(int n=0;n<=1000;++n){const double x=duration*n/1000, y=clip(x,duration,125,swing,false);assert(y>last);near(clip(y,duration,125,swing,true),x);last=y;}
   near(clip(0,duration,125,swing,false),0);near(clip(duration,duration,125,swing,false),duration);
  }
 }
}
static void testScheduler(){
 using namespace s3g_thru_sequence;
 Pattern p;p.active=true;for(auto& l:p.tracks)l.enabled=false;
 auto& lane=p.tracks[0];lane.enabled=true;lane.length=9;lane.rate=4;for(auto& s:lane.trigs)s.enabled=true;
 EventList events;schedule(p,0,1./24000,24001,events,{},nullptr,.75);assert(events.size==5);
 for(int i=0;i<events.size;++i){const int times[]{0,9000,12000,21000,24000};assert(events.items[i].offset==times[i]);assert(events.items[i].tick==i);}
 for(int l=0;l<4;++l){auto& t=p.tracks[l];t.enabled=true;t.length=9+2*l;t.rate=4+l;t.direction=l;t.rotation=l;
  for(int n=0;n<32;++n){auto& s=t.trigs[n];s.enabled=n%3!=1;s.micro=n%2?.41f:-.37f;s.probability=.72f;s.cycleEvery=2;s.cycleHit=n%2+1;setCount(s,1+n%8);}}
 for(int sr:{44100,48000})for(double swing:{.5,.6,.75}){
  auto timeline=[&](int block){std::vector<std::array<std::int64_t,5>> all;
   for(int n=0;n<sr*2;n+=block){schedule(p,n*2./sr,2./sr,std::min(block,sr*2-n),events,{},nullptr,swing);assert(!events.overflow);
    for(int i=0;i<events.size;++i){const auto& e=events.items[i];all.push_back({n+e.offset,e.lane,e.step,e.child,e.tick});}}
   return all;};
  assert(timeline(1)==timeline(31));assert(timeline(31)==timeline(128));assert(timeline(128)==timeline(511));
 }
}
static bool held(const ThruInstance& t,int note){for(const auto& v:t.voices)if(v.active&&v.clipOwned&&v.note==note&&v.held)return true;return false;}
int main(){
 testMath();testScheduler();
 char folder[]="/tmp/thru-shared-swing.XXXXXX";assert(mkdtemp(folder));
 auto t=std::make_unique<ThruInstance>();assert(t->prepare(folder));t->stopBackgroundWork();
 t->launchQuantize=LaunchQuantize::off;
 for(int mode=0;mode<6;++mode){
  t->clipPlaying=false;t->setPerformanceMode(mode);t->panic();t->controls.algorithm=Engine::PlaybackAlgorithm::fm;
  t->splitParts[0].controls.algorithm=Engine::PlaybackAlgorithm::fm;
  auto& c=*t->activeClipSlot();c.clipRecorded=c.occupied=true;c.clipDurationMs=2000;c.recordedTempoBpm=120;c.recordedBeats=4;c.clipRate=1;c.clipPointCount=0;c.clipPointCounts.fill(0);c.clipNoteCount=2;c.takeCount=1;c.timingMode=ClipTimingMode::beatSync;
  c.clipNotes[0]={};c.clipNotes[0].startMs=125;c.clipNotes[0].durationMs=50;c.clipNotes[0].note=60;c.clipNotes[0].velocity=100;c.clipNotes[0].sourcePad=255;c.clipNotes[0].part=1;
  c.clipNotes[1]=c.clipNotes[0];c.clipNotes[1].startMs=250;c.clipNotes[1].note=62;
  t->tempoBpm=120;t->timingBpmApplied=false;t->setTimingSwing(.75f);t->clipPlaying=true;t->clipNeedsStart=false;t->clipPositionMs=t->clipAbsolutePositionMs=0;
  auto advance=[&](double ms){t->serviceClipAfterBlock(std::size_t(std::lround(ms*t->sampleRate/1000)));};
  advance(180);assert(!held(*t,60));near(t->clipPositionMs,120,.01);
  advance(10);assert(held(*t,60));
  // Automation shares the authored clock; it stays aligned with swung notes.
  c.clipPointCount=2;c.clipPoints[0]={0,.1f,0,255,ClipPointType::parameter};c.clipPoints[1]={125,.8f,0,255,ClipPointType::parameter};ThruInstance::rebuildClipPointIndex(c);
  t->applyClipCurves(c,t->clipPositionMs);assert(t->clipControls.locus>.79f);
  c.clipPointCount=0;c.clipPointCounts.fill(0);
  advance(30);assert(!held(*t,60));
  advance(30);assert(held(*t,62));near(t->clipPositionMs,250,.01);
  // Free timing and 50% retain original timing; changing swing never writes notes.
  t->releaseClipVoices();c.timingMode=ClipTimingMode::free;t->clipPositionMs=t->clipAbsolutePositionMs=0;advance(130);assert(held(*t,60));near(t->clipPositionMs,130,.01);
  t->releaseClipVoices();c.timingMode=ClipTimingMode::beatSync;t->setTimingSwing(.5f);t->clipPositionMs=t->clipAbsolutePositionMs=0;advance(130);assert(held(*t,60));assert(c.clipNotes[0].startMs==125&&c.clipNotes[0].durationMs==50);
  // Partial final pairs and loop seams preserve length and release/retrigger order.
  t->releaseClipVoices();t->setTimingSwing(.75f);c.clipDurationMs=325;t->clipPositionMs=t->clipAbsolutePositionMs=0;advance(325);near(t->clipPositionMs,0,.02);near(t->clipAbsolutePositionMs,325,.02);
 }
 // Groove is in the native scheduler, independently of the chosen audio engine.
 t->clipPlaying=false;t->setPerformanceMode(6);auto& lane=t->sequenceLive.tracks[0];lane.rate=4;lane.length=9;t->commitSequenceEdit();t->resetSequenceClock();t->setTimingSwing(.75f);t->sequenceLastRate[0]=4;
 for(auto& other:t->sequenceLive.tracks)other.enabled=false;lane.enabled=true;lane.direction=lane.path=0;lane.rotation=0;lane.timeMode=true;lane.timeMs=50;for(auto& step:lane.trigs)step.enabled=true;
 t->commitSequenceEdit();t->resetSequenceClock();t->setTimingSwing(.75f);t->clipPlaying=true;
 std::vector<int> onsets;int frame=0;std::uint64_t countBefore=0;const int total=int(t->sampleRate/2)+1;const double stepFrames=t->sampleRate/8.;
 while(frame<total){const auto count=t->serviceSequenceBeforeBlock(std::min(128,total-frame));if(t->sequenceEventCount[0]!=countBefore){onsets.push_back(frame);countBefore=t->sequenceEventCount[0];}t->advanceSequenceClock(count);frame+=int(count);
  assert(t->sequenceCursor[0]==int(std::floor(s3g_thru_swing::unwarp(frame/stepFrames,.75)+1e-9))%9);
 }
 assert((onsets==std::vector<int>{0,int(std::lround(stepFrames*1.5)),int(std::lround(stepFrames*2)),int(std::lround(stepFrames*3.5)),int(std::lround(stepFrames*4))}));
 t->resetSequenceClock();t->sequenceBeat=.30;assert(t->sequenceLaneTick(0,4)==0);t->sequenceBeat=.38;assert(t->sequenceLaneTick(0,4)==1);
 t->clipPlaying=true;t->composerPanelWatching.store(true);t->composerLease.store(ThruInstance::composerClock()+1000000);t->captureComposerClock();auto clock=t->composerClockJson();near(clock.at("swing").number(),.75);near(clock.at("lanes").arrayValue()[0].at("phase").number(),1.52);assert(clock.at("lanes").arrayValue()[0].at("cells").arrayValue()[0].number()==1);
 // A live swing edit preserves lane fractional progress; RATE edits do likewise.
 const double phase=s3g_thru_swing::unwarp((t->sequenceBeat+t->sequenceBeatOffsets[0])/.25,t->tempoSwing);
 setParam(t.get(),"tempo_swing","60");near(s3g_thru_swing::unwarp((t->sequenceBeat+t->sequenceBeatOffsets[0])/.25,t->tempoSwing),phase);
 t->syncSequenceRatePhases();t->sequencePlayback.tracks[0].rate=6;t->syncSequenceRatePhases();near(s3g_thru_swing::unwarp((t->sequenceBeat+t->sequenceBeatOffsets[0])/.125,t->tempoSwing),phase);
 // Both the MIDI registry route and the outgoing fade receive the global value.
 midiWrite(*t,*midiParameterForKey("tempo_swing"),-1,70);near(t->tempoSwing,.7,.00001);
 t->clipPlaying=false;t->captureActiveClip(true);assert(t->writeMetadataFiles());auto restored=std::make_unique<ThruInstance>();assert(restored->prepare(folder));restored->stopBackgroundWork();near(restored->tempoSwing,.7,.00001);
 restored.reset();t.reset();std::filesystem::remove_all(folder);
 std::cout<<"Shared swing: pair timing, signed microtime/Burst/probability partition invariance, every clip mode, releases, Free/50% parity, arbitrary loop seams, phase-safe edits, native cursor/clock, MIDI and recall: PASS\n";
}
