#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <iostream>
#include <tuple>
static const PlaybackVoice& newest(const ThruInstance& t){const PlaybackVoice* found=nullptr;for(const auto& v:t.voices)if(v.active&&(!found||v.age>found->age))found=&v;assert(found);return *found;}
static void route(ThruInstance& t,int slot,int part,int field,float amount,bool automatic=false){
 t.controlLfoRouted=true;auto& r=t.controlLfoRuntime[slot];r.initialized=true;r.spanEnvelope=1;
 r.routes[0]={{part,-1,301+field},amount,amount,automatic?amount:0,automatic?amount:0,automatic?1.f:0,automatic?1.f:0};
}
int main(){
 using namespace s3g_thru_lfo;
 char path[]="/tmp/thru-slices-lfo.XXXXXX";assert(mkdtemp(path));auto t=std::make_unique<ThruInstance>();assert(t->prepare(path));t->stopBackgroundWork();t->setPerformanceMode(6);
 for(int part=0;part<4;++part){t->selectSplitPart(part,false);auto& p=t->controls;p.algorithm=Engine::PlaybackAlgorithm::slices;p.sampleRegionMode=Engine::RegionMode::file;p.sampleRegionCount=16;p.locus=.5f;p.field=1;p.ampAttackMs=2;p.ampReleaseMs=5;
  constexpr int frames=44100;for(int ch=0;ch<2;++ch)for(int i=0;i<frames;++i)t->engine.writableLane(part,ch)[i]=.3f*std::sin(i*.03f)*(ch?.8f:1.f);
  assert(t->engine.adoptLane(part,frames,44100));auto& map=t->fileSliceMaps[part];map.count=4;map.points={0,.1f,.37f,.83f,1};t->splitClipControls[part]=p;
  auto& lane=t->sequenceLive.tracks[part];lane.timeMode=true;lane.timeMs=500;lane.trigs[0].enabled=true;s3g_thru_sequence::setCount(lane.trigs[0],2);
 }
 t->selectSplitPart(0,false);t->sequencePlayback=t->sequenceLive;
 for(int field=0;field<5;++field){assert(!std::strcmp(destinations[301+field].key,std::array<const char*,5>{"seq_slice","seq_note","seq_vel","seq_trig_time_ms","seq_trig_gate"}[field]));Config c;c.target=0;assert(t->controlLfoDestinationAvailable(c,301+field)==(field!=4));}
 // AUTO spans actual markers, not the equal-division fallback or the 64-ID ceiling.
 for(int part=0;part<4;++part)for(float amount:{-1.f,0.f,1.f}){
  t->controlLfoRuntime={};route(*t,0,part,0,amount,true);t->startSequenceVoice(part,0,0,.25,false,0);const auto& v=newest(*t);const int expected=amount<0?1:amount>0?4:3;
  assert(v.part==part&&v.sequence.sliceIndex==expected-1&&v.sliceAbsolute&&v.sliceLow==t->fileSliceMaps[part].points[expected-1]);assert(t->sequenceLive.soundLocks.count==0);
 }
 // Each Burst hit samples a fresh phase around its own inherited/overridden base.
 auto& pool=t->sequenceLive.soundLocks;assert(pool.set(0,0,0,3913,2));assert(pool.set(0,0,2,3913,3));t->sequencePlayback=t->sequenceLive;t->controlLfoRuntime={};route(*t,0,0,0,0,true);t->startSequenceVoice(0,0,0,.25,false,1);assert(newest(*t).sequence.sliceIndex==2);
 route(*t,0,0,0,-1,true);t->startSequenceVoice(0,0,1,.25,false,1);assert(newest(*t).sequence.sliceIndex==0);assert(pool.find(0,0,0,3913)->value==2&&pool.find(0,0,2,3913)->value==3);
 // Missing authored indices remain silent and cannot steal a sounding voice.
 assert(pool.set(0,1,0,3913,12));t->sequencePlayback=t->sequenceLive;const auto age=t->noteClock;t->startSequenceVoice(0,1,0,.25,false,2);assert(t->noteClock==age);
 // An absent File map cannot turn an active slice-number route into fallback
 // Equal playback. At zero depth, legacy POS-only behavior is unchanged.
 const auto map=t->fileSliceMaps[0];t->fileSliceMaps[0]={};const auto before=t->noteClock;
 t->startSequenceVoice(0,2,0,.25,false,2);assert(t->noteClock==before);t->fileSliceMaps[0]=map;
 const auto neutral=[](const PlaybackVoice& v){return std::make_tuple(v.sequence.sliceIndex,v.sequence.position,v.sequence.frames,v.note,v.velocity);};
 t->controlLfoRouted=false;t->startSequenceVoice(0,2,0,.25,false,10);const auto baseline=neutral(newest(*t));
 t->controlLfoRuntime={};route(*t,0,0,0,0);t->controlLfoRuntime[0].spanEnvelope=0;
 t->startSequenceVoice(0,2,0,.25,false,11);assert(neutral(newest(*t))==baseline&&t->sequenceLive.soundLocks.stepCount(0,2)==0);
 // NOTE, VEL and TIME affect only new hits; quantization respects root and scale.
 t->controlLfoRuntime={};route(*t,0,0,1,.25f);route(*t,1,0,2,-1);route(*t,2,0,3,1);t->startSequenceVoice(0,0,0,.25,false,3);assert(newest(*t).note==72&&newest(*t).velocity==37);assert(std::abs(double(newest(*t).sequence.frames)/t->sampleRate-2)<.001);
 const auto held=newest(*t).age;const auto heldFrames=newest(*t).sequence.frames;route(*t,2,0,3,-1);assert(newest(*t).age==held&&newest(*t).sequence.frames==heldFrames);
 t->sequenceLive.tracks[0].scaleEntry=t->sequencePlayback.tracks[0].scaleEntry=true;setParam(t.get(),"scale","1"); // Major.
 const auto& scale=kScaleDefinitions[1];for(float a:{-.99f,-.4f,.1f,.7f,1.f}){route(*t,0,0,1,a);const int n=int(t->sequenceLfoValue(0,1,0));bool in=false;for(std::size_t i=0;i<scale.count;++i)in|=(n+120)%12==scale.intervals[i];assert(in);}
 t->sequenceLive.tracks[0].scaleEntry=t->sequencePlayback.tracks[0].scaleEntry=false;
 // Unit-specific duration destination availability follows STEP/TIME and reads locks.
 t->sequenceLive.tracks[0].timeMode=t->sequencePlayback.tracks[0].timeMode=false;t->sequenceLive.tracks[0].gate=t->sequencePlayback.tracks[0].gate=1;
 Config cfg;assert(!t->controlLfoDestinationAvailable(cfg,304)&&t->controlLfoDestinationAvailable(cfg,305));t->controlLfoRuntime={};route(*t,0,0,4,1);t->startSequenceVoice(0,0,0,.25,false,4);assert(std::abs(double(newest(*t).sequence.frames)/t->sampleRate-.5)<.001);
 // Readouts are explicitly scoped, preserve locks and do not change Move focus.
 float value=0;t->controlLfoRuntime={};route(*t,0,0,0,1,true);assert(t->sequenceLfoReadout(0,0,2,"seq_slice",value)&&value==4);assert(!t->sequenceLfoReadout(0,0,3,"seq_slice",value));assert(t->splitFocus==0&&t->sequenceEditStep==-1);
 // Browser readout subscriptions carry step/event identities without borrowing
 // Move's held-step context, and stale events are refused before indexing.
 std::snprintf(t->composerPanelOwner.data(),65,"slice-lfo");t->composerLease.store(ThruInstance::composerClock()+100000);t->composerPanelWatching.store(true);
 t->selectSplitPart(3,false);t->sequenceStep=7;t->sequenceChild=1;
 setParam(t.get(),"composer_edit","slice-lfo|1|watchtrig|0|0|1|0|2|3913");assert(t->composerEditReceipts[1].load()==3);captureComposerReadouts(*t);
 assert(t->composerReadoutStep.load()==0&&t->composerReadoutChild.load()==2&&t->composerReadoutValid[0].load()&&t->composerReadoutValues[0].load()==4);
 assert(t->splitFocus==3&&t->sequenceStep==7&&t->sequenceChild==1&&t->sequenceEditStep==-1);
 setParam(t.get(),"composer_edit","slice-lfo|2|watchtrig|0|0|1|32|0|3913");assert(t->composerEditReceipts[2].load()==4);
 setParam(t.get(),"composer_edit","slice-lfo|3|watch|0|0|1|3913");assert(t->composerEditReceipts[3].load()==7&&t->composerWatchStep==-1);
 t->selectSplitPart(0,false);
 // MIDI's existing global NRPN retains its ID and reaches appended destinations.
 const auto* midi=midiParameterForKey("lfo1_dest");assert(midi&&midi->maximum==int(destinations.size())-1);
 const int encoded=s3g_thru_midi::encode(*midi,301,midi->maximum);
 applyNrpn(*t,16,midi->id,encoded,MOVE_MIDI_SOURCE_EXTERNAL);assert(t->controlLfoPool[0].v[0]==301);
 // Route and recipe survive the existing JSON/binary state without ID reordering.
 setParam(t.get(),"lfo1_dest","301");setParam(t.get(),"lfo1_depth","1");setParam(t.get(),"lfo1_offset","1");assert(t->savePersistentState());auto restored=std::make_unique<ThruInstance>();assert(restored->prepare(path));restored->stopBackgroundWork();assert(restored->controlLfoPool[0].v[0]==301&&restored->controlLfoPool[0].offset==1);
 t->setPerformanceMode(0);assert(!t->controlLfoDestinationAvailable(cfg,301));assert(t->controlLfoValueForKey(4,"seq_slice",2)==2);
 // The expanded MIDI ranges expose BORE's engine filter and Drive.
 setParam(t.get(),"algorithm","Bore");
 const int bore=int(Engine::PlaybackAlgorithm::bore);
 const auto* filter=midiParameterForKey("lfo1_engine");
 assert(filter&&filter->maximum==int(Engine::kPlaybackAlgorithmCount)-1);
 const int drive=t->controlLfoDestinationForKey("bore_drive");
 assert(drive>388);
 applyNrpn(*t,16,filter->id,s3g_thru_midi::encode(*filter,bore,filter->maximum),MOVE_MIDI_SOURCE_EXTERNAL);
 applyNrpn(*t,16,midi->id,s3g_thru_midi::encode(*midi,drive,midi->maximum),MOVE_MIDI_SOURCE_EXTERNAL);
 assert(t->controlLfoPool[0].engine==bore);
 assert(t->controlLfoPool[0].v[destination]==drive&&t->controlLfoDestinationAvailable(t->controlLfoPool[0],drive));
 t.reset();restored.reset();std::filesystem::remove_all(path);
 std::cout<<"Slices LFO: real marker counts, four lanes, independent Burst hits, lock retention, missing IDs, NOTE/VEL/TIME/STEP, scale, readouts and restart: PASS\n";
}
