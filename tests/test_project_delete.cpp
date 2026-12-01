#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sys/wait.h>
static std::string bytes(const std::string& p){std::ifstream f(p,std::ios::binary);return {(std::istreambuf_iterator<char>(f)),{}};}
static void idle(ThruInstance& t){std::int16_t out[256]{};for(int n=0;n<20000&&(t.projectJob.load()!=ThruInstance::projectIdle||t.projectApplying||(t.sampleWorkerReady&&(t.pendingClipSourceMask||t.clipPreparationInFlight())));++n){t.render(out,128);usleep(1000);}assert(t.projectJob.load()==ThruInstance::projectIdle&&!t.projectApplying);}
static void command(ThruInstance& t,const char* key,int value=0){assert(t.setProjectParam(key,(std::to_string(value)+(std::strcmp(key,"project_delete")==0?","+std::to_string(t.projectListRevision):"")).c_str()));idle(t);}
static int entry(ThruInstance& t,const std::string& name){for(int i=0;i<t.projectListed;++i)if(name==t.projectFiles[i].data())return i;return -1;}
static int fault=0,operation=0;
static bool fail(s3g_thru_storage::Operation,const char*,const char*){return ++operation!=fault;}
static bool crash(s3g_thru_storage::Operation,const char*,const char*){if(++operation==fault)_exit(73);return true;}
static void testTrash(){
 char folder[]="/tmp/thru-project-trash.XXXXXX";assert(mkdtemp(folder));const std::string root=folder;
 auto t=std::make_unique<ThruInstance>();assert(t->prepare(folder));t->stopBackgroundWork();
 // Root/legacy project data shares its directory with the installed module.
 for(const char* keep:{"dsp.so","ui.js","module.json","thru-midi-custom.json"}){std::ofstream f(root+"/"+keep);f<<"module or device data";}
 std::filesystem::create_directory(root+"/projects");{std::ofstream f(root+"/projects/Backup.thru");f<<"portable backup";}
 const auto wav=root+"/thru-lane-1.wav";std::array<float,4096> left{},right{};left.fill(.1f);right.fill(-.1f);
 assert(t->writeStereoWavFile(left.data(),right.data(),left.size(),44100,wav.c_str(),(wav+".tmp").c_str(),true));
 std::copy(left.begin(),left.end(),t->engine.writableLane(0,0));std::copy(right.begin(),right.end(),t->engine.writableLane(0,1));assert(t->engine.adoptLane(0,left.size(),44100));
 t->currentLaneSourceKinds[0]=LaneSourceKind::capture;std::snprintf(t->currentLaneSourcePaths[0].data(),kPersistencePathSize,"%s",wav.c_str());
 t->copyCurrentSourcesToClip(*t->activeClipSlot());
 s3g_thru_names::assign(t->projectTitle,"Legacy");t->controls.algorithm=Engine::PlaybackAlgorithm::fm;t->setPerformanceMode(6);t->captureActiveClip(true);assert(t->savePersistentState());
 assert(t->startBackgroundWork());assert(t->setProjectParam("project_save_as","Working"));idle(*t);assert(t->projectSuccess);const auto active=t->activeProjectId();const auto activeDir=t->namedProjectDirectory(active),keptSample=std::string(t->clipSlots[t->activeClip].laneSourcePaths[0].data());assert(!keptSample.empty()&&keptSample!=wav&&std::filesystem::exists(keptSample));
 auto trashCommand=[&](const char* key,int index){assert(t->setProjectParam(key,(std::to_string(index)+","+std::to_string(t->projectListRevision)).c_str()));idle(*t);if(!t->projectSuccess)std::cerr<<"Trash command "<<key<<": "<<t->projectMessage.data()<<"\n";};
 command(*t,"project_list");trashCommand("project_delete",entry(*t,"Legacy"));assert(t->projectSuccess);
 command(*t,"project_trash_list");int index=entry(*t,"Legacy");assert(index>=0&&entry(*t,"Working")==-1);trashCommand("project_trash_info",index);assert(t->projectSuccess&&t->projectTrashBytes>0);
 // Stale list tokens cannot restore or permanently delete a different item.
 const auto oldRevision=t->projectListRevision;command(*t,"project_trash_list");assert(t->setProjectParam("project_restore",(std::to_string(index)+","+std::to_string(oldRevision)).c_str()));idle(*t);assert(!t->projectSuccess&&std::string(t->projectMessage.data())=="PROJECT LIST CHANGED");
 t->setClipPlaying(true);command(*t,"project_trash_list");index=entry(*t,"Legacy");trashCommand("project_purge",index);assert(!t->projectSuccess&&t->clipPlaying&&std::filesystem::exists(wav));
 // Restore is nondestructive and does not switch or stop the active project.
 command(*t,"project_trash_list");trashCommand("project_restore",entry(*t,"Legacy"));assert(t->projectSuccess&&t->clipPlaying&&t->activeProjectId()==active);command(*t,"project_list");assert(entry(*t,"Legacy")>=0);
 trashCommand("project_delete",entry(*t,"Legacy"));t->setClipPlaying(false);command(*t,"project_trash_list");index=entry(*t,"Legacy");
 // A current project with an absolute reference into the legacy project protects it.
 // Create an independent real native bank, including a reference in its BACKUP only.
 t->stopBackgroundWork();auto image=std::make_unique<ThruInstance::PersistenceSnapshot>();assert(t->readProjectSnapshot(activeDir,*image));
 const auto holder=root+"/project-data/p-abc";std::filesystem::create_directory(holder);std::snprintf(image->directory.data(),image->directory.size(),"%s",holder.c_str());
 image->clips[63].laneSourceKinds[0]=LaneSourceKind::capture;std::snprintf(image->clips[63].laneSourcePaths[0].data(),kPersistencePathSize,"%s",wav.c_str());assert(t->writeMetadataFiles(image.get()));
 image->clips[63].laneSourceKinds[0]=LaneSourceKind::empty;image->clips[63].laneSourcePaths[0][0]=0;assert(t->writeMetadataFiles(image.get()));
 assert(t->startBackgroundWork());command(*t,"project_trash_list");trashCommand("project_purge",entry(*t,"Legacy"));assert(!t->projectSuccess&&std::string(t->projectMessage.data())=="AUDIO USED ELSEWHERE"&&std::filesystem::exists(wav));
 t->stopBackgroundWork();std::filesystem::remove_all(holder);assert(t->startBackgroundWork());
 // The legacy whitelist leaves the module, exports and retained hard links intact.
 command(*t,"project_trash_list");trashCommand("project_purge",entry(*t,"Legacy"));assert(t->projectSuccess&&std::string(t->projectMessage.data())=="PERMANENTLY DELETED");
 assert(!std::filesystem::exists(wav)&&!std::filesystem::exists(root+"/thru-clips.bin")&&!std::filesystem::exists(root+"/history"));
 for(const char* keep:{"dsp.so","ui.js","module.json","thru-midi-custom.json","projects/Backup.thru"})assert(std::filesystem::exists(root+"/"+keep));
 assert(std::filesystem::exists(keptSample)&&bytes(keptSample).size()>44&&t->activeProjectId()==active);
 command(*t,"project_trash_list");assert(entry(*t,"Legacy")==-1);command(*t,"project_list");assert(entry(*t,"Legacy")==-1);
 // Named-project purge, including symlinks out to files that must survive.
 assert(t->setProjectParam("project_save_as","Disposable"));idle(*t);assert(t->projectSuccess);const auto disposable=t->namedProjectDirectory(t->activeProjectId());
 command(*t,"project_list");command(*t,"project_open",entry(*t,"Working"));assert(t->projectSuccess&&t->activeProjectId()==active);
 command(*t,"project_list");trashCommand("project_delete",entry(*t,"Disposable"));assert(t->projectSuccess);
 std::filesystem::create_directory_symlink(activeDir,disposable+"/outside");
 command(*t,"project_trash_list");index=entry(*t,"Disposable");const auto token=t->projectListRevision;
 // Cancellation before commit leaves all metadata and recordings intact.
 t->stopBackgroundWork();std::snprintf(t->projectChosenId.data(),t->projectChosenId.size(),"%s",std::filesystem::path(disposable).filename().c_str());t->projectCancel=true;assert(!t->purgeTrashedProject());t->projectCancel=false;assert(std::filesystem::exists(disposable+"/thru-clips.bin"));
 // Interrupted removal is not restorable; it stays in Trash for retry.
 assert(t->projectTrashFlag(disposable+"/.thru-purging"));std::filesystem::remove_all(disposable+"/captures");assert(!t->restoreTrashedProject());assert(std::string(t->projectMessage.data())=="DELETE INCOMPLETE");
 assert(t->startBackgroundWork());assert(t->setProjectParam("project_purge",(std::to_string(index)+","+std::to_string(token)).c_str()));idle(*t);assert(t->projectSuccess&&!std::filesystem::exists(disposable));
 assert(std::filesystem::exists(activeDir+"/thru-clips.bin")&&std::filesystem::exists(keptSample));command(*t,"project_trash_list");assert(t->projectFileCount==0);
 t->stopBackgroundWork();t->stopSampleWorker();assert(t->savePersistentState());t.reset();t=std::make_unique<ThruInstance>();assert(t->prepare(folder)&&t->activeProjectId()==active&&!t->projectLoadBlocked);t->stopBackgroundWork();t->stopSampleWorker();t.reset();
 std::filesystem::remove_all(root);std::cout<<"Trash native: Restore/live transport, stale tokens, stopped purge, backup references, legacy whitelist, retained hard links, symlink safety, interrupted retry, empty Trash and startup: PASS\n";
}

