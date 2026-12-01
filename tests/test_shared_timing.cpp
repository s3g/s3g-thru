#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <iostream>
using J=s3g_thru_json::Value;
static void near(double a,double b,double e=.01){if(std::abs(a-b)>e){std::cerr<<"Expected "<<b<<" got "<<a<<"\n";std::abort();}}
static void block(ThruInstance& t,int count=1){std::array<int16_t,256> out{};for(int n=0;n<count;++n)t.render(out.data(),128);}
static void curve(ThruInstance& t){auto& c=*t.activeClipSlot();c.occupied=c.clipRecorded=true;c.takeCount=1;c.clipDurationMs=2000;c.recordedTempoBpm=120;c.recordedBeats=4;c.timingMode=ClipTimingMode::beatSync;c.clipPointCount=2;c.clipPoints[0]={0,90,0,0,ClipPointType::timing};c.clipPoints[1]={1000,180,0,0,ClipPointType::timing};ThruInstance::rebuildClipPointIndex(c);}
static void inject(ThruInstance& t,int slot,float amount){using namespace s3g_thru_lfo;t.controlLfoRouted=true;auto& r=t.controlLfoRuntime[slot];r={};r.initialized=true;r.routes[0]={{4,-1,388},amount,amount,0,0,0,0};}
static J document(ThruInstance& t){auto doc=ThruInstance::composerObject({{"format","s3g-thrupack"},{"version",1},{"title","Tempo"},{"tempo",120},{"assets",J::array()},{"clips",J::array()}});doc["clips"].push(ThruInstance::composerClip(*t.activeClipSlot(),0));return doc;}
int main(int argc,char** argv){
 char folder[]="/tmp/thru-shared-timing.XXXXXX";assert(mkdtemp(folder));
 auto t=std::make_unique<ThruInstance>();assert(t->prepare(folder));t->stopBackgroundWork();
 assert(t->controlLfoDestinationForKey("tempo_bpm")==388);static_assert(int(ClipPointType::timing)==27);
 s3g_thru_lfo::Config cfg;cfg.target=4;cfg.v[s3g_thru_lfo::destination]=388;assert(t->controlLfoDestinationAvailable(cfg,388));cfg.target=0;assert(!t->controlLfoDestinationAvailable(cfg,388));
 // Manual/effective clocks, interpolation, summed modulation and external priority.
 curve(*t);t->clipPlaying=true;t->clipPositionMs=500;t->tempoBpm=120;t->resolveSharedTiming();near(t->playbackTempoBpm(),135);near(t->tempoBpm,120);assert(t->timingFlags()==1);
 inject(*t,0,.25f);inject(*t,1,.25f);t->resolveSharedTiming();near(t->playbackTempoBpm(),135*std::sqrt(2.),.02);assert(t->timingFlags()==3);
 t->midiSyncSource=1;t->midiClockLocked=true;t->resolveSharedTiming();near(t->playbackTempoBpm(),120);assert(t->timingFlags()==4);cfg.target=4;assert(!t->controlLfoDestinationAvailable(cfg,388));assert(!t->setTimingBpm(150));
 t->midiClockLocked=false;t->midiSyncSource=0;t->controlLfoRouted=false;t->resolveSharedTiming();near(t->playbackTempoBpm(),135);
 const auto& param=*midiParameterForKey("tempo_bpm");float readout=0;assert(midiPlaybackReadout(*t,param,-1,readout));near(readout,135);near(midiRead(*t,param,-1),120);const auto binding=composerControlPoint(*t,param,3,135);assert(binding.type==ClipPointType::timing&&binding.sourcePad==0&&ThruInstance::clipPointLane(binding)==kClipTimingOffset);
 // A normal edit retires just the timing curve, including its take windows.
 auto* c=t->activeClipSlot();c->clipPoints[c->clipPointCount++]={0,.5f,0,255,ClipPointType::parameter};ThruInstance::rebuildClipPointIndex(*c);assert(t->setTimingBpm(120));assert(c->clipPointCount==1&&!c->clipPointCounts[kClipTimingOffset]);near(t->playbackTempoBpm(),120);t->restoreUndo();assert(t->activeClipSlot()->clipPointCounts[kClipTimingOffset]==2);t->clipPlaying=false;
 // Every mode uses the same tempo; selecting a part never creates a tempo owner.
 for(int mode=0;mode<7;++mode){t->setPerformanceMode(mode);t->clipPlaying=false;t->controlLfoRouted=false;assert(t->setTimingBpm(83));near(t->playbackTempoBpm(),83);if(mode){t->selectSplitPart(0,false);near(t->tempoBpm,83);}}
 t->setPerformanceMode(0);
 // Recording without a BPM edit does not pin the clip to a captured tempo.
 t->clipRecordMode=ClipRecordMode::replace;t->tempoBpm=120;t->activeClipSlot()->timingMode=ClipTimingMode::beatSync;t->beginClipRecording();t->serviceClipAfterBlock(std::size_t(t->sampleRate));t->finishClipRecording();assert(!t->activeClipSlot()->clipPointCounts[kClipTimingOffset]);
 // Beat capture integrates tempo into canonical time; Free capture stays in ms.
 for(bool beats:{false,true}){
  t->clipPlaying=false;t->tempoBpm=120;t->timingBpmApplied=false;t->activeClipSlot()->timingMode=beats?ClipTimingMode::beatSync:ClipTimingMode::free;t->beginClipRecording();
  t->serviceClipAfterBlock(std::size_t(t->sampleRate));t->captureClipNoteOn(60,100,-1,0);assert(t->setTimingBpm(240));near(t->playbackTempoBpm(),240);t->serviceClipAfterBlock(std::size_t(t->sampleRate/2));t->captureClipNoteOff(60,-1,0);
  near(t->clipCaptureAbsoluteMs(),beats?2000:1500,.1);t->finishClipRecording();c=t->activeClipSlot();if(c->clipPointCounts[kClipTimingOffset]<3){std::cerr<<"beats="<<beats<<" points="<<c->clipPointCount<<" tempo="<<c->clipPointCounts[kClipTimingOffset]<<"\n";for(int z=0;z<c->clipPointCount;++z)if(c->clipPoints[z].type==ClipPointType::timing)std::cerr<<c->clipPoints[z].timeMs<<":"<<c->clipPoints[z].value<<"\n";}assert(c->clipPointCounts[kClipTimingOffset]>=3);assert(c->clipNoteCount==1);near(c->clipNotes[0].startMs,1000,1);near(c->clipNotes[0].durationMs,beats?1000:500,1);near(c->recordedTempoBpm,120);near(c->clipDurationMs,beats?2000:1500,1);
  t->clipPositionMs=0;t->resolveSharedTiming();near(t->playbackTempoBpm(),120);t->clipPositionMs=1050;t->resolveSharedTiming();near(t->playbackTempoBpm(),240);
 }
 // Overdub uses the live edit immediately and Undo Take restores the original curve.
 curve(*t);c=t->activeClipSlot();t->clipPlaying=true;t->clipPositionMs=500;t->clipAbsolutePositionMs=500;t->clipRecordMode=ClipRecordMode::overdub;t->beginClipRecording();assert(t->setTimingBpm(200));near(t->playbackTempoBpm(),200);t->serviceClipAfterBlock(128);t->finishClipRecording();assert(c->takeCount==2);t->undoLastClipTake();assert(c->takeCount==1&&c->clipPointCounts[kClipTimingOffset]==2);
 // Real rendering advances Sequence from the effective clock without resetting phases.
 t->clipPlaying=false;t->setPerformanceMode(6);auto& lane=t->sequenceLive.tracks[0];lane.length=13;lane.rate=6;lane.enabled=true;t->commitSequenceEdit();curve(*t);t->clipPlaying=true;t->clipPositionMs=500;t->clipNeedsStart=false;t->resolveSharedTiming();const auto rate=lane.rate;const auto offset=t->sequenceBeatOffsets[0];const auto oldBeat=t->sequenceBeat;block(*t,20);assert(t->sequenceBeat>oldBeat);assert(lane.rate==rate);near(t->sequenceBeatOffsets[0],offset);
 // Tempo LFO also runs without clips, and never changes the saved manual BPM.
 t->clipPlaying=false;t->setPerformanceMode(0);t->setTimingBpm(120);auto& lfo=t->controlLfoPool[0];lfo={};lfo.target=4;lfo.v[s3g_thru_lfo::destination]=388;lfo.v[s3g_thru_lfo::depth]=.5f;lfo.v[s3g_thru_lfo::rate]=1;lfo.v[s3g_thru_lfo::mode]=0;block(*t,100);assert(t->timingLfoActive&&t->playbackTempoBpm()!=120);near(t->tempoBpm,120);
 // Portable/native validation and stable readable global binding.
 for(auto& l:t->controlLfoPool)l={};t->controlLfoRouted=false;t->clipPlaying=false;curve(*t);t->captureActiveClip(true);auto doc=document(*t);s3g_thru_pack::validate(doc);auto restored=std::make_unique<ClipSlot>();ThruInstance::composerDefaultClip(*restored);ThruInstance::composerReadClip(*restored,doc.at("clips").arrayValue()[0],120);assert(restored->clipPointCounts[kClipTimingOffset]==2);assert(ThruInstance::composerClip(*restored,0).at("automation").arrayValue().back().at("target").at("key").string()=="tempo_bpm");
 const auto valid=doc;for(int malformed=0;malformed<3;++malformed){auto bad=valid;auto& a=bad["clips"].arrayValue()[0]["automation"].arrayValue().back();if(malformed==0)a["target"]["owner"]=1;if(malformed==1)a["target"]["key"]="speed";if(malformed==2)a["points"].arrayValue()[0].arrayValue()[1]=1000;bool rejected=false;try{s3g_thru_pack::validate(bad);}catch(...){rejected=true;}assert(rejected);}

 // Browser live edits and MIDI retain the same global identity and clock lock.
 std::snprintf(t->composerPanelOwner.data(),65,"test");t->composerLease.store(ThruInstance::composerClock()+1000000);
 setParam(t.get(),"composer_edit","test|1|r|0|0|145");assert(t->composerEditReceipts[1].load()==3);near(t->tempoBpm,145);assert(!c->clipPointCounts[kClipTimingOffset]);
 midiWrite(*t,param,-1,162);near(t->tempoBpm,162);t->midiSyncSource=1;t->midiClockLocked=true;
 setParam(t.get(),"composer_edit","test|2|r|0|0|200");assert(t->composerEditReceipts[2].load()==4);near(t->tempoBpm,162);
 t->resolveSharedTiming();t->composerPanelWatching.store(true);t->captureComposerClock();auto clock=t->composerClockJson();near(clock.at("bpm").number(),162);assert(int(clock.at("timingFlags").number())==4);
 t->midiSyncSource=0;t->midiClockLocked=false;t->tempoBpm=120;curve(*t);t->captureActiveClip(true);
 assert(t->writeMetadataFiles());auto next=std::make_unique<ThruInstance>();assert(next->prepare(folder));next->stopBackgroundWork();assert(next->activeClipSlot()->clipPointCounts[kClipTimingOffset]==2);near(next->tempoBpm,120);
 if(argc>1){std::ofstream f(argv[1]);f<<s3g_thru_json::stringify(doc);}
 next.reset();t.reset();std::filesystem::remove_all(folder);std::cout<<"Shared timing: manual/effective clocks, external priority, LFO sums, global ownership, Free/Beat recording, overdub Undo, Sequence phase, portable validation and native recall: PASS\n";
}
