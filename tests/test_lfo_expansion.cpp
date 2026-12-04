#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <iostream>
#include <tuple>

using namespace s3g_thru_lfo;
static int destId(const char* key){for(const auto& d:destinations)if(!std::strcmp(d.key,key))return int(&d-destinations.data());assert(false);return 0;}
static void inject(ThruInstance& t,int slot,int part,int dest,float amount,int filter=-1){
 t.controlLfoRouted=true;auto& r=t.controlLfoRuntime[slot];r={};r.initialized=true;r.spanEnvelope=std::abs(amount);
 r.routes[0]={{part,filter,dest},amount,amount,0,0,0,0};
}
static const PlaybackVoice& newest(const ThruInstance& t){const PlaybackVoice* p=nullptr;for(const auto& v:t.voices)if(v.active&&(!p||v.age>p->age))p=&v;assert(p);return *p;}
static auto hit(const PlaybackVoice& v){return std::make_tuple(v.note,v.velocity,v.sequence.frames);}
static float valueOf(const Engine::Controls& c,int field){
 if(field>=s3g_thru_bore::controlOffset)
  return c.bore.patches[0].v[field-s3g_thru_bore::controlOffset];
 if(field>=704)return c.lowform.patches[0].v[field-704];
 if(field>=576)return c.partials.patches[0].v[field-576];
 if(field>=544)return c.reson.patches[0].v[field-544];
 if(field>=448)return c.noise.patches[0].v[field-448];
 if(field>=384)return c.fm.patches[0].v[field-384];
 if(field>=320)return c.scanned.patches[0].v[field-320];
 return lockedValue(c,1,field);
}
static void testEngineValidation(){
 for(int e=-1;e<engineCount;++e){Config c;c.engine=e;assert(valid(c));c.poolRoutes[0].id={0,e,306};assert(valid(c));
  auto* f=std::tmpfile();assert(f&&ThruInstance::writePoolConfig(f,c));std::rewind(f);Config copy;assert(ThruInstance::readPoolConfig(f,copy));assert(copy.engine==e&&copy.poolRoutes[0].id.engine==e);std::fclose(f);}
 Config c;c.engine=engineCount;assert(!valid(c));c.engine=-1;c.poolRoutes[0].id.engine=engineCount;assert(!valid(c));c.poolRoutes[0].id.engine=-2;assert(!valid(c));
 std::cout<<"LFO filters: all "<<engineCount<<" engines and ANY survive binary validation; malformed filters refused: PASS\n";
}
static void testSequence(ThruInstance& t){
 t.setPerformanceMode(6);t.selectSplitPart(0,false);auto& lane=t.sequenceLive.tracks[0];lane.timeMode=true;lane.timeMs=500;lane.velocity=100;lane.scaleEntry=false;setCount(lane.trigs[0],2);
 for(int e=0;e<engineCount;++e){
  t.controls.algorithm=static_cast<Engine::PlaybackAlgorithm>(e);t.splitClipControls[0]=t.controls;t.sequencePlayback=t.sequenceLive;t.controlLfoRuntime={};t.controlLfoRouted=false;
  t.startSequenceVoice(0,0,0,.25,false,-1);const auto baseline=hit(newest(t));
  Config c;for(int f=1;f<4;++f)assert(t.controlLfoDestinationAvailable(c,301+f));assert(t.controlLfoDestinationAvailable(c,301)==(e==5));
  inject(t,0,0,302,0);t.startSequenceVoice(0,0,0,.25,false,-1);assert(hit(newest(t))==baseline);
  inject(t,0,0,302,.25f,e);inject(t,1,0,303,-1,e);inject(t,2,0,304,1,e);t.startSequenceVoice(0,0,0,.25,false,-1);
  const auto& v=newest(t);assert(v.note==72&&v.velocity==37&&std::abs(double(v.sequence.frames)/t.sampleRate-2)<.001);
  const auto held=hit(v);inject(t,2,0,304,-1,e);assert(hit(v)==held);
  // A filter for another engine leaves each note's authored base untouched.
  t.controlLfoRuntime={};inject(t,0,0,302,1,(e+1)%engineCount);assert(t.sequenceLfoValue(0,1,0)==0);
  // Every Burst child gets its own inherited or explicit base and current phase.
  t.controlLfoRuntime={};lane.trigs[0].events[1].locks.mask=2;lane.trigs[0].events[1].locks.values[1]=7;t.sequencePlayback=t.sequenceLive;
  inject(t,0,0,302,.25f,e);t.startSequenceVoice(0,0,1,.25,false,-1);assert(newest(t).note==79);lane.trigs[0].events[1].locks={};
  lane.timeMode=false;t.sequencePlayback=t.sequenceLive;t.controlLfoRuntime={};inject(t,0,0,305,1,e);t.startSequenceVoice(0,0,0,.25,false,-1);assert(std::abs(double(newest(t).sequence.frames)/t.sampleRate-.5)<.001);
  assert(!t.controlLfoDestinationAvailable(c,304)&&t.controlLfoDestinationAvailable(c,305));lane.timeMode=true;
 }
 t.setPerformanceMode(0);Config c;for(int f=0;f<5;++f)assert(!t.controlLfoDestinationAvailable(c,301+f));
 std::cout<<"Sequence LFOs: all "<<engineCount<<" engines, source-free notes, TIME/STEP, independent Burst locks, held voices and filters: PASS\n";
}
static void testDestinations(ThruInstance& t){
 t.setPerformanceMode(0);t.controlLfoRuntime={};auto c=t.controls;c.glitchMode=Engine::GlitchMode::scatter;c.textureMode=1;c.motionSound=Engine::MotionSound::freeze;
 for(auto& p:c.fm.patches){p.v[s3g_thru_fm::mode]=1;p.v[s3g_thru_fm::impact]=50;}
 for(auto& p:c.scanned.patches)p.v[s3g_thru_scanned::art]=1;
 for(auto& p:c.noise.patches){p.v[s3g_thru_noise::type]=0;p.v[s3g_thru_noise::count]=32;}
 for(auto& p:c.partials.patches){p.v[s3g_thru_partials::type]=0;p.v[s3g_thru_partials::count]=32;}
 for(auto& p:c.lowform.patches){p.v[s3g_thru_lowform::texture_type]=1;p.v[s3g_thru_lowform::texture_level]=50;}
 for(int id=306;id<int(destinations.size());++id){const auto& d=destinations[id];if(d.domain!=Domain::engine)continue;int e=0;while(!(d.engines&(1u<<e)))++e;c.algorithm=static_cast<Engine::PlaybackAlgorithm>(e);t.controls=c;
  Config cfg;cfg.engine=e;assert(t.controlLfoDestinationAvailable(cfg,id));const float base=valueOf(c,d.parameter);const float amount=base>=(d.low+d.high)*.5f?-.4f:.4f;
  t.controlLfoRuntime={};inject(t,0,0,id,amount,e);auto changed=c;t.applyControlLfoControls(changed,0,Domain::engine);const float value=valueOf(changed,d.parameter);assert(std::isfinite(value)&&value>=d.low&&value<=d.high&&std::abs(value-base)>1e-6f);
  if(d.stepped)assert(value==std::round(value));
  if(e==18&&d.parameter>=s3g_thru_noise::controlOffset+s3g_thru_noise::bands)assert(changed.noise.patches[0].v[s3g_thru_noise::style]==c.noise.patches[0].v[s3g_thru_noise::style]);
 }
 t.controls=c;t.controls.algorithm=Engine::PlaybackAlgorithm::glitch;t.controls.glitchMode=Engine::GlitchMode::repeat;Config cfg;assert(!t.controlLfoDestinationAvailable(cfg,destId("glitch_jump")));
 t.controls.algorithm=Engine::PlaybackAlgorithm::texture;t.controls.textureMode=0;assert(!t.controlLfoDestinationAvailable(cfg,destId("texture_group")));
 t.controls.algorithm=Engine::PlaybackAlgorithm::noise;for(auto& p:t.controls.noise.patches)p.v[s3g_thru_noise::count]=4;assert(!t.controlLfoDestinationAvailable(cfg,destId("noise_band_5")));
 t.controls.algorithm=Engine::PlaybackAlgorithm::partials;for(auto& p:t.controls.partials.patches){p.v[s3g_thru_partials::type]=2;p.v[s3g_thru_partials::count]=8;}assert(!t.controlLfoDestinationAvailable(cfg,destId("partials_band_9")));
 std::cout<<"Curated targets: real controls, active variants/bands, bounded values and harmonic-grid preservation: PASS\n";
}
static void testScannedOnset(){
 namespace s=s3g_thru_scanned;s::Config p;p.v[s::art]=1;p.v[s::impact]=60;s::Instrument a,b;a.prepare();b.prepare();std::array<s::Config,4> patches{};patches.fill(p);
 a.setPatchRange(0,0);b.setPatchRange(0,0);for(int n=0;n<1000;++n){a.tick(patches,0,110,44100);b.tick(patches,0,110,44100);}
 auto changed=patches;changed[0].v[s::pick]=85;changed[0].v[s::hit]=20;changed[0].v[s::impact]=10;changed[0].v[s::hardness]=5;a.beginBlock(changed);b.beginBlock(patches);
 for(int n=0;n<1000;++n){const auto x=a.tick(changed,0,110,44100),y=b.tick(patches,0,110,44100);assert(x==y);}
 a.reset();b.reset();a.setPatchRange(0,0);b.setPatchRange(0,0);a.tick(changed,0,110,44100);b.tick(patches,0,110,44100);assert(a.models[0].y!=b.models[0].y);
 std::cout<<"SCANNED excitation: changes affect new notes without restarting held physics or hammer tails: PASS\n";
}
static void testLiveLane(ThruInstance& t){
 t.setPerformanceMode(6);t.selectSplitPart(0,false);t.controls.algorithm=Engine::PlaybackAlgorithm::slices;t.controls.sampleRegionMode=Engine::RegionMode::equal;t.controls.sampleRegionCount=8;t.controls.locus=.2f;t.controls.field=1;t.splitClipControls[0]=t.controls;t.sequencePlayback=t.sequenceLive;t.controlLfoRuntime={};
 inject(t,0,0,301,1);t.controlLfoRuntime[0].routes[0].automatic=t.controlLfoRuntime[0].routes[0].autoFrom=1;t.controlLfoRuntime[0].routes[0].span=t.controlLfoRuntime[0].routes[0].spanFrom=1;t.startSequenceVoice(0,0,0,.25,false,-1);const auto& hit=t.sequenceLastHits[0];assert(hit.serial&&hit.slice==8&&hit.count==8&&hit.low==.875f&&hit.high==1);
 t.composerPanelWatching.store(true);t.composerLease.store(ThruInstance::composerClock()+100000);t.composerWatchFocus=0;t.composerWatchStep=-1;t.composerWatchCount=1;t.composerWatchIds[0]=1;captureComposerReadouts(t);
 assert(t.composerSequenceHitSerial.load()==hit.serial&&t.composerSequenceHit[2].load()==8&&t.composerSequenceHit[5].load()==.875f&&t.composerReadoutStep.load()==-1);
 ++t.wavesetSourceRevisions[0];captureComposerReadouts(t);assert(t.composerSequenceHitSerial.load()==0);
 // Browsing another lane never borrows the first lane's last played slice.
 t.composerWatchFocus=1;captureComposerReadouts(t);assert(t.composerSequenceHitSerial.load()==0);t.resetSequenceClock();assert(t.sequenceLastHits[0].serial==0);
 t.composerPanelWatching.store(false);t.composerWatchCount=0;
 std::cout<<"Browser lane feedback: actual slice boundaries without a held step, part isolation and transport reset: PASS\n";
}
static void testNoiseNormalization(){
 namespace n=s3g_thru_noise;n::Config c;c.v[n::count]=32;n::Model model;model.reset(c,1,44100,110);
 for(int i=0;i<6000;++i){if(i==2000)for(int band=0;band<32;++band)model.target.v[n::bands+band]=0;
  const float prior=model.normal;const auto x=model.tick(110,44100,true);assert(std::isfinite(x[0])&&std::isfinite(x[1]));assert(i==0||std::abs(model.normal-prior)<.004f);}
 std::cout<<"NOISE band normalization: bounded gain changes while a complete bank fades: PASS\n";
}
static void testPersistence(ThruInstance& t,const char* folder){
 t.setPerformanceMode(0);t.controls.algorithm=Engine::PlaybackAlgorithm::reson;t.controlLfoRuntime={};t.controlLfoPool={};
 for(int slot=0;slot<7;++slot){auto& c=t.controlLfoPool[slot];c.engine=15+slot;c.v[0]=float(destId(std::array<const char*,7>{"table_tune","scanned_tune","fm_tune","noise_tune","reson_tune","partials_tune","lowform_tune"}[slot]));c.v[depth]=.4f;c.captured=true;c.poolRoutes[0].id={0,c.engine,int(c.v[0])};c.poolRoutes[0].value=.2f;}
 t.captureActiveClip(true);auto json=std::make_unique<std::array<char,kStateTextSize>>();assert(t.serializeState(json->data(),json->size())>0);
 auto other=std::make_unique<ThruInstance>();assert(other->prepare(nullptr));other->stopBackgroundWork();assert(other->restoreState(json->data()));for(int i=0;i<7;++i)assert(other->controlLfoPool[i].engine==15+i);other.reset();
 assert(t.savePersistentState());other=std::make_unique<ThruInstance>();assert(other->prepare(folder));other->stopBackgroundWork();for(int i=0;i<7;++i){assert(other->controlLfoPool[i].engine==15+i);assert(other->controlLfoPool[i].poolRoutes[0].id.engine==15+i);}other->persistenceEnabled=false;
 std::cout<<"Persistence: seven explicitly filtered synth routes survive JSON, clip capture and disk restart: PASS\n";
}
int main(){testEngineValidation();char folder[]="/tmp/thru-lfo-expanded.XXXXXX";assert(mkdtemp(folder));auto t=std::make_unique<ThruInstance>();assert(t->prepare(folder));t->stopBackgroundWork();
 for(int lane=0;lane<4;++lane){for(int ch=0;ch<2;++ch)for(int n=0;n<44100;++n)t->engine.writableLane(lane,ch)[n]=.25f*std::sin(n*.03f);assert(t->engine.adoptLane(lane,44100,44100));}
 testSequence(*t);testDestinations(*t);testScannedOnset();testLiveLane(*t);testNoiseNormalization();testPersistence(*t,folder);t->persistenceEnabled=false;t.reset();std::filesystem::remove_all(folder);
}