int main(){
 char folder[]="/tmp/thru-project-delete.XXXXXX";assert(mkdtemp(folder));const std::string root=folder;
 auto t=std::make_unique<ThruInstance>();assert(t->prepare(folder));t->stopBackgroundWork();t->stopSampleWorker();
 s3g_thru_names::assign(t->projectTitle,"Trial");t->controls.algorithm=Engine::PlaybackAlgorithm::fm;t->setPerformanceMode(6);t->sequenceLive.tracks[0].trigs[0].enabled=true;t->commitSequenceEdit();t->captureActiveClip(true);assert(t->savePersistentState());
 auto originalState=bytes(root+"/thru-state.json"),originalBank=bytes(root+"/thru-clips.bin");assert(!originalBank.empty());
 // Simulate a process dying at every durable metadata-write boundary. The
 // primary/backup names can be split; a coherent previous pair must survive.
 const auto interrupted=root+"/interrupted";std::filesystem::create_directory(interrupted);
 int crashes=0;
 for(int point=1;point<=20;++point){
  const auto dir=interrupted+"/case"+std::to_string(point);std::filesystem::create_directory(dir);
  for(const char* leaf:{"thru-state.json","thru-clips.bin","thru-state.json.bak","thru-clips.bin.bak"})if(std::filesystem::exists(root+"/"+leaf))std::filesystem::copy_file(root+"/"+leaf,dir+"/"+leaf);
  const auto pid=fork();assert(pid>=0);if(pid==0){std::snprintf(t->moduleDirectory.data(),t->moduleDirectory.size(),"%s",dir.c_str());t->projectSnapshotWriting=true;fault=point;operation=0;s3g_thru_storage::testHook=crash;const bool ok=t->writeMetadataFiles();_exit(ok?0:74);}
  int status=0;assert(waitpid(pid,&status,0)==pid&&WIFEXITED(status));const auto result=WEXITSTATUS(status);assert(result==73||result==0);
  auto image=std::make_unique<ThruInstance::PersistenceSnapshot>();assert(t->validateNamedProject(dir,*image,false));assert(image->clips[0].sequence.tracks[0].trigs[0].enabled);
  if(result==0)break;++crashes;
 }
 assert(crashes>=8);
 assert(t->startBackgroundWork());assert(t->setProjectParam("project_save_as","Working"));idle(*t);assert(t->projectSuccess);const auto active=t->activeProjectId();assert(active!="legacy");originalState=bytes(root+"/thru-state.json");originalBank=bytes(root+"/thru-clips.bin");
 t->setClipPlaying(true);assert(t->clipPlaying);const auto pointer=bytes(root+"/thru-active-project.txt");
 command(*t,"project_list");int selected=entry(*t,"Working");assert(selected>=0);command(*t,"project_delete",selected);assert(!t->projectSuccess&&std::string(t->projectMessage.data())=="OPEN ANOTHER PROJECT"&&t->clipPlaying&&t->activeProjectId()==active);
 assert(!std::filesystem::exists(t->namedProjectDirectory(active)+"/.thru-deleted"));
 // A canceled or failed tombstone commit never changes the project or pointer.
 command(*t,"project_list");const auto staleRevision=t->projectListRevision;const int staleEntry=entry(*t,"Trial");command(*t,"project_list");assert(t->setProjectParam("project_delete",(std::to_string(staleEntry)+","+std::to_string(staleRevision)).c_str()));idle(*t);assert(!t->projectSuccess&&std::string(t->projectMessage.data())=="PROJECT LIST CHANGED"&&t->clipPlaying);
 t->stopBackgroundWork();std::strcpy(t->projectChosenId.data(),"legacy");
 for(int point=1;point<=3;++point){fault=point;operation=0;s3g_thru_storage::testHook=fail;assert(!t->deleteNamedProject());s3g_thru_storage::testHook=nullptr;assert(!std::filesystem::exists(root+"/.thru-deleted"));assert(bytes(root+"/thru-state.json")==originalState&&bytes(root+"/thru-clips.bin")==originalBank);}
 t->projectCancel=true;assert(!t->deleteNamedProject());t->projectCancel=false;assert(!std::filesystem::exists(root+"/.thru-deleted"));
 assert(t->startBackgroundWork());command(*t,"project_list");selected=entry(*t,"Trial");assert(selected>=0);command(*t,"project_delete",selected);
 assert(t->projectSuccess&&t->activeProjectId()==active&&t->clipPlaying&&t->sequenceLive.tracks[0].trigs[0].enabled);assert(bytes(root+"/thru-active-project.txt")==pointer);
 assert(bytes(root+"/thru-state.json")==originalState&&bytes(root+"/thru-clips.bin")==originalBank);assert(std::filesystem::exists(root+"/.thru-deleted"));
 command(*t,"project_list");assert(entry(*t,"Trial")==-1&&entry(*t,"Working")>=0);
 command(*t,"project_recover_list");selected=entry(*t,"[TRASH] Trial");assert(selected>=0);command(*t,"project_history",selected);assert(t->projectListed>0);command(*t,"project_recover");assert(t->projectSuccess&&std::string(t->projectTitle.data())=="Trial recovered"&&t->activeProjectId()!=active);const auto recovered=t->activeProjectId();
 assert(bytes(root+"/thru-state.json")==originalState&&bytes(root+"/thru-clips.bin")==originalBank);
 // Named projects use the same reversible marker, without moving assets/history.
 command(*t,"project_list");selected=entry(*t,"Working");assert(selected>=0);const auto working=t->namedProjectDirectory(active),workingBank=bytes(working+"/thru-clips.bin");command(*t,"project_delete",selected);assert(t->projectSuccess&&t->activeProjectId()==recovered&&bytes(working+"/thru-clips.bin")==workingBank);
 command(*t,"project_list");assert(entry(*t,"Working")==-1);command(*t,"project_recover_list");selected=entry(*t,"[TRASH] Working");assert(selected>=0);command(*t,"project_history",selected);assert(t->projectListed>0);
 t->stopBackgroundWork();t->stopSampleWorker();assert(t->savePersistentState());t.reset();t=std::make_unique<ThruInstance>();assert(t->prepare(folder));t->stopBackgroundWork();t->stopSampleWorker();assert(t->activeProjectId()==recovered&&!t->projectLoadBlocked);
 // Deleted legacy data cannot silently return through a stale startup pointer.
 for(const char* leaf:{"thru-active-project.txt","thru-active-project.txt.bak"}){std::ofstream f(root+"/"+leaf);f<<"THRUPROJECT1 legacy\n";}
 t.reset();t=std::make_unique<ThruInstance>();assert(t->prepare(folder)&&t->projectLoadBlocked);t->stopBackgroundWork();t->stopSampleWorker();assert(!t->savePersistentState());assert(bytes(root+"/thru-state.json")==originalState&&bytes(root+"/thru-clips.bin")==originalBank);
 t.reset();std::filesystem::remove_all(root);testTrash();std::cout<<"Projects Delete: active refusal, live transport/clip preservation, cancel/I-O faults, legacy/named reversible markers, Open filtering, deleted recovery copies, restart/stale-pointer guards; "<<crashes<<" interrupted save boundaries retain valid metadata: PASS\n";
}
