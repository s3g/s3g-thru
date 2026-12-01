#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <iostream>
#include <thread>
using J=s3g_thru_json::Value;
namespace fs=std::filesystem;
static void drive(ThruInstance& t){std::int16_t audio[256]{};t.render(audio,128);std::this_thread::sleep_for(std::chrono::microseconds(250));}
int main(){
 char folder[]="/tmp/thru-browser-projects.XXXXXX";assert(mkdtemp(folder));const std::string root=fs::canonical(folder).string();
 auto t=std::make_unique<ThruInstance>();assert(t->prepare(root.c_str()));t->stopBackgroundWork();
 s3g_thru_names::assign(t->projectTitle,"Original");t->controls.algorithm=Engine::PlaybackAlgorithm::fm;t->captureActiveClip(true);assert(t->savePersistentState());assert(t->startBackgroundWork());
 int requestId=0;
 auto send=[&](const char* op,J q){
  const auto id=std::to_string(++requestId),file="request-"+id+".json";
  if(std::strcmp(op,"hello"))s3g_thru_pack::atomicFile(t->composerRoot+"/uploads/"+file,s3g_thru_json::stringify(q));
  const auto packet="browser|"+id+"|"+op+"|"+(std::strcmp(op,"hello")?file:"")+"|"+std::to_string(t->persistentRevision);
  assert(t->setComposerParam("composer_command",packet.c_str()));
  for(int i=0;i<30000;++i){drive(*t);const auto path=t->composerRoot+"/replies/browser-"+id+".json";if(fs::exists(path))return s3g_thru_json::parse(s3g_thru_pack::readFile(path,1024*1024));}
  std::cerr<<"Browser Projects timeout: "<<t->composerPhase.load()<<" / "<<t->composerProjectsJob.load()<<" / "<<t->projectJob.load()<<"\n";std::abort();
 };
 auto wait=[&](){for(int i=0;i<30000&&(t->projectJob.load()!=ThruInstance::projectIdle||t->projectApplying);++i)drive(*t);assert(t->projectJob.load()==ThruInstance::projectIdle&&!t->projectApplying);};
 auto q=[&](const char* op){return t->composerObject({{"op",op},{"project",std::to_string(t->projectSerial)}});};
 auto run=[&](J data){return send("projects",data);};
 auto read=[&](){auto reply=run(q("status"));assert(reply.at("ok").boolean());return s3g_thru_json::parse(s3g_thru_pack::readFile(reply.at("result").string(),1024*1024));};
 auto select=[&](const J& data,const std::string& name,const char* op){auto result=q(op);for(const auto& e:data.at("entries").arrayValue())if(e.at("name").string()==name){result["index"]=e.at("index");result["entry"]=e.at("name");result["revision"]=data.at("revision");return result;}std::cerr<<"Missing project "<<name<<"\n";std::abort();};
 assert(send("hello",J()).at("ok").boolean());auto data=read();assert(data.at("name").string()=="Original");
 assert(run(q("list")).at("ok").boolean());wait();data=read();assert(data.at("entries").arrayValue().size()==1);
 auto rename=q("rename");rename["name"]="Original renamed";assert(run(rename).at("ok").boolean());assert(read().at("name").string()=="Original renamed");
 auto bad=q("rename");bad["name"]="../bad";assert(!run(bad).at("ok").boolean());assert(read().at("name").string()=="Original renamed");
 auto copy=q("save_as");copy["name"]="Working";assert(run(copy).at("ok").boolean());wait();assert(t->activeProjectId()!="legacy");const auto working=t->activeProjectId();const auto workingSerial=t->projectSerial;
 assert(read().at("name").string()=="Working");
 // Old project commands are rejected even if the new project has the same clip and engine.
 rename["name"]="Wrong target";assert(!run(rename).at("ok").boolean());assert(t->projectTitle==s3g_thru_names::Name({'W','o','r','k','i','n','g'}));
 const auto speed=t->controls.speed;const auto owner=t->composerPanelOwnerGeneration.load();
 auto edit=[&](std::uint64_t project,std::uint64_t gen,int seq){const auto packet=std::to_string(project)+","+std::to_string(gen)+"|browser|"+std::to_string(seq)+"|p|0|0|"+std::to_string(midiParameterForKey("speed")->id)+"|2|0|1";assert(handleComposerEdit(*t,"composer_edit_scoped",packet.c_str()));};
 edit(workingSerial-1,owner,900);assert(t->controls.speed==speed);edit(workingSerial,owner-1,901);assert(t->controls.speed==speed);edit(workingSerial,owner,902);assert(t->controls.speed==2.f);
 // A stale list from a physical Move scan cannot select or delete a different entry.
 assert(run(q("list")).at("ok").boolean());wait();data=read();auto trash=select(data,"Original renamed","delete");assert(t->setProjectParam("project_list","0"));wait();assert(!run(trash).at("ok").boolean());
 assert(run(q("list")).at("ok").boolean());wait();data=read();assert(run(select(data,"Original renamed","delete")).at("ok").boolean());wait();
 assert(run(q("trash_list")).at("ok").boolean());wait();data=read();assert(data.at("entries").arrayValue().size()==1);
 assert(run(select(data,"Original renamed","trash_info")).at("ok").boolean());wait();data=read();assert(data.at("trashBytes").number()>0);
 assert(run(select(data,"Original renamed","restore")).at("ok").boolean());wait();
 assert(run(q("recover_list")).at("ok").boolean());wait();data=read();assert(run(select(data,"Original renamed","history")).at("ok").boolean());wait();data=read();assert(!data.at("entries").arrayValue().empty());
 auto recover=select(data,data.at("entries").arrayValue()[0].at("name").string(),"recover");assert(run(recover).at("ok").boolean());wait();assert(t->activeProjectId()!=working);
 assert(run(q("list")).at("ok").boolean());wait();data=read();assert(run(select(data,"Working","open")).at("ok").boolean());wait();assert(t->activeProjectId()==working);
 // Invalid targets preserve the current project and a local operation error keeps the live status healthy.
 const auto invalid=root+"/project-data/p-bad";fs::create_directory(invalid);s3g_thru_pack::atomicFile(invalid+"/thru-state.json","invalid");
 assert(run(q("list")).at("ok").boolean());wait();data=read();assert(run(select(data,"Untitled","open")).at("ok").boolean());wait();assert(!t->projectSuccess&&t->activeProjectId()==working);assert(read().at("job").number()==0);fs::remove_all(invalid);
 // Project controls remain reachable while normal live editing is protected.
 t->projectLoadBlocked=true;assert(read().at("blocked").boolean());assert(run(q("list")).at("ok").boolean());wait();assert(read().at("blocked").boolean());t->projectLoadBlocked=false;
 auto fresh=q("new");fresh["name"]="Temporary";assert(run(fresh).at("ok").boolean());wait();assert(read().at("name").string()=="Temporary");
 assert(run(q("list")).at("ok").boolean());wait();data=read();assert(run(select(data,"Working","open")).at("ok").boolean());wait();
 assert(run(q("list")).at("ok").boolean());wait();data=read();assert(run(select(data,"Temporary","delete")).at("ok").boolean());wait();assert(run(q("trash_list")).at("ok").boolean());wait();data=read();assert(run(select(data,"Temporary","purge")).at("ok").boolean());wait();assert(t->projectSuccess&&t->activeProjectId()==working);
 assert(run(q("export")).at("ok").boolean());wait();data=read();const auto exported=data.at("output").string();assert(!exported.empty()&&fs::file_size(exported)>0);
 const auto uploaded=t->composerRoot+"/uploads/upload-backup.thru";fs::copy_file(exported,uploaded);
 auto imported=q("import");imported["upload"]="upload-backup.thru";imported["name"]="Browser backup.thru";assert(run(imported).at("ok").boolean());wait();assert(t->projectSuccess&&t->projectImportInstalled.load());data=read();assert(data.at("reopen").boolean());assert(fs::exists(root+"/projects/Browser backup.thru"));
 t->stopBackgroundWork();t->stopSampleWorker();t.reset();t=std::make_unique<ThruInstance>();assert(t->prepare(root.c_str())&&!t->projectLoadBlocked);t->stopBackgroundWork();t->stopSampleWorker();t.reset();fs::remove_all(root);
 std::cout<<"Browser Projects native: full protocol, native Open/New/Save As/Rename, recovery/Trash/purge, stale project/list rejection, scoped edits, protected access, invalid load preservation, export/upload/import/reopen: PASS\n";
}
