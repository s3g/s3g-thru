// Sequence marker addresses: the real Move/MIDI/audio and persistence paths.
#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <iostream>
static s3g_thru::SliceMap marked() {
  s3g_thru::SliceMap m;m.count=4;m.points={0,.1f,.37f,.83f,1};
  std::snprintf(m.labels[2].data(),m.labels[2].size(),"Snare \\\"tight\\\"");
  return m;
}
static void source(ThruInstance& t,int part) {
  constexpr int frames=44100;
  for(int c=0;c<2;++c)for(int i=0;i<frames;++i)t.engine.writableLane(part,c)[i]=.25f*std::sin((.025f+part*.01f)*i)*(c?-.75f:1.f);
  assert(t.engine.adoptLane(part,frames,44100));t.fileSliceMaps[part]=marked();
  t.selectSplitPart(part,false);t.controls.algorithm=Engine::PlaybackAlgorithm::slices;
  t.controls.sampleRegionMode=Engine::RegionMode::file;t.controls.sampleRegionCount=16;
  t.controls.locus=.5f;t.controls.field=1;t.controls.ampAttackMs=2;t.controls.ampReleaseMs=5;
  t.splitClipControls[part]=t.controls;
}
static void testSliceSourceConsistency() {
  char folder[]="/tmp/thru-slice-source-test.XXXXXX";assert(mkdtemp(folder));
  auto t=std::make_unique<ThruInstance>();assert(t->prepare(folder));t->stopBackgroundWork();t->setPerformanceMode(0);
  source(*t,0);t->controls.sampleRegionCount=6;t->controls.sampleRegionMode=Engine::RegionMode::equal;
  t->controls.field=.6f;t->controls.locus=.5f;
  char text[4096]{};
  const auto count=[&](int kind,int expected){assert(t->formatSliceSource(text,sizeof(text))>0);int lane=0,part=0,actualKind=0,actualCount=0;assert(std::sscanf(text,"%d,%d,%d,%d",&lane,&part,&actualKind,&actualCount)==4);assert(lane==int(t->selectedLane+1)&&part==t->splitFocus&&actualKind==kind&&actualCount==expected);char poll[8192]{};assert(getParam(t.get(),"ui_poll_sources",poll,sizeof(poll))>0);assert(s3g_thru_json::parse(poll).at("values").at("slice_source_state").string()==text);};
  count(0,6);setParam(t.get(),"slice_editor_open","1");assert(t->sliceEditorMap().count==6);
  const auto equal=t->sliceEditorMap();assert(std::abs(equal.points[0]-.2f)<1e-6f&&std::abs(equal.points[6]-.8f)<1e-6f);
  setParam(t.get(),"slice_editor_move","1,0.31");count(3,6);assert(t->sliceEditorMap().count==6);
  assert(t->sliceEditorMap().points[6]==equal.points[6]); // No invented seventh slice at the terminal cut.
  t->restoreSliceUndo();count(0,6);assert(t->controls.sampleRegionMode==Engine::RegionMode::equal);
  setParam(t.get(),"slice_editor_open","0");t->controls.sampleRegionMode=Engine::RegionMode::file;
  count(2,4); // Saved Equal count is six; WAV map has four, and wins in both views.
  setParam(t.get(),"slice_editor_open","1");assert(t->sliceEditorMap().count==4);assert(t->formatSliceEditor(text,sizeof(text))>0);
  auto editor=s3g_thru_json::parse(text);assert(editor.at("count").number()==4);
  t->activeRegions[0].count=16;for(int i=0;i<=16;++i)t->activeRegions[0].onsets[i]=t->activeRegions[0].boundaries[i]=float(i)/16;
  t->controls.sampleRegionMode=Engine::RegionMode::transients;count(1,16);assert(t->sliceEditorMap().count==16);
  t->controls.sampleRegionMode=Engine::RegionMode::automatic;count(2,4);
  auto edited=equal;edited.count=6;t->activeClipSlot()->sliceLanes[0].edited=edited;count(3,6);
  assert(t->sliceEditorMap().points[6]==equal.points[6]);
  assert(t->parameterDisplayWindow(t->controls)==(std::array<float,2>{0,1}));
  // Equal fallback outside Equal mode is full-file and agrees with the editor.
  t->controls.sampleRegionMode=Engine::RegionMode::transients;t->activeRegions[0]={};count(0,6);
  assert(t->sliceEditorMap().points[0]==0&&t->sliceEditorMap().points[6]==1);
  setParam(t.get(),"slice_editor_open","0");
  // Late numbered slices sound at their authored positions even if a previous
  // engine left a narrow POS/FIELD window near the beginning of the sample.
  t->setPerformanceMode(6);source(*t,0);t->controls.field=.02f;t->controls.locus=.02f;t->splitClipControls[0]=t->controls;
  auto& lane=t->sequenceLive.tracks[0];lane.timeMode=true;lane.timeMs=800;lane.trigs[0].enabled=true;
  t->sequenceLive.soundLocks.set(0,0,0,3913,4);t->sequencePlayback=t->sequenceLive;
  t->startSequenceVoice(0,0,0,.25,false,0);
  std::array<int16_t,256> block{};double energy=0;bool seen=false;
  for(int n=0;n<8;++n){t->render(block.data(),128);for(auto v:block)energy+=std::abs(int(v));}
  for(const auto& v:t->voices)if(v.active&&v.sequence.active&&v.held){seen=true;assert(v.sliceLow==.83f&&v.sliceHigh==1);assert(v.engine.normalizedPosition()>=.83f&&v.engine.normalizedPosition()<1);}
  assert(seen&&energy>1000);
  // Sequence snapshots honor the held trig's source, not the unedited lane.
  t->activeClipSlot()->sliceLanes[0].edited=edited;t->sequenceLive.soundLocks.set(0,0,0,1031,3);
  setParam(t.get(),"seq_hold","0");count(3,6);setParam(t.get(),"seq_hold","-1");
  t.reset();std::filesystem::remove_all(folder);
  std::cout<<"Slice source consistency: Equal six vs File four vs Transient sixteen, Edited/Auto, undo, fallback, full marked regions and held-trig counts: PASS\n";
}
static void test128Addresses(){
  auto t=std::make_unique<ThruInstance>();assert(t->prepare(nullptr));t->setPerformanceMode(6);source(*t,0);
  auto& map=t->fileSliceMaps[0];map={};map.count=128;for(int i=0;i<=128;++i)map.points[i]=float(i)/128;
  s3g_thru_sequence::SoundLockSet locks;locks.put(s3g_thru_sequence::sliceLockId,128);
  const auto info=t->sequenceSliceInfo(t->controls,map,2,.1f,&locks);
  assert(info.valid&&info.number==128&&info.low==127.f/128&&info.high==1&&info.points[128]==1);
  s3g_thru_generate::Context ctx;ctx.count=128;for(int i=0;i<128;++i)ctx.points[i]=float(i)/128;
  s3g_thru_generate::Config config;config.v[s3g_thru_generate::rhythm]=2;config.v[s3g_thru_generate::map]=3;
  auto lane=t->sequenceLive.tracks[0];lane.length=32;const auto generated=s3g_thru_generate::build(lane,config,ctx);assert(generated.enabled>0);
  t->setPerformanceMode(0);t->controls.algorithm=Engine::PlaybackAlgorithm::slices;t->controls.sampleRegionMode=Engine::RegionMode::file;t->controls.sampleLane=0;t->rootNote=60;
  std::array<bool,128> reached{};auto& voice=t->voices[0];voice.sourcePad=-1;voice.part=0;voice.sequence.active=false;
  for(int note=0;note<128;++note){voice.note=note;voice.sliceCached=false;t->prepareSliceVoice(voice,t->controls);const int index=(note-60+128)%128;assert(voice.sliceLow==float(index)/128);reached[index]=true;}
  for(bool hit:reached)assert(hit);
  assert(t->engine.setLaneRegions(0,map.points.data(),128));
  std::puts("128 slice addresses: final explicit trig lock, terminal boundary, native region reader and onset-source scheduling: PASS");
}
int main(int argc,char** argv) {
  test128Addresses();
  testSliceSourceConsistency();
  char folder[]="/tmp/thru-sequence-slices-test.XXXXXX";assert(mkdtemp(folder));
  auto t=std::make_unique<ThruInstance>();assert(t->prepare(folder));t->stopBackgroundWork();t->setPerformanceMode(6);
  for(int p=0;p<4;++p)source(*t,p);
  t->selectSplitPart(0,false);t->resetSequenceClock();
  auto& lane=t->sequenceLive.tracks[0];lane.timeMode=true;lane.timeMs=900;lane.trigs[0].enabled=true;
  setParam(t.get(),"seq_hold","0");assert(t->sequenceSoundEditing());
  // The old POS-only interpretation remains exact until a SLIC lock is written.
  const auto legacy=t->sequenceSliceSelection(0,0,0,t->sequenceLive);
  assert(legacy.number==1&&legacy.count==4&&!legacy.explicitAddress);
  const auto* parameter=s3g_thru_midi::find(s3g_thru_sequence::sliceLockId);assert(parameter);
  assert(midiMaximum(*t,*parameter,0)==4);
  setParam(t.get(),"seq_slice","3");
  assert(t->sequenceLive.soundLocks.find(0,0,0,3913)->value==3);
  auto info=t->sequenceSliceSelection(0,0,0,t->sequenceLive);assert(info.valid&&info.number==3&&info.low==.37f&&info.high==.83f&&info.own);
  auto* voice=t->sliceAuditionVoice();(void)voice;
  bool seen=false;for(auto& v:t->voices)if(v.active&&v.sequence.audition&&v.held){seen=true;assert(v.sequence.sliceIndex==2&&v.sequence.startPhase==0);assert(v.sliceLow==.37f&&v.sliceHigh==.83f&&v.sliceAbsolute);}
  assert(seen);
  std::array<int16_t,256> block{};double energy=0;
  for(int n=0;n<8;++n){t->render(block.data(),128);for(auto x:block)energy+=std::abs(int(x));}
  assert(energy>1000);
  for(const auto& v:t->voices)if(v.active&&v.sequence.audition&&v.held)assert(v.engine.normalizedPosition()>=.37f&&v.engine.normalizedPosition()<.83f);
  // Pitch never selects a different slice; each Burst child can override it.
  setParam(t.get(),"seq_note","12");assert(t->sequenceSliceSelection(0,0,0,t->sequenceLive).number==3);
  setParam(t.get(),"seq_burst","2");setParam(t.get(),"seq_child","2");
  info=t->sequenceSliceSelection(0,0,2,t->sequenceLive);assert(info.number==3&&info.inherited&&!info.own);
  setParam(t.get(),"seq_slice","4");assert(t->sequenceSliceSelection(0,0,2,t->sequenceLive).number==4);
  setParam(t.get(),"seq_sound_clear","3913");assert(t->sequenceSliceSelection(0,0,2,t->sequenceLive).number==3);
  setParam(t.get(),"seq_slice","4");setParam(t.get(),"seq_copy","1");setParam(t.get(),"seq_hold","1");setParam(t.get(),"seq_paste","1");
  assert(t->sequenceLive.soundLocks.find(0,1,0,3913)->value==3&&t->sequenceLive.soundLocks.find(0,1,2,3913)->value==4);
  // Invalid edits leave the record untouched, and recalled missing IDs are silent.
  setParam(t.get(),"seq_slice","5");assert(t->sequenceLive.soundLocks.find(0,1,0,3913)->value==3);
  setParam(t.get(),"seq_hold","-1");t->sequenceLive.soundLocks.set(0,1,0,3913,12);t->sequencePlayback=t->sequenceLive;
  std::array<unsigned,8> ages{};for(std::size_t i=0;i<ages.size();++i)ages[i]=t->voices[i].age;
  t->startSequenceVoice(0,1,0,.25,false,10);
  for(std::size_t i=0;i<ages.size();++i)assert(ages[i]==t->voices[i].age);
  info=t->sequenceSliceSelection(0,1,0,t->sequenceLive);assert(!info.valid&&info.number==12&&info.count==4);
  // All four lanes have independent addressing and two-voice ownership.
  for(int p=0;p<4;++p){t->selectSplitPart(p,false);setParam(t.get(),"seq_hold","2");applyNrpn(*t,5+p,3913,16383,MOVE_MIDI_SOURCE_EXTERNAL);assert(t->sequenceLive.soundLocks.find(p,2,0,3913)->value==4);setParam(t.get(),"seq_hold","-1");}
  t->selectSplitPart(0,false);t->sequencePlayback=t->sequenceLive;
  for(int p=0;p<4;++p)for(int repeat=0;repeat<3;++repeat)t->startSequenceVoice(p,2,0,.25,false,20+repeat);
  for(int n=0;n<20;++n){t->render(block.data(),128);}
  for(int p=0;p<4;++p){int active=0;for(const auto& v:t->voices)if(v.active&&v.sequence.active&&v.part==p)++active;assert(active<=2);}
  // Browser receipts reject a stale map count, retain Move focus and support clear.
  std::snprintf(t->composerPanelOwner.data(),65,"slice-test");t->composerLease.store(ThruInstance::composerClock()+1000000);
  setParam(t.get(),"composer_edit","slice-test|1|s|0|0|0|3913|3|0|2");assert(t->composerEditReceipts[1].load()==3);
  setParam(t.get(),"composer_edit","slice-test|2|s|0|0|0|3913|5|0|2");assert(t->composerEditReceipts[2].load()==4);
  assert(t->sequenceLive.soundLocks.find(0,0,2,3913)->value==3);
  setParam(t.get(),"composer_edit","slice-test|3|s|0|0|0|3913|3|1|2");assert(t->composerEditReceipts[3].load()==7&&!t->sequenceLive.soundLocks.find(0,0,2,3913));
  // Source/count locks belong to the same trig and Burst scope as SLIC.
  auto edited=marked();edited.count=2;edited.points={0,.6f,1};t->activeClipSlot()->sliceLanes[0].edited=edited;
  t->sequenceLive.soundLocks.set(0,0,0,1031,3);
  auto scoped=t->sequenceSliceSelection(0,0,0,t->sequenceLive);assert(scoped.count==2&&!scoped.valid);
  t->sequenceLive.soundLocks.set(0,0,1,1031,2);
  scoped=t->sequenceSliceSelection(0,0,1,t->sequenceLive);assert(scoped.count==4&&scoped.number==3&&scoped.valid&&scoped.low==.37f);
  t->sequenceLive.soundLocks.erase(0,0,0,1031);t->sequenceLive.soundLocks.erase(0,0,1,1031);
  // Existing typed lock storage/portable JSON needs no new core offsets.
  auto j=t->composerLocks(lane.trigs[0].locks,true,&t->sequenceLive.soundLocks,0,0,0);
  s3g_thru_pack::locks(j,"locks");assert(j.at("sound").at("seq_slice").number()==3);
  s3g_thru_sequence::Values restored; s3g_thru_sequence::SoundLocks pool;t->composerReadLocks(restored,j,true,&pool,0,0,0);assert(pool.find(0,0,0,3913)->value==3);
  setParam(t.get(),"seq_hold","0");std::array<char,8192> state{};assert(t->sequenceState(state.data(),state.size())>0);
  const auto snapshot=s3g_thru_json::parse(state.data());assert(snapshot.at("slice").at("number").number()==3&&snapshot.at("slice").at("count").number()==4);
  if(argc>1){std::FILE* f=std::fopen(argv[1],"wb");assert(f);std::fputs(state.data(),f);std::fclose(f);}
  setParam(t.get(),"seq_hold","-1");assert(t->savePersistentState());
  auto reloaded=std::make_unique<ThruInstance>();assert(reloaded->prepare(folder));reloaded->stopBackgroundWork();
  assert(reloaded->activeClipSlot()->sequence.soundLocks.find(0,0,0,3913)->value==3);
  assert(reloaded->activeClipSlot()->sequence.soundLocks.find(0,1,2,3913)->value==4);
  // A missing recalled address never wraps; clearing restores untouched POS.
  reloaded->setPerformanceMode(6);source(*reloaded,0);reloaded->sequenceStep=1;reloaded->sequenceChild=0;
  assert(!reloaded->sequenceSliceSelection(0,1,0,reloaded->sequenceLive).valid);
  setParam(reloaded.get(),"seq_slice","0");assert(!reloaded->sequenceLive.soundLocks.find(0,1,0,3913));
  assert(reloaded->sequenceLive.tracks[0].trigs[1].locks.values[0]==lane.trigs[0].locks.values[0]);
  reloaded->fileSliceMaps[0]={};reloaded->sequenceLive.soundLocks.set(0,0,0,3913,3);reloaded->sequencePlayback=reloaded->sequenceLive;
  const auto unavailable=reloaded->sequenceSliceSelection(0,0,0,reloaded->sequenceLive);assert(!unavailable.valid&&unavailable.count==0);
  setParam(reloaded.get(),"seq_hold","0");setParam(reloaded.get(),"seq_slice","1");assert(reloaded->sequenceLive.soundLocks.find(0,0,0,3913)->value==3);
  setParam(reloaded.get(),"seq_sound_clear","3913");assert(!reloaded->sequenceLive.soundLocks.find(0,0,0,3913));
  t.reset();reloaded.reset();std::filesystem::remove_all(folder);
  std::cout<<"Sequence explicit slices: irregular WAV maps, exact stereo starts, pitch, Burst inheritance, four lanes, MIDI, stealing, missing IDs, copy, JSON and restart: PASS\n";
}
