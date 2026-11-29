// Read-only scope through the same Move setter, audio and bounded snapshot ABI.
#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace s3g_thru_lfo;
static int destinationId(const char* key){for(std::size_t i=1;i<destinations.size();++i)if(!std::strcmp(destinations[i].key,key))return int(i);assert(false);return 0;}
static void source(ThruInstance& t){
 for(int ch=0;ch<2;++ch)for(int i=0;i<44100;++i)t.engine.writableLane(0,ch)[i]=.2f*std::sin(i*.031f)*(ch?.8f:1.f);
 assert(t.engine.adoptLane(0,44100,44100));t.controls.algorithm=Engine::PlaybackAlgorithm::sample;t.controls.sampleMode=Engine::SampleMode::loop;t.controls.field=1;t.controls.locus=.5;t.controls.manualLane=0;
}
static Config config(int dest,int part=0){Config c;c.v[destination]=float(dest);c.target=part;c.v[wave]=0;c.v[s3g_thru_lfo::clock]=1;c.v[rate]=16;c.v[depth]=.8;c.v[smooth]=3;return c;}
static void block(ThruInstance& t,int n){std::array<int16_t,256> b{};for(int i=0;i<n;++i)t.render(b.data(),128);}
static s3g_thru_json::Value packet(ThruInstance& t){char b[8192]{};assert(getParam(&t,"lfo_scope_state",b,sizeof(b))>0);auto j=s3g_thru_json::parse(b);char wrapped[8192]{};assert(getParam(&t,"ui_poll_scope",wrapped,sizeof(wrapped))>0);assert(s3g_thru_json::parse(wrapped).at("values").at("lfo_scope_state").string()==b);return j;}
int main(int argc,char** argv){
 char folder[]="/tmp/thru-lfo-scope-test.XXXXXX";assert(mkdtemp(folder));const auto other=std::string(folder)+"/reference";std::filesystem::create_directory(other);
 auto t=std::make_unique<ThruInstance>(),ref=std::make_unique<ThruInstance>();assert(t->prepare(folder)&&ref->prepare(other.c_str()));t->stopBackgroundWork();ref->stopBackgroundWork();source(*t);source(*ref);
 const int speed=destinationId("speed");t->controlLfoPool[0]=ref->controlLfoPool[0]=config(speed);
 t->padNoteOn(68,100);ref->padNoteOn(68,100);block(*t,2);block(*ref,2);assert(t->lfoScope.tick==0);
 const auto before=t->controlLfoPool;const auto points=t->activeClipSlot()->clipPointCount;const auto edit=t->controlLfoEdit;
 setParam(t.get(),"lfo_scope_enable","1");setParam(t.get(),"lfo_scope_select","8");assert(t->controlLfoEdit==7);for(int i=0;i<8;++i)assert(t->controlLfoPool[i].v==before[i].v&&t->controlLfoPool[i].target==before[i].target);assert(t->activeClipSlot()->clipPointCount==points);t->controlLfoEdit=edit;
 std::array<int16_t,256> a{},b{};for(int n=0;n<1000;++n){t->render(a.data(),128);ref->render(b.data(),128);assert(a==b);}
 auto p=packet(*t);assert(p.at("rows").arrayValue().size()==8);const auto& row=p.at("rows").arrayValue()[0];assert(row.at("available").number()==1&&row.at("history").string().size()==256);assert(p.at("rows").arrayValue()[1].at("history").string().empty());
 bool envelope=false;const auto& h=row.at("history").string();for(std::size_t i=0;i<h.size();i+=4)envelope|=h.substr(i,2)!=h.substr(i+2,2);assert(envelope); // 16 Hz is retained as extrema, not a falsely slow UI curve.
 assert(t->controlLfoRuntime[0].position==ref->controlLfoRuntime[0].position&&t->controlLfoRuntime[0].output==ref->controlLfoRuntime[0].output);
 t->controlLfoPool[0]=config(destinationId("part_pan"));t->advanceControlLfos(128);assert(t->lfoScope.slots[0].valid<=1&&t->lfoScope.slots[0].hit==0);
 // All eight slots and both signed depth directions remain bounded at full payload.
 for(int i=0;i<8;++i){t->controlLfoPool[i]=config(speed);t->controlLfoPool[i].v[depth]=i%2?-.7f:.7f;}
 block(*t,800);p=packet(*t);for(const auto& r:p.at("rows").arrayValue())assert(r.at("history").string().size()==256);
 char shortPacket[4]{'x','x','x','x'};assert(getParam(t.get(),"lfo_scope_state",shortPacket,sizeof(shortPacket))==-1&&shortPacket[0]==0);
 // Actual Sequence decisions mark the scope; probability rejection and missing
 // addresses do not generate a marker or replace LAST HIT.
 t->setPerformanceMode(6);t->selectSplitPart(0,false);source(*t);t->controls.algorithm=Engine::PlaybackAlgorithm::slices;t->controls.sampleRegionMode=Engine::RegionMode::file;t->splitClipControls[0]=t->controls;
 auto& map=t->fileSliceMaps[0];map.count=4;map.points={0,.1f,.4f,.8f,1};
 for(auto& c:t->controlLfoPool)c={};t->controlLfoPool[0]=config(301);auto& lane=t->sequenceLive.tracks[0];lane.length=1;lane.rate=4;lane.timeMode=true;lane.timeMs=60;lane.trigs[0].enabled=true;lane.trigs[0].probability=0;
 t->commitSequenceEdit();t->setClipPlaying(true);block(*t,150);assert(t->lfoScope.slots[0].hit==0);
 lane.trigs[0].probability=1;setCount(lane.trigs[0],2);t->commitSequenceEdit();block(*t,150);p=packet(*t);const auto exported=p;
 s3g_thru_json::Value ui=s3g_thru_json::Value::object();ui["scope"]=exported;ui["poll"]=s3g_thru_json::Value::object();
 for(const char* group:{"fast","status","sequence","sources","composition","diagnostics","midi","scope"}){char key[48]{},text[8192]{};std::snprintf(key,sizeof(key),"ui_poll_%s",group);assert(getParam(t.get(),key,text,sizeof(text))>0);ui["poll"][group]=s3g_thru_json::parse(text);}
 ui["editor"]=s3g_thru_json::Value::array();for(int n=0;n<16;++n){char key[48]{},text[16384]{};std::snprintf(key,sizeof(key),"ui_editor_chunk:%d",n);assert(getParam(t.get(),key,text,sizeof(text))>0);auto chunk=s3g_thru_json::parse(text);const int chunks=int(chunk.at("chunks").number());ui["editor"].push(chunk);if(n+1==chunks)break;}
 const auto& hit=p.at("rows").arrayValue()[0];assert(hit.at("hit").string()!="0"&&hit.at("slice").number()>=1&&hit.at("slice").number()<=4&&hit.at("count").number()==4);assert(hit.at("hits").string().find('1')!=std::string::npos);
 const auto hitSerial=t->lfoScope.slots[0].hit;lane.trigs[0].probability=0;t->commitSequenceEdit();block(*t,150);assert(t->lfoScope.slots[0].hit==hitSerial);
 ++t->wavesetSourceRevisions[0];t->advanceControlLfos(128);assert(t->lfoScope.slots[0].hit==0&&t->lfoScope.slots[0].slice==0);
 t->setClipPlaying(false);t->advanceControlLfos(128);const auto epoch=t->lfoScope.epoch;t->activeClip=1;t->advanceControlLfos(128);assert(t->lfoScope.epoch!=epoch&&t->lfoScope.slots[0].valid==0);
 t->activeClip=0;t->advanceControlLfos(128);t->controlLfoPool[0].v[mode]=1;block(*t,5);assert(!t->lfoScope.slots[0].running);
 if(argc>1){std::ofstream file(argv[1]);file<<s3g_thru_json::stringify(exported);std::ofstream uiFile(std::string(argv[1])+".ui.json");uiFile<<s3g_thru_json::stringify(ui);}
 setParam(t.get(),"lfo_scope_enable","0");const auto tick=t->lfoScope.tick;block(*t,50);assert(!t->lfoScope.enabled&&t->lfoScope.tick==tick);
 t.reset();ref.reset();std::filesystem::remove_all(folder);
 std::cout<<"LFO scope: disabled capture, exact audio parity, eight-slot min/max bounds, side-effect-free selection, routes/clip/source isolation, real probability/Burst hit markers and bounded snapshots: PASS\n";
}
