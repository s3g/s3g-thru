// Trash retains paths until explicitly purged. Every filesystem operation here
// runs on the ordinary project worker; the callback only submits requests.
static bool projectFlagExists(const std::string& path) {
    struct stat s{};return ::lstat(path.c_str(),&s)==0;
}
static bool projectTrashFlag(const std::string& path) {
    const auto temp=path+".tmp";auto* file=std::fopen(temp.c_str(),"wb");
    if(!file)return false;
    constexpr char body[]="THRUPROJECTTRASH1\n";
    const bool written=writeBytes(file,body,sizeof(body)-1);
    if(!s3g_thru_storage::closeFile(file,temp.c_str(),written)||
       !s3g_thru_storage::rename(temp.c_str(),path.c_str())){std::remove(temp.c_str());return false;}
    return s3g_thru_storage::syncParent(path.c_str());
}
static bool projectLegacyOwned(const std::string& leaf) {
    if(leaf=="captures"||leaf=="history")return true;
    for(const char* stem:{"thru-state.json","thru-clips.bin","thru-lane-1.wav","thru-lane-2.wav","thru-lane-3.wav","thru-lane-4.wav"})
        if(leaf==stem||leaf==std::string(stem)+".bak"||leaf==std::string(stem)+".tmp")return true;
    return false;
}
static bool projectTrashEntries(int fd,bool legacy,std::vector<std::string>& names) {
    const int copy=::dup(fd);if(copy<0)return false;auto* dir=::fdopendir(copy);
    if(!dir){::close(copy);return false;}
    bool ok=true;errno=0;
    while(auto* e=::readdir(dir)) {
        const std::string name=e->d_name;
        if(name=="."||name==".."||name==".thru-deleted"||name==".thru-purging")continue;
        if(!legacy||projectLegacyOwned(name))names.push_back(name);
        errno=0;
    }
    if(errno)ok=false;
    ::closedir(dir);return ok;
}
// Descriptor-relative traversal never follows a directory symlink, including
// one replaced between inspection and deletion. The legacy root is whitelisted.
static bool projectTrashTree(int parent,const std::string& name,bool remove,unsigned depth,
                             std::map<std::pair<dev_t,ino_t>,std::array<std::uint64_t,3>>& sizes) {
    if(depth>64)return false;
    struct stat st{};if(::fstatat(parent,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)!=0)return errno==ENOENT;
    if(!S_ISDIR(st.st_mode)) {
        auto& size=sizes[{st.st_dev,st.st_ino}];size[0]++;size[1]=std::uint64_t(st.st_nlink);size[2]=std::uint64_t(st.st_blocks)*512;
        return !remove||::unlinkat(parent,name.c_str(),0)==0;
    }
    const int fd=::openat(parent,name.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW);
    if(fd<0)return false;
    // Nested markers are ordinary files, not transaction markers for this root.
    auto* dir=::fdopendir(fd);if(!dir){::close(fd);return false;}bool ok=true;errno=0;
    while(auto* e=::readdir(dir)) {
        const std::string child=e->d_name;if(child=="."||child=="..")continue;
        if(!projectTrashTree(fd,child,remove,depth+1,sizes)){ok=false;break;}errno=0;
    }
    if(errno)ok=false;
    ::closedir(dir);
    return ok&&(!remove||::unlinkat(parent,name.c_str(),AT_REMOVEDIR)==0);
}
bool inspectTrashedProject() {
    const std::string id=projectChosenId.data(),directory=namedProjectDirectory(id);
    if(id==activeProjectId()){projectNote("OPEN ANOTHER PROJECT");return false;}
    if(directory.empty()||(id!="legacy"&&!projectRegularDirectory(std::string(moduleRootDirectory.data())+"/project-data"))||!projectRegularDirectory(directory)||!projectDeleted(directory)||projectFlagExists(directory+"/.thru-purged")){projectNote("TRASH ITEM NOT FOUND");return false;}
    const int fd=::open(directory.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW);if(fd<0)return false;
    std::vector<std::string> names;bool ok=projectTrashEntries(fd,id=="legacy",names);
    std::map<std::pair<dev_t,ino_t>,std::array<std::uint64_t,3>> sizes;
    for(const auto& name:names)if(ok)ok=!projectCancel.load()&&projectTrashTree(fd,name,false,0,sizes);
    ::close(fd);projectTrashBytes=0;
    // Count each inode once, and only if all its links occur inside this item.
    // Shared hard links are retained by the other project or library.
    for(const auto& size:sizes)if(size.second[0]>=size.second[1])projectTrashBytes+=size.second[2];
    projectNote(ok?"TRASH ITEM READY":"CANNOT READ TRASH");return ok;
}
bool restoreTrashedProject() {
    const std::string id=projectChosenId.data(),directory=namedProjectDirectory(id);
    if(id==activeProjectId()){projectNote("OPEN ANOTHER PROJECT");return false;}
    if(directory.empty()||(id!="legacy"&&!projectRegularDirectory(std::string(moduleRootDirectory.data())+"/project-data"))||!projectRegularDirectory(directory)||!projectDeleted(directory)){projectNote("TRASH ITEM NOT FOUND");return false;}
    if(projectFlagExists(directory+"/.thru-purging")||projectFlagExists(directory+"/.thru-purged")){projectNote("DELETE INCOMPLETE");return false;}
    if(projectCancel.load())return false;
    const auto marker=directory+"/.thru-deleted";
    if(::unlink(marker.c_str())!=0){projectNote("RESTORE FAILED");return false;}
    if(!s3g_thru_storage::syncParent(marker.c_str())){projectTrashFlag(marker);projectNote("RESTORE FAILED");return false;}
    projectNote("RESTORED TO OPEN");return true;
}
static std::string projectCanonicalPath(const std::string& path) {
    char* resolved=::realpath(path.c_str(),nullptr);if(!resolved)return path;
    const std::string result=resolved;std::free(resolved);return result;
}
// Check primary, backup and all retained history banks, not just the latest
// readable generation. A different project's damaged metadata blocks deletion.
bool projectTrashReferencesClear(const std::string& target,bool legacy) {
    const auto canonical=projectCanonicalPath(target);
    auto inTarget=[&](const std::string& path) {
        const auto real=projectCanonicalPath(path);
        if(real.size()<=canonical.size()||real.compare(0,canonical.size()+1,canonical+"/"))return false;
        if(!legacy)return true;
        const auto leaf=real.substr(canonical.size()+1);return projectLegacyOwned(leaf.substr(0,leaf.find('/')));
    };
    std::vector<std::string> directories{std::string(moduleRootDirectory.data())};
    const auto base=std::string(moduleRootDirectory.data())+"/project-data";
    auto* dir=::opendir(base.c_str());
    if(dir){while(auto* e=::readdir(dir))if(projectIdValid(e->d_name)&&projectRegularDirectory(base+"/"+e->d_name))directories.push_back(base+"/"+e->d_name);::closedir(dir);}
    else if(errno!=ENOENT){projectNote("CHECK PROJECT FILES");return false;}
    auto reader=std::make_unique<ThruInstance>();reader->projectValidationOnly=true;
    auto image=std::make_unique<PersistenceSnapshot>();
    for(std::size_t i=0;i<directories.size();++i) {
        const auto directory=directories[i];if(directory==target)continue;
        if(projectCancel.load())return false;
        if(directory.find("/history/")==std::string::npos) {
            const auto history=directory+"/history";
            auto* versions=::opendir(history.c_str());
            if(versions){while(auto* e=::readdir(versions))if(historyIdValid(e->d_name)&&projectRegularDirectory(history+"/"+e->d_name))directories.push_back(history+"/"+e->d_name);::closedir(versions);}
            else if(errno!=ENOENT){projectNote("CHECK PROJECT FILES");return false;}
        }
        bool hasBank=false;
        for(const char* suffix:{"", ".bak"}) {
            const auto bank=directory+"/thru-clips.bin"+suffix;
            struct stat st{};if(::lstat(bank.c_str(),&st)!=0){if(errno==ENOENT)continue;projectNote("CHECK PROJECT FILES");return false;}
            hasBank=true;
            if(!reader->readClipFileFromPath(bank.c_str(),kAnyPersistenceGeneration,image.get())){projectNote("CHECK PROJECT FILES");return false;}
            if(!projectPaths(*image,[&](auto& path,LaneSourceKind* kind,int lane) {
                std::string source=path.data();
                if(source.empty()&&kind&&*kind!=LaneSourceKind::empty&&lane>=0)source=directory+"/thru-lane-"+std::to_string(lane+1)+".wav";
                if(projectAssetName(source))source=directory+"/captures/"+source.substr(7);
                return source.empty()||!inTarget(source);
            })){projectNote("AUDIO USED ELSEWHERE");return false;}
        }
        if(!hasBank&&projectFlagExists(directory+"/thru-state.json")){projectNote("CHECK PROJECT FILES");return false;}
    }
    return true;
}
bool purgeTrashedProject() {
    const std::string id=projectChosenId.data(),directory=namedProjectDirectory(id);
    if(id==activeProjectId()){projectNote("OPEN ANOTHER PROJECT");return false;}
    if(directory.empty()||(id!="legacy"&&!projectRegularDirectory(std::string(moduleRootDirectory.data())+"/project-data"))||!projectRegularDirectory(directory)||!projectDeleted(directory)||projectFlagExists(directory+"/.thru-purged")){projectNote("TRASH ITEM NOT FOUND");return false;}
    if(!projectTrashReferencesClear(directory,id=="legacy")||projectCancel.load())return false;
    const int fd=::open(directory.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW);if(fd<0)return false;
    std::vector<std::string> names;bool ok=projectTrashEntries(fd,id=="legacy",names);
    if(!ok||projectCancel.load()){::close(fd);return false;}
    // Durable intent precedes the first removal. Interrupted items stay in Trash
    // for deletion retry; Restore cannot expose partially removed data.
    if(!projectTrashFlag(directory+"/.thru-purging")){::close(fd);projectNote("DELETE SAVE FAILED");return false;}
    projectPurgeStarted.store(true,std::memory_order_release);
    std::map<std::pair<dev_t,ino_t>,std::array<std::uint64_t,3>> ignored;
    projectTotalBytes.store(names.size());
    for(const auto& name:names) {
        if(!projectTrashTree(fd,name,true,0,ignored)){ok=false;break;}
        projectBytes.fetch_add(1);
    }
    if(ok&&id=="legacy")ok=projectTrashFlag(directory+"/.thru-purged");
    if(ok)ok=::unlinkat(fd,".thru-deleted",0)==0||errno==ENOENT;
    if(ok&&id!="legacy")ok=::unlinkat(fd,".thru-purging",0)==0||errno==ENOENT;
    ::close(fd);
    if(ok&&id!="legacy")ok=::rmdir(directory.c_str())==0;
    if(ok)ok=s3g_thru_storage::syncParent((directory+(id=="legacy"?"/.thru-purged":"")).c_str());
    if(!ok&&id!="legacy"&&projectRegularDirectory(directory))projectTrashFlag(directory+"/.thru-purging");
    projectNote(ok?"PERMANENTLY DELETED":"DELETE INCOMPLETE");return ok;
}
