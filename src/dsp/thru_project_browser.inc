// Named projects and immutable recovery checkpoints. Filesystem work is worker-only.
bool projectLoadBlocked = false, projectStartupPointerPresent = false,
     projectSnapshotWriting = false, projectValidationOnly = false;
std::atomic<bool> projectSnapshotFailed{false};
std::array<std::array<char, 64>, 32> projectEntryIds{};
std::array<char, 64> projectChosenId{}, projectHistoryId{};
s3g_thru_names::Name projectRequestedName{};
s3g_thru_names::Name projectScanTitle{};
std::array<char, 64> projectScanId{};
bool projectScanUseTitle = false;
std::atomic<bool> projectPurgeStarted{false};
std::uint64_t projectTrashBytes = 0;
std::unique_ptr<PersistenceSnapshot> projectNext;
std::atomic<bool> projectReleaseNext{false};
std::size_t projectApplyOffset = 0;
std::atomic<bool> projectApplying{false};
std::uint64_t projectSerial = 0, projectListRevision = 0, projectSnapshotLastTime = 0, projectSnapshotLastGeneration = 0;
static bool projectRegularDirectory(const std::string &path) {
    struct stat s {};
    return ::lstat(path.c_str(), &s) == 0 && S_ISDIR(s.st_mode);
}
std::string namedProjectDirectory(const std::string &id) const {
    if (id == "legacy")
        return moduleRootDirectory.data();
    if (!projectIdValid(id.c_str()))
        return {};
    return std::string(moduleRootDirectory.data()) + "/project-data/" + id;
}
std::string activeProjectId() const {
    const std::string directory = moduleDirectory.data(), root = moduleRootDirectory.data();
    if (directory == root)
        return "legacy";
    const auto slash = directory.rfind('/');
    return slash == std::string::npos ? "legacy" : directory.substr(slash + 1);
}
static bool historyIdValid(const std::string &id) {
    return id.size() == 35 && id.compare(0, 2, "s-") == 0 && id[18] == '-' &&
           id.substr(2, 16).find_first_not_of("0123456789abcdef") == std::string::npos &&
           id.substr(19).find_first_not_of("0123456789abcdef") == std::string::npos;
}
static bool projectDeleted(const std::string& directory) {
    struct stat s{};
    return ::lstat((directory+"/.thru-deleted").c_str(),&s)==0 ||
           ::lstat((directory+"/.thru-purging").c_str(),&s)==0 ||
           ::lstat((directory+"/.thru-purged").c_str(),&s)==0;
}
// Remove an inactive project from Open without touching audio or history.
// Recover reads its existing checkpoints and opens a separate recovered copy.
bool deleteNamedProject() {
    const std::string id=projectChosenId.data(),directory=namedProjectDirectory(id);
    if(id==activeProjectId()){projectNote("OPEN ANOTHER PROJECT");return false;}
    if(directory.empty()||!projectRegularDirectory(directory)){projectNote("PROJECT NOT FOUND");return false;}
    if(projectDeleted(directory)){projectNote("ALREADY IN TRASH");return true;}
    const auto marker=directory+"/.thru-deleted",temporary=marker+".tmp";
    auto* f=std::fopen(temporary.c_str(),"wb");
    if(!f){projectNote("TRASH SAVE FAILED");return false;}
    constexpr char body[]="THRUPROJECTDELETED1\n";
    const bool written=writeBytes(f,body,sizeof(body)-1);
    const bool closed=s3g_thru_storage::closeFile(f,temporary.c_str(),written);
    if(!closed||projectCancel.load()){std::remove(temporary.c_str());projectNote(projectCancel.load()?"TRASH CANCELLED":"TRASH SAVE FAILED");return false;}
    if(!s3g_thru_storage::rename(temporary.c_str(),marker.c_str())){std::remove(temporary.c_str());projectNote("TRASH SAVE FAILED");return false;}
    if(!s3g_thru_storage::syncParent(marker.c_str())){
        std::remove(marker.c_str());s3g_thru_storage::syncParent(marker.c_str());projectNote("TRASH SAVE FAILED");return false;
    }
    projectNote("MOVED TO TRASH");return true;
}
// Parse into a detached image and a throwaway numeric-state owner. No live state is changed.
bool validateNamedProject(const std::string &directory, PersistenceSnapshot &out,
                          bool sources = true, bool backups = true) {
    struct Pair {
        std::uint64_t generation;
        std::string state, clips;
    };
    std::vector<Pair> pairs;
    for (const char *a : {"", ".bak"})
        for (const char *b : {"", ".bak"}) {
            if (!backups && (*a || *b))
                continue;
            const auto state = directory + "/thru-state.json" + a,
                       clips = directory + "/thru-clips.bin" + b;
            std::uint64_t sg = 0, cg = 0;
            if (stateFileGeneration(state.c_str(), sg) && clipFileGeneration(clips.c_str(), cg) &&
                sg == cg)
                pairs.push_back({sg, state, clips});
        }
    out.observedGeneration = 0;
    for (const auto &pair : pairs)
        out.observedGeneration = std::max(out.observedGeneration, pair.generation);
    if (backups && pairs.size() > 1 && pairs.front().state == directory + "/thru-state.json" &&
        pairs.front().clips == directory + "/thru-clips.bin" &&
        std::any_of(pairs.begin(), pairs.end(),
                    [&](const Pair &p) { return p.generation > pairs.front().generation; }) &&
        preferRelocatedProjectPrimary(directory)) {
        const auto primary = pairs.front();
        pairs.clear();
        pairs.push_back(primary);
    }
    std::sort(pairs.begin(), pairs.end(),
              [](const Pair &a, const Pair &b) { return a.generation > b.generation; });
    for (const auto &pair : pairs) {
        auto validator = std::make_unique<ThruInstance>();
        if (!validator->voices.allocate())
            return false;
        validator->initializeSplitState();
        validator->projectValidationOnly = true;
        if (!readStateTextFromPath(pair.state.c_str(), out.json))
            continue;
        try {
            if (!s3g_thru_json::parse(out.json.data()).isObject())
                continue;
        } catch (...) {
            continue;
        }
        // Legacy bank migrations inherit newly introduced fields from their matching JSON.
        // Restore only the detached validator before decoding, never the running project.
        if (!validator->restoreState(out.json.data()) ||
            !validator->readClipFileFromPath(pair.clips.c_str(), pair.generation, &out) ||
            !s3g_thru_names::read(out.json.data(), out.clips, out.banks, out.state.projectTitle))
            continue;
        if (sources) {
            std::set<std::string> checked;
            const bool linked = projectPaths(out, [&](auto &path, LaneSourceKind *kind, int lane) {
                if (!path[0] && kind && *kind != LaneSourceKind::empty && lane >= 0) {
                    const auto fallback =
                        directory + "/thru-lane-" + std::to_string(lane + 1) + ".wav";
                    if (projectWavValid(fallback))
                        std::snprintf(path.data(), path.size(), "%s", fallback.c_str());
                }
                if (!path[0])
                    return true;
                std::string source = path.data();
                if (projectAssetName(source)) {
                    source = directory + "/captures/" + source.substr(7);
                    if (source.size() >= path.size())
                        return false;
                    std::strcpy(path.data(), source.c_str());
                    if (kind)
                        *kind = LaneSourceKind::capture;
                }
                return !checked.insert(source).second || projectWavValid(source);
            });
            if (!linked)
                continue;
        }
        out.state.capture(*validator);
        s3g_thru_names::read(out.json.data(), out.clips, out.banks, out.state.projectTitle);
        std::snprintf(out.directory.data(), out.directory.size(), "%s", directory.c_str());
        return true;
    }
    return false;
}
static bool projectCopyAsset(const std::string &from, const std::string &to) {
    // Hard links retain immutable audio without duplicating its storage. Copy if the source is on
    // another filesystem.
    if (s3g_thru_storage::link(from.c_str(), to.c_str()))
        return s3g_thru_storage::syncParent(to.c_str());
    if (errno != EXDEV)
        return false;
    auto *in = std::fopen(from.c_str(), "rb");
    auto *out = std::fopen(to.c_str(), "wb");
    bool ok = in && out;
    std::array<char, 65536> buffer{};
    if (in && out)
        while (ok) {
            const auto n = std::fread(buffer.data(), 1, buffer.size(), in);
            if (n && !writeBytes(out, buffer.data(), n)) {
                ok = false;
                break;
            }
            if (n < buffer.size()) {
                ok = !std::ferror(in);
                break;
            }
        }
    if (in)
        std::fclose(in);
    if (out)
        ok = s3g_thru_storage::closeFile(out, to.c_str(), ok) && ok;
    return ok;
}
bool retainProjectAssets(PersistenceSnapshot &snapshot, const std::string &stage,
                         const std::string &final) {
    if (!projectMakeDirectory((stage + "/captures").c_str()))
        return false;
    std::map<std::string, std::string> assets;
    return projectPaths(snapshot, [&](auto &path, LaneSourceKind *kind, int) {
        if (!path[0])
            return true;
        const std::string source = path.data();
        auto it = assets.find(source);
        if (it == assets.end()) {
            if (!projectWavValid(source))
                return false;
            char name[32];
            std::snprintf(name, sizeof(name), "a%06zu.wav", assets.size());
            if (!projectCopyAsset(source, stage + "/captures/" + name))
                return false;
            it = assets.emplace(source, name).first;
        }
        const auto target = final + "/captures/" + it->second;
        if (target.size() >= path.size())
            return false;
        std::strcpy(path.data(), target.c_str());
        if (kind)
            *kind = LaneSourceKind::capture;
        return true;
    });
}
bool snapshotProject(const std::string &directory, bool force = false) {
    if (projectSnapshotWriting || directory.empty() ||
        directory.find("/history/") != std::string::npos)
        return true;
    const auto slash = directory.rfind('/');
    if (slash != std::string::npos && directory[slash + 1] == '.')
        return true;
    const auto now = static_cast<std::uint64_t>(std::time(nullptr));
    if (!force && directory == moduleDirectory.data() && projectSnapshotLastGeneration &&
        now < projectSnapshotLastTime + 300)
        return true;
    auto image = std::make_unique<PersistenceSnapshot>();
    if (!validateNamedProject(directory, *image, true))
        return false;
    if (directory == moduleDirectory.data() && projectSnapshotLastGeneration == image->generation)
        return true;
    const auto history = directory + "/history";
    if (!projectMakeDirectory(history.c_str()))
        return false;
    char name[64];
    std::snprintf(name, sizeof(name), "s-%016llx-%016llx", static_cast<unsigned long long>(now),
                  static_cast<unsigned long long>(image->generation));
    const std::string final = history + "/" + name;
    if (projectRegularDirectory(final))
        return true;
    std::array<char, kPersistencePathSize> temp{};
    if (std::snprintf(temp.data(), temp.size(), "%s/.snapshot-XXXXXX", history.c_str()) >=
            int(temp.size()) ||
        !mkdtemp(temp.data()))
        return false;
    struct Cleanup {
        std::string p;
        ~Cleanup() {
            if (!p.empty())
                ThruInstance::projectRemoveTree(p);
        }
    } clean{temp.data()};
    if (!retainProjectAssets(*image, temp.data(), final))
        return false;
    std::snprintf(image->directory.data(), image->directory.size(), "%s", temp.data());
    projectSnapshotWriting = true;
    struct ResetSnapshotFlag {
        bool &value;
        ~ResetSnapshotFlag() { value = false; }
    } resetSnapshotFlag{projectSnapshotWriting};
    const bool saved = writeMetadataFiles(image.get());
    projectSnapshotWriting = false;
    if (!saved)
        return false;
    if (!s3g_thru_storage::rename(temp.data(), final.c_str()) ||
        !s3g_thru_storage::syncParent(final.c_str()))
        return false;
    clean.p.clear();
    // Keep twelve completed checkpoints; never prune until the new one is durable.
    std::vector<std::string> names;
    auto *dir = opendir(history.c_str());
    if (dir) {
        while (auto *e = readdir(dir))
            if (historyIdValid(e->d_name) && projectRegularDirectory(history + "/" + e->d_name))
                names.emplace_back(e->d_name);
        closedir(dir);
    }
    std::sort(names.begin(), names.end());
    while (names.size() > 12) {
        projectRemoveTree(history + "/" + names.front());
        names.erase(names.begin());
    }
    if (directory == moduleDirectory.data()) {
        projectSnapshotLastTime = now;
        projectSnapshotLastGeneration = image->generation;
    }
    return true;
}
void autoSnapshotProject(const PersistenceSnapshot *image) {
    if (projectSnapshotWriting || projectLoadBlocked)
        return;
    const std::string directory =
        image && image->directory[0] ? image->directory.data() : moduleDirectory.data();
    if (directory != moduleDirectory.data())
        return;
    try {
        projectSnapshotFailed.store(!snapshotProject(directory), std::memory_order_release);
    } catch (...) {
        projectSnapshotWriting = false;
        projectSnapshotFailed.store(true, std::memory_order_release);
    }
}
std::string savedProjectTitle(const std::string &directory) {
    auto json = std::make_unique<std::array<char, kStateTextSize>>();
    const auto read = [&](const std::string &file) -> std::string {
        std::uint64_t generation = 0;
        if (!stateFileGeneration(file.c_str(), generation) ||
            !readStateTextFromPath(file.c_str(), *json))
            return {};
        try {
            if (!s3g_thru_json::parse(json->data()).isObject())
                return {};
        } catch (...) {
            return {};
        }
        const auto names = s3g_thru_names::blob(json->data());
        if (names == "!")
            return {};
        const auto at = names.find("P:");
        if (at == 0 || (at != std::string::npos && names[at - 1] == '|')) {
            const auto end = names.find('|', at);
            const auto title =
                names.substr(at + 2, (end == std::string::npos ? names.size() : end) - at - 2);
            if (!title.empty() && s3g_thru_names::valid(title))
                return title;
        }
        return "Untitled";
    };
    for (const char *suffix : {"", ".bak"}) {
        const auto title = read(directory + "/thru-state.json" + suffix);
        if (!title.empty())
            return title;
    }
    const auto history = directory + "/history";
    std::vector<std::string> versions;
    auto *dir = opendir(history.c_str());
    if (dir) {
        while (auto *e = readdir(dir))
            if (historyIdValid(e->d_name))
                versions.emplace_back(e->d_name);
        closedir(dir);
    }
    std::sort(versions.rbegin(), versions.rend());
    for (const auto &version : versions) {
        const auto title = read(history + "/" + version + "/thru-state.json");
        if (!title.empty())
            return title;
    }
    return "Untitled";
}
bool scanNamedProjects(bool history) {
    struct Entry {
        std::string id, name;
    };
    std::vector<Entry> entries;
    if (history) {
        const auto base = namedProjectDirectory(projectHistoryId.data()) + "/history";
        auto *dir = opendir(base.c_str());
        if (dir) {
            while (auto *e = readdir(dir))
                if (historyIdValid(e->d_name) && projectRegularDirectory(base + "/" + e->d_name)) {
                    const auto stamp =
                        static_cast<std::time_t>(std::strtoull(e->d_name + 2, nullptr, 16));
                    std::tm utc{};
                    gmtime_r(&stamp, &utc);
                    char label[64];
                    std::strftime(label, sizeof(label), "%Y-%m-%d %H:%M:%S", &utc);
                    entries.push_back({e->d_name, label});
                }
            closedir(dir);
        }
        std::sort(entries.begin(), entries.end(),
                  [](const Entry &a, const Entry &b) { return a.id > b.id; });
    } else {
        std::vector<std::string> ids;
        struct stat st {};
        if (::lstat((std::string(moduleRootDirectory.data()) + "/.thru-purged").c_str(), &st) != 0 &&
            (::lstat((std::string(moduleRootDirectory.data()) + "/thru-state.json").c_str(), &st) == 0 ||
             projectDeleted(moduleRootDirectory.data())))
            ids.push_back("legacy");
        const auto base = std::string(moduleRootDirectory.data()) + "/project-data";
        auto *dir = opendir(base.c_str());
        if (dir) {
            while (auto *e = readdir(dir))
                if (projectIdValid(e->d_name) && projectRegularDirectory(base + "/" + e->d_name) &&
                    (projectDeleted(base+"/"+e->d_name) || ::lstat((base+"/"+e->d_name+"/thru-state.json").c_str(), &st)==0 || ::lstat((base+"/"+e->d_name+"/thru-clips.bin").c_str(), &st)==0) && ids.size() < 4096)
                    ids.emplace_back(e->d_name);
            closedir(dir);
        }
        for (const auto &id : ids) {
            const auto directory = namedProjectDirectory(id);
            const bool deleted=projectDeleted(directory);
            if(projectAction==12 ? !deleted : deleted&&projectAction!=11)continue;
            const auto title =
                projectScanUseTitle && id == projectScanId.data()
                    ? std::string(projectScanTitle[0] ? projectScanTitle.data() : "Untitled")
                    : savedProjectTitle(directory);
            entries.push_back({id, deleted&&projectAction==11?"[TRASH] "+title:title});
        }
        std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
            return a.name == b.name ? a.id < b.id : a.name < b.name;
        });
    }
    projectFileCount = int(entries.size());
    projectPage = clampValue(projectPage, 0, std::max(0, (projectFileCount - 1) / 32));
    projectListed = 0;
    for (int i = projectPage * 32; i < projectFileCount && projectListed < 32; ++i) {
        const auto &e = entries[i];
        std::snprintf(projectFiles[projectListed].data(), 81, "%s", e.name.c_str());
        std::snprintf(projectEntryIds[projectListed++].data(), 64, "%s", e.id.c_str());
    }
    projectTrashBytes=0;
    ++projectListRevision;
    projectNote(history ? "RECOVERY VERSIONS" : projectAction==12 ? "TRASH READY" : "PROJECTS READY");
    return true;
}
bool publishNamedPointer(const std::string &id) {
    const std::string root = moduleRootDirectory.data(), path = root + "/thru-active-project.txt",
                      temp = path + ".tmp";
    std::array<char, 96> old{};
    auto *in = std::fopen(path.c_str(), "rb");
    const auto count = in ? std::fread(old.data(), 1, old.size() - 1, in) : 0;
    if (in)
        std::fclose(in);
    auto *out = std::fopen(temp.c_str(), "wb");
    if (!out)
        return false;
    const std::string body = "THRUPROJECT1 " + id + "\n";
    const bool written = writeBytes(out, body.data(), body.size());
    if (!s3g_thru_storage::closeFile(out, temp.c_str(), written))
        return false;
    if (replaceFileWithBackup(temp.c_str(), path.c_str()))
        return true;
    // A failed post-rename flush is still a failure. Restore the old pointer before reporting it.
    auto *rollback = std::fopen(temp.c_str(), "wb");
    if (rollback) {
        const bool ok = writeBytes(rollback, old.data(), count);
        if (s3g_thru_storage::closeFile(rollback, temp.c_str(), ok)) {
            if (count)
                s3g_thru_storage::rename(temp.c_str(), path.c_str());
            else {
                std::remove(path.c_str());
                std::remove(temp.c_str());
            }
            s3g_thru_storage::syncParent(path.c_str());
        }
    }
    return false;
}
bool processNamedProject() {
    if (!projectLoadBlocked && !snapshotProject(moduleDirectory.data(), true)) {
        projectNote("SNAPSHOT FAILED");
        return false;
    }
    const bool fresh = projectAction == 7, copy = projectAction == 8, recover = projectAction == 9;
    auto candidate = std::make_unique<PersistenceSnapshot>();
    std::string directory, id = projectChosenId.data();
    if (fresh) {
        auto factory = std::make_unique<ThruInstance>();
        if (!factory->voices.allocate())
            return false;
        factory->initializeSplitState();
        factory->captureActiveClip(true);
        candidate->clips = factory->clipSlots;
        candidate->banks = factory->chainBanks;
        candidate->state.capture(*factory);
        candidate->state.serializeState(candidate->json.data(), candidate->json.size(),
                                        projectGeneration);
        candidate->generation = projectGeneration;
    } else {
        directory = copy ? moduleDirectory.data()
                         : recover
                               ? namedProjectDirectory(projectHistoryId.data()) + "/history/" + id
                               : namedProjectDirectory(id);
        if(!copy&&!recover&&projectDeleted(directory)){projectNote("USE RECOVER FOR DELETED");return false;}
        if (directory.empty() || !validateNamedProject(directory, *candidate, true)) {
            projectNote("INVALID PROJECT KEPT");
            return false;
        }
    }
    if (fresh || copy || recover) {
        const auto root = std::string(moduleRootDirectory.data()) + "/project-data";
        if (!projectMakeDirectory(root.c_str()))
            return false;
        std::array<char, kPersistencePathSize> stage{};
        if (std::snprintf(stage.data(), stage.size(), "%s/.new-XXXXXX", root.c_str()) >=
                int(stage.size()) ||
            !mkdtemp(stage.data()))
            return false;
        struct Cleanup {
            std::string p;
            ~Cleanup() {
                if (!p.empty())
                    ThruInstance::projectRemoveTree(p);
            }
        } clean{stage.data()};
        timespec now{};
        clock_gettime(CLOCK_REALTIME, &now);
        char generated[64];
        std::snprintf(generated, sizeof(generated), "p-%llx-%lx",
                      static_cast<unsigned long long>(now.tv_sec),
                      static_cast<unsigned long>(now.tv_nsec));
        id = generated;
        directory = root + "/" + id;
        if (!fresh && !retainProjectAssets(*candidate, stage.data(), directory))
            return false;
        if (fresh && !projectMakeDirectory((std::string(stage.data()) + "/captures").c_str()))
            return false;
        if (recover) {
            std::string title =
                candidate->state.projectTitle[0] ? candidate->state.projectTitle.data() : "Project";
            s3g_thru_names::assign(candidate->state.projectTitle,
                                   title.substr(0, 30) + " recovered");
        } else
            candidate->state.projectTitle = projectRequestedName;
        if (candidate->generation == ~std::uint64_t{0} ||
            candidate->observedGeneration == ~std::uint64_t{0}) {
            projectNote("PROJECT SAVE LIMIT");
            return false;
        }
        candidate->generation = std::max(
            {projectGeneration, candidate->generation + 1, candidate->observedGeneration + 1});
        if (!projectJsonNumber(candidate->json, "generation", 0,
                               std::to_string(candidate->generation).c_str()))
            return false;
        std::snprintf(candidate->directory.data(), candidate->directory.size(), "%s", stage.data());
        if (!writeMetadataFiles(candidate.get()) || projectCancel.load())
            return false;
        if (!s3g_thru_storage::rename(stage.data(), directory.c_str()) ||
            !s3g_thru_storage::syncParent(directory.c_str()))
            return false;
        clean.p.clear();
        if (!validateNamedProject(directory, *candidate, true, false)) {
            projectNote("NEW PROJECT INVALID");
            return false;
        }
        if (!snapshotProject(directory, true)) {
            projectNote("SNAPSHOT FAILED");
            return false;
        }
    }
    if (projectCancel.load()) {
        projectNote("PROJECT CANCELLED");
        return false;
    }
    if (!publishNamedPointer(id)) {
        projectNote("OPEN FAILED KEPT SET");
        return false;
    }
    projectNext = std::move(candidate);
    projectNote(recover
                    ? "PROJECT RECOVERED"
                    : fresh ? "NEW PROJECT READY" : copy ? "PROJECT COPY READY" : "PROJECT OPENED");
    return true;
}
void applyProjectGlobals(const PersistentStateSnapshot &s) {
    controls = s.controls;
    outputGain = s.outputGain;
    recordGain = s.recordGain;
    polyphonyCompensation = s.polyphonyCompensation;
    previewLevel = s.previewLevel;
    previewRoute = s.previewRoute;
    clipRecordMode = s.clipRecordMode;
    recordSource = s.recordSource;
    selectedLane = s.selectedLane;
    patternFadeMs = s.patternFadeMs;
    patternFadeLowMs = s.patternFadeLowMs;
    patternFadeHighMs = s.patternFadeHighMs;
    patternCurve = s.patternCurve;
    patternTimingMode = s.patternTimingMode;
    patternLookahead = s.patternLookahead;
    lastNonSingleMode = s.returnMode;
    fadeLookahead.setEnabled(patternLookahead != 0, true);
    projectTitle = s.projectTitle;
    nextCaptureId = std::max(nextCaptureId, s.nextCaptureId);
    chainEnabled = false;
}
std::size_t projectApplySize() const {
    return sizeof(clipSlots) + sizeof(chainBanks) +
           (effectDelayCapacity + rotaryDelayCapacity + tapeDelayCapacity) * 2 * sizeof(float);
}
bool serviceProjectApply() {
    if (!projectApplying)
        return false;
    const auto total = projectApplySize();
    // Bounded installation while transport is stopped. Also clear outgoing audio histories.
    const std::array<char *, 5> targets{reinterpret_cast<char *>(clipSlots.data()),
                                        reinterpret_cast<char *>(chainBanks.data()),
                                        reinterpret_cast<char *>(effectDelayBuffer.get()),
                                        reinterpret_cast<char *>(rotaryDelayBuffer.get()),
                                        reinterpret_cast<char *>(tapeDelayBuffer.get())};
    const std::array<std::size_t, 5> lengths{
        sizeof(clipSlots), sizeof(chainBanks), effectDelayCapacity * 2 * sizeof(float),
        rotaryDelayCapacity * 2 * sizeof(float), tapeDelayCapacity * 2 * sizeof(float)};
    auto offset = projectApplyOffset;
    std::size_t section = 0;
    while (section + 1 < lengths.size() && offset >= lengths[section]) {
        offset -= lengths[section++];
    }
    const auto count = std::min<std::size_t>(131072, lengths[section] - offset);
    if (section < 2) {
        const auto *src = section == 0 ? reinterpret_cast<const char *>(projectNext->clips.data())
                                       : reinterpret_cast<const char *>(projectNext->banks.data());
        std::memcpy(targets[section] + offset, src + offset, count);
    } else if (count)
        std::memset(targets[section] + offset, 0, count);
    projectApplyOffset += count;
    if (projectApplyOffset == total) {
        auto &p = *projectNext;
        std::snprintf(moduleDirectory.data(), moduleDirectory.size(), "%s", p.directory.data());
        projectDataSelected = activeProjectId() != "legacy";
        projectLoadBlocked = false;
        projectStartupPointerPresent = true;
        projectPreferRelocatedPrimary = false;
        applyProjectGlobals(p.state);
        tempoBpm = p.tempo;
        tempoSwing = p.swing;
        launchQuantize = p.quantize;
        grainVoiceLimit = p.grainLimit;
        chainBankIndex = p.chainBank;
        chainPlayBank = p.chainPlayBank;
        chainPosition = p.chainPosition;
        chainEditSlot = p.chainEdit;
        persistenceGeneration = p.generation;
        observePersistenceGeneration(std::max(p.generation, p.observedGeneration));
        projectSnapshotLastTime = projectSnapshotLastGeneration = 0;
        for (auto &voice : voices) {
            releaseBankVoice(voice);
            voice.active = voice.held = voice.clipOwned = voice.stealPending = false;
            voice.envelope = 0;
            voice.envelopeStage = AmpEnvelopeStage::idle;
            voice.note = voice.sourcePad = voice.clipNoteIndex = -1;
            voice.sequence = {};
        }
        for (auto &roll : rolls) {
            roll.active = roll.held = false;
            roll.target = 0;
        }
        rollHistoryFrames = rollHistoryWrite = 0;
        splitRollFrames.fill(0);
        splitRollWrite.fill(0);
        synthPreviewWanted = false;
        synthPreviewGain = 0;
        synthOpened = false;
        synthWantsRender=false;synthLoadPath[0]=0;composerProcessWatching.store(false);
        if(synthWorker&&synthWorker->request.op!=s3g_thru_synth::Worker::save)synthWorker->cancel.store(true);
        reverb.reset();
        layersRack.reset();
        effectDrive.reset();
        effectLoFi.prepare(sampleRate);
        effectToneState = {};
        rotaryCrossoverState = 0;
        tapeBandwidthState = {};
        tapeHeadState = {};
        sourceTransitionRemaining = previewTransitionRemaining = 0;
        lastVoiceMixSample = {};
        engine.clear();
        currentLaneSourcePaths = {};
        currentLaneSourceKinds.fill(LaneSourceKind::empty);
        waveMinimum = {};
        waveMaximum = {};
        waveTextDirty = true;
        waveDirtyMask = pendingRegionAnalysisMask = 0;
        pendingClipSourceMask = 0;
        undoAvailable = false;
        undoClipIndex = -1;
        composerUndoPerformance = false;
        composerHistoryClip = -1;
        composerPanelOwnerGeneration.fetch_add(1);
        composerPerformanceSlot = -1;
        composerPanelJob.store(0);
        composerPerformanceJob.store(0);
        activeClip = -1;
        clipBankInitialized = true;
        activateStoredClip(p.active);
        persistenceRestored = true;
        persistentStateDirty = false;
        maintenanceRequested = false;
        saveFailed = false;
        projectSnapshotFailed = false;
        projectSerial++;
        projectApplying = false;
        projectJob.store(projectIdle, std::memory_order_release);
        projectReleaseNext.store(true, std::memory_order_release);
    }
    return true;
}

#include "thru_project_trash.inc"
