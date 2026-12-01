// Browser Projects is an adapter to the same native project queue used by Move.
// Parsing and files stay on the ordinary worker; callbacks copy a bounded view.
struct ComposerProjectsRequest {
  std::array<char,24> op{};
  std::array<char,48> key{};
  std::array<char,kPersistencePathSize> value{};
  std::array<char,81> entry{};
  std::uint64_t project=0,revision=0,owner=0;
  int index=-1;
  bool listEntry=false,read=false;
};
struct ComposerProjectsView {
  std::array<std::array<char,81>,32> files{};
  std::array<std::array<char,64>,32> ids{};
  std::array<char,64> active{},history{};
  std::array<char,41> name{};
  std::array<char,96> message{};
  std::array<char,kPersistencePathSize> output{};
  std::uint64_t project=0,revision=0,owner=0,bytes=0,total=0,trashBytes=0;
  int job=0,action=0,page=0,count=0,listed=0;
  bool ok=false,reopen=false,blocked=false,snapshotError=false,purging=false;
};
std::atomic<int> composerProjectsJob{0}; // 1 request, 2 reply; 3 snapshot, 4 ready
std::atomic<bool> composerProjectsPacket{false};
ComposerProjectsRequest composerProjectsRequest;
ComposerProjectsView composerProjectsView;
std::array<char,128> composerProjectsError{};
ComposerJson composerProjectsSummary;
std::string composerProjectsPath,composerProjectsText;
std::uint64_t composerProjectsAt=0,composerProjectsVersion=0;
void captureComposerProjects() {
  auto& v=composerProjectsView;
  v.job=projectApplying?projectApplyingState:projectJob.load(std::memory_order_acquire);
  const bool ready=v.job==projectIdle;
  v.project=projectSerial;v.owner=composerPanelOwnerGeneration.load();
  v.revision=ready?projectListRevision:0;v.action=projectAction;
  v.name=projectTitle;v.blocked=projectLoadBlocked;v.reopen=projectImportInstalled.load();
  v.ok=ready&&projectSuccess;v.snapshotError=projectSnapshotFailed.load();v.purging=projectPurgeStarted.load();
  v.bytes=projectBytes.load();v.total=projectTotalBytes.load();v.trashBytes=ready?projectTrashBytes:0;
  v.page=ready?projectPage:0;v.count=ready?projectFileCount:0;v.listed=ready?projectListed:0;
  if(ready){v.files=projectFiles;v.ids=projectEntryIds;v.message=projectMessage;v.output=projectOutputPath;}
  else {v.files={};v.ids={};v.output={};std::snprintf(v.message.data(),v.message.size(),"%s",projectApplying?"OPENING PROJECT":"WORKING");}
  v.history=projectHistoryId;
  const char* leaf=std::strrchr(moduleDirectory.data(),'/');
  std::snprintf(v.active.data(),v.active.size(),"%s",std::strcmp(moduleDirectory.data(),moduleRootDirectory.data())==0?"legacy":leaf?leaf+1:"");
}
void serviceComposerProjects() {
  const int state=composerProjectsJob.load(std::memory_order_acquire);
  if(state!=1&&state!=3)return;
  if(state==1){
    const auto& q=composerProjectsRequest;composerProjectsError[0]=0;
    const auto fail=[&](const char* s){std::snprintf(composerProjectsError.data(),composerProjectsError.size(),"%.*s",int(composerProjectsError.size())-1,s);};
    if(q.owner!=composerPanelOwnerGeneration.load()||std::strcmp(composerPanelOwner.data(),composerClient.c_str())||composerLease.load()<composerClock())fail("Browser ownership changed; reconnect");
    else if(!q.read&&q.project!=projectSerial)fail("Project changed; refresh Projects and retry");
    else if(!q.read&&projectJob.load()!=projectIdle)fail("Wait for the current project operation");
    else if(q.listEntry&&(q.revision!=projectListRevision||q.index<0||q.index>=projectListed||std::strcmp(q.entry.data(),projectFiles[q.index].data())))fail("Project list changed; refresh and choose again");
    else if(!q.read){
      const std::string op=q.op.data();
      if(op=="rename"){
        const auto request="project\n"+namingContext()+"\n"+q.value.data()+"\n";
        setNamingParam("naming_apply",request.c_str());
        if(lastError[0])fail(lastError.data());
      }else if(op=="stop")setClipPlaying(false);
      else {
        setProjectParam(q.key.data(),q.value.data());
        if(projectJob.load()==projectIdle&&!projectSuccess)fail(projectMessage.data());
      }
    }
  }
  captureComposerProjects();
  composerProjectsJob.store(state==1?2:4,std::memory_order_release);
}
void publishComposerProjects() {
  const auto& v=composerProjectsView;
  auto entries=ComposerJson::array();
  for(int i=0;i<v.listed;++i)entries.push(composerObject({{"index",i},{"id",v.ids[i].data()},{"name",v.files[i].data()}}));
  auto doc=composerObject({{"v",1},{"project",std::to_string(v.project)},{"owner",std::to_string(v.owner)},
    {"active",v.active.data()},{"name",v.name[0]?v.name.data():"Untitled"},{"job",v.job},{"action",v.action},
    {"ok",v.ok},{"reopen",v.reopen},{"blocked",v.blocked},{"snapshotError",v.snapshotError},{"purging",v.purging},
    {"bytes",double(v.bytes)},{"total",double(v.total)},{"trashBytes",double(v.trashBytes)},
    {"page",v.page},{"count",v.count},{"revision",std::to_string(v.revision)},{"entries",std::move(entries)},
    {"history",v.history.data()},{"message",v.message.data()},{"output",v.output.data()}});
  const auto text=s3g_thru_json::stringify(doc);
  if(composerProjectsPath.empty())composerProjectsPath=composerRoot+"/projects-"+composerClient+".json";
  if(text!=composerProjectsText){s3g_thru_pack::atomicFile(composerProjectsPath,text);composerProjectsText=text;++composerProjectsVersion;}
  composerProjectsSummary=composerObject({{"path",composerProjectsPath},{"version",std::to_string(composerProjectsVersion)},
    {"project",std::to_string(v.project)},{"owner",std::to_string(v.owner)},{"name",v.name[0]?v.name.data():"Untitled"},
    {"active",v.active.data()},{"job",v.job},{"reopen",v.reopen},{"blocked",v.blocked}});
}
void composerPrepareProjects(const ComposerJson& q) {
  using namespace s3g_thru_pack;
  keys(q,"projects",{"op","project","revision","index","entry","page","name","upload"});
  ComposerProjectsRequest request;const auto op=q.at("op").string();
  const std::array<const char*,18> ops{"status","list","recover_list","trash_list","scan","history","history_page","open","new","save_as","rename","recover","delete","restore","purge","trash_info","export","import"};
  need(std::find(ops.begin(),ops.end(),op)!=ops.end()||op=="stop","projects","unknown project operation");
  std::snprintf(request.op.data(),request.op.size(),"%s",op.c_str());
  request.owner=composerPanelOwnerGeneration.load();request.read=op=="status";
  const auto number=[&](const char* key){const auto& text=q.at(key).string();need(!text.empty()&&text.size()<=19&&text.find_first_not_of("0123456789")==std::string::npos,"projects","invalid project version");return std::stoull(text);};
  if(!request.read)request.project=number("project");
  std::string value="0";
  std::snprintf(request.key.data(),request.key.size(),"project_%s",op.c_str());
  if(op=="list"||op=="recover_list"||op=="trash_list"||op=="scan"||op=="history_page")value=std::to_string(q.find("page")?composerSampleInteger(q,"page",0,127):0);
  if(op=="history"||op=="open"||op=="recover"||op=="delete"||op=="restore"||op=="purge"||op=="trash_info"||(op=="import"&&!q.find("upload"))){
    request.index=composerSampleInteger(q,"index",0,31);request.revision=number("revision");request.listEntry=true;
    const auto entry=q.at("entry").string();need(entry.size()<=80,"projects","invalid project selection");std::snprintf(request.entry.data(),request.entry.size(),"%s",entry.c_str());
    value=std::to_string(request.index);if(op=="delete"||op=="restore"||op=="purge"||op=="trash_info")value+=","+std::to_string(request.revision);
  }
  if(op=="new"||op=="save_as"||op=="rename"){
    value=q.at("name").string();need(s3g_thru_names::valid(value)&&!value.empty()&&value.find_first_not_of(' ')!=std::string::npos,"projects","Use 1–40 letters, numbers, spaces, hyphens or underscores");
  }
  if(op=="import"&&q.find("upload")){
    const auto leaf=q.at("upload").string(),name=q.at("name").string();
    need(leaf.size()>5&&leaf.substr(leaf.size()-5)==".thru"&&safeId(leaf.substr(0,leaf.size()-5)),"projects","invalid project upload");
    need(name.size()>5&&name.size()<=80&&name.substr(name.size()-5)==".thru"&&name.find('/')==std::string::npos&&name.find('\\')==std::string::npos,"projects","Choose a .thru project file");
    for(unsigned char c:name)need(c>=32&&c!=127,"projects","invalid project filename");
    const auto source=composerRoot+"/uploads/"+leaf;struct stat st{};
    need(::lstat(source.c_str(),&st)==0&&S_ISREG(st.st_mode)&&st.st_size>0&&st.st_size<=2ll*1024*1024*1024,"projects","invalid uploaded archive");
    std::array<char,kPersistencePathSize> root{};need(projectDirectory(root.data(),root.size())&&projectMakeDirectory(root.data()),"projects","cannot open project backup folder");
    value=composerStoreNamedFile(source,root.data(),name);std::snprintf(request.key.data(),request.key.size(),"project_import_path");
  }
  need(value.size()<request.value.size(),"projects","project request too long");std::snprintf(request.value.data(),request.value.size(),"%s",value.c_str());
  composerProjectsRequest=request;composerProjectsJob.store(1,std::memory_order_release);composerPhase.store(composerProjectsWaiting,std::memory_order_release);
}
bool processComposerProjectsWorker() {
  const int job=composerProjectsJob.load(std::memory_order_acquire);
  if(job==2||job==4){
    try{
      publishComposerProjects();
      if(job==2){const bool ok=!composerProjectsError[0];composerResult=composerProjectsPath;composerStatus(ok?"ready":"error",ok,ok?"Project request accepted":composerProjectsError.data(),true);composerCompleted[composerCompletedAt++%16]=composerClient+"-"+composerRequestId;}
      else if(projectLocked())composerStatus("busy",true,"Project operation in progress",false);
    }catch(const std::exception& e){if(job==2)composerStatus("error",false,e.what(),true);}
    composerProjectsJob.store(0,std::memory_order_release);
    if(job==2)composerPhase.store(composerIdle,std::memory_order_release);
    return true;
  }
  if(job==0&&composerPanelWatching.load()&&!composerRoot.empty()&&composerLease.load()>composerClock()&&composerClock()>=composerProjectsAt){
    composerProjectsAt=composerClock()+250;composerProjectsJob.store(3,std::memory_order_release);
  }
  return false;
}
