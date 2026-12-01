#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
static std::string bytes(const std::string &p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), {});
}
static void drive(ThruInstance &t) {
    std::int16_t audio[256]{};
    t.render(audio, 128);
    usleep(1000);
}
static void idle(ThruInstance &t) {
    for (int n = 0; n < 20000 && (t.projectJob.load() != ThruInstance::projectIdle ||
                                  t.projectApplying || t.namingLoading());
         ++n)
        drive(t);
    assert(t.projectJob.load() == ThruInstance::projectIdle && !t.projectApplying);
}
static void command(ThruInstance &t, const char *key, const std::string &value) {
    assert(t.setProjectParam(key, value.c_str()));
    idle(t);
    if (!t.projectSuccess)
        std::cerr << "Project failed " << key << ": " << t.projectMessage.data() << '\n';
}
static int entry(ThruInstance &t, const std::string &name) {
    for (int i = 0; i < t.projectListed; ++i)
        if (name == t.projectFiles[i].data())
            return i;
    return -1;
}
static bool failPointer(s3g_thru_storage::Operation op, const char *path, const char *) {
    return !(op == s3g_thru_storage::Operation::rename &&
             std::string(path).find("thru-active-project.txt.tmp") != std::string::npos);
}
static int pointerFault = 0, pointerOperation = 0;
static bool failPointerOperation(s3g_thru_storage::Operation, const char *, const char *) {
    return ++pointerOperation != pointerFault;
}
int main() {
    char folder[] = "/tmp/thru-named-projects.XXXXXX";
    assert(mkdtemp(folder));
    const std::string root = folder;
    auto t = std::make_unique<ThruInstance>();
    assert(t->prepare(folder));
    t->stopBackgroundWork();
    const std::string wav = root + "/original.wav";
    std::array<float, 16384> left{}, right{};
    left.fill(.125f);
    right.fill(-.0625f);
    assert(t->writeStereoWavFile(left.data(), right.data(), left.size(), 44100, wav.c_str(),
                                 (wav + ".tmp").c_str(), true));
    std::copy(left.begin(), left.end(), t->engine.writableLane(0, 0));
    std::copy(right.begin(), right.end(), t->engine.writableLane(0, 1));
    assert(t->engine.adoptLane(0, left.size(), 44100));
    t->currentLaneSourceKinds[0] = LaneSourceKind::file;
    std::snprintf(t->currentLaneSourcePaths[0].data(), kPersistencePathSize, "%s", wav.c_str());
    s3g_thru_names::assign(t->projectTitle, "Original");
    t->setPerformanceMode(6);
    t->sequenceLive.tracks[0].trigs[3].enabled = true;
    t->sequenceLive.tracks[0].trigs[3].locks.timeLocked = true;
    t->sequenceLive.tracks[0].trigs[3].locks.timeMs = 179;
    t->copyCurrentSourcesToClip(*t->activeClipSlot());
    t->captureActiveClip(true);
    assert(t->savePersistentState());
    assert(!t->projectSnapshotFailed.load());
    assert(std::filesystem::exists(root + "/history"));
    const auto checkpointCount = [&]() {
        int count = 0;
        for (const auto &e : std::filesystem::directory_iterator(root + "/history"))
            if (ThruInstance::historyIdValid(e.path().filename().string()))
                ++count;
        return count;
    };
    const int firstCount = checkpointCount();
    assert(firstCount == 1);
    assert(t->writeMetadataFiles());
    assert(checkpointCount() == firstCount);
    t->projectSnapshotLastTime = static_cast<std::uint64_t>(std::time(nullptr)) - 301;
    assert(t->writeMetadataFiles());
    assert(checkpointCount() == firstCount + 1);
    for (int n = 0; n < 13; ++n) {
        t->controls.speed = 1 + .01f * n;
        assert(t->writeMetadataFiles());
        assert(t->snapshotProject(root, true));
    }
    assert(checkpointCount() == 12);
    const auto unchanged = checkpointCount();
    assert(t->snapshotProject(root, true) && checkpointCount() == unchanged);

    assert(t->startBackgroundWork());
    command(*t, "project_save_as", "Second");
    assert(t->projectSuccess &&
           t->projectTitle == s3g_thru_names::Name({'S', 'e', 'c', 'o', 'n', 'd'}));
    assert(t->activeProjectId() != "legacy");
    const auto second = t->activeProjectId();
    if (!t->sequenceLive.tracks[0].trigs[3].enabled || !t->engine.laneLoaded(0))
        std::cerr << "COPY state trig=" << t->sequenceLive.tracks[0].trigs[3].enabled
                  << " lane=" << t->engine.laneLoaded(0)
                  << " path=" << t->currentLaneSourcePaths[0].data()
                  << " kind=" << int(t->currentLaneSourceKinds[0])
                  << " error=" << t->lastError.data() << " sample=" << t->sampleLoadError.data()
                  << " stored=" << t->clipSlots[0].sequence.tracks[0].trigs[3].enabled << "\n";
    assert(t->sequenceLive.tracks[0].trigs[3].enabled && t->engine.laneLoaded(0));
    assert(t->currentLaneSourcePaths[0].data() != wav);
    command(*t, "project_list", "0");
    assert(entry(*t, "Original") >= 0 && entry(*t, "Second") >= 0);
    command(*t, "project_open", std::to_string(entry(*t, "Original")));
    assert(t->projectSuccess && t->activeProjectId() == "legacy" && t->sequenceMode());
    // Early imported projects can retain a numerically newer portable backup.
    // Open must select installed paths but reserve future saves above both generations.
    const auto secondDirectory = t->namedProjectDirectory(second);
    auto portable = std::make_unique<ThruInstance::PersistenceSnapshot>();
    assert(t->readProjectSnapshot(secondDirectory, *portable));
    const auto installedGeneration = portable->generation;
    portable->generation = 100000;
    assert(t->projectJsonNumber(portable->json, "generation", 100000));
    assert(t->projectPaths(*portable, [&](auto &path, LaneSourceKind *, int) {
        if (path[0]) {
            const auto file = std::filesystem::path(path.data()).filename().string();
            std::snprintf(path.data(), path.size(), "assets/%s", file.c_str());
        }
        return true;
    }));
    const auto stage = root + "/portable-backup";
    std::filesystem::create_directory(stage);
    std::snprintf(portable->directory.data(), portable->directory.size(), "%s", stage.c_str());
    assert(t->writeMetadataFiles(portable.get()));
    for (const char *name : {"thru-state.json", "thru-clips.bin"})
        std::filesystem::copy_file(stage + "/" + name, secondDirectory + "/" + name + ".bak",
                                   std::filesystem::copy_options::overwrite_existing);
    assert(t->validateNamedProject(secondDirectory, *portable, true) &&
           portable->generation == installedGeneration && portable->observedGeneration == 100000);
    command(*t, "project_list", "0");
    command(*t, "project_open", std::to_string(entry(*t, "Second")));
    assert(t->projectSuccess && t->nextPersistenceGeneration > 100000);
    command(*t, "project_list", "0");
    command(*t, "project_open", std::to_string(entry(*t, "Original")));
    assert(t->projectSuccess);
    // A rejected target and a pointer-publication fault leave the running bank selected.
    const auto current = t->activeProjectId();
    const int active = t->activeClip;
    command(*t, "project_list", "0");
    const int other = entry(*t, "Second");
    assert(other >= 0);
    const auto secondFile = t->namedProjectDirectory(second) + "/thru-clips.bin";
    const auto saved = bytes(secondFile);
    {
        std::ofstream f(secondFile, std::ios::binary);
        f << "broken";
    }
    std::filesystem::remove(secondFile + ".bak");
    command(*t, "project_open", std::to_string(other));
    assert(!t->projectSuccess && t->activeProjectId() == current && t->activeClip == active &&
           t->sequenceLive.tracks[0].trigs[3].enabled);
    {
        std::ofstream f(secondFile, std::ios::binary);
        f << saved;
    }
    command(*t, "project_list", "0");
    s3g_thru_storage::testHook = failPointer;
    command(*t, "project_open", std::to_string(entry(*t, "Second")));
    s3g_thru_storage::testHook = nullptr;
    assert(!t->projectSuccess && t->activeProjectId() == current &&
           t->sequenceLive.tracks[0].trigs[3].enabled);
    // Fail each publication flush/rename once, including the flush after activation.
    assert(t->publishNamedPointer("legacy"));
    pointerOperation = pointerFault = 0;
    s3g_thru_storage::testHook = failPointerOperation;
    assert(t->publishNamedPointer(second));
    const int pointerOperations = pointerOperation;
    s3g_thru_storage::testHook = nullptr;
    assert(pointerOperations >= 5);
    for (int failure = 1; failure <= pointerOperations; ++failure) {
        assert(t->publishNamedPointer("legacy"));
        pointerOperation = 0;
        pointerFault = failure;
        s3g_thru_storage::testHook = failPointerOperation;
        assert(!t->publishNamedPointer(second));
        s3g_thru_storage::testHook = nullptr;
        std::array<char, 64> id{};
        assert(
            t->projectReadId((root + "/thru-active-project.txt").c_str(), id.data(), id.size()) &&
            std::string(id.data()) == "legacy");
    }
    // Explicit New starts a separate blank project. Original and copied projects remain openable.
    t->synthPreviewWanted = true;
    t->synthPreviewGain = .75f;
    t->voices[0].active = true;
    t->voices[0].held = true;
    t->voices[0].envelope = 1;
    t->voices[0].envelopeStage = AmpEnvelopeStage::sustain;
    std::fill_n(t->effectDelayBuffer.get(), t->effectDelayCapacity * 2, .25f);
    command(*t, "project_new", "Empty Set");
    assert(t->projectSuccess && std::string(t->projectTitle.data()) == "Empty Set" &&
           !t->sequenceMode());
    assert(!t->synthPreviewWanted && t->synthPreviewGain == 0);
    for (const auto &voice : t->voices)
        assert(!voice.active && !voice.stealPending);
    for (std::size_t i = 0; i < t->effectDelayCapacity * 2; ++i)
        assert(t->effectDelayBuffer[i] == 0);
    assert(t->clipSlots[0].occupied);
    for (int c = 1; c < 64; ++c)
        assert(!t->clipSlots[c].occupied);
    command(*t, "project_list", "0");
    const int original = entry(*t, "Original");
    assert(original >= 0);
    command(*t, "project_history", std::to_string(original));
    assert(t->projectListed > 0);
    const std::string version = t->projectEntryIds[0].data();
    command(*t, "project_recover", "0");
    assert(t->projectSuccess && t->activeProjectId() != current &&
           std::string(t->projectTitle.data()) == "Original recovered");
    assert(t->sequenceMode() && t->sequenceLive.tracks[0].trigs[3].enabled &&
           t->engine.laneLoaded(0));
    const auto recovered = t->activeProjectId();
    // Renaming uses the existing shared editor and retains the project ID.
    const auto request = std::string("project\n") + t->namingContext() + "\nRenamed\n";
    assert(t->setNamingParam("naming_apply", request.c_str()));
    assert(t->activeProjectId() == recovered && std::string(t->projectTitle.data()) == "Renamed");
    command(*t, "project_list", "0");
    assert(entry(*t, "Renamed") >= 0);
    t->stopBackgroundWork();
    t->stopSampleWorker();
    assert(t->savePersistentState());
    t.reset();
    t = std::make_unique<ThruInstance>();
    assert(t->prepare(folder));
    assert(std::string(t->projectTitle.data()) == "Renamed" && t->activeProjectId() == recovered &&
           t->sequenceLive.tracks[0].trigs[3].enabled);
    idle(*t);
    // Recovery audio survives the original source file disappearing.
    std::filesystem::remove(wav);
    auto image = std::make_unique<ThruInstance::PersistenceSnapshot>();
    assert(t->validateNamedProject(root + "/history/" + version, *image, true));
    t->stopBackgroundWork();
    t->stopSampleWorker();
    assert(t->savePersistentState());
    t.reset();
    // Unreadable startup state cannot overwrite either file, even on exit.
    const auto dir = root + "/project-data/" + recovered;
    for (const auto &leaf :
         {"thru-state.json", "thru-clips.bin", "thru-state.json.bak", "thru-clips.bin.bak"}) {
        std::ofstream f(dir + "/" + leaf, std::ios::binary);
        f << "corrupt preserved data";
    }
    const auto before = bytes(dir + "/thru-clips.bin");
    t = std::make_unique<ThruInstance>();
    assert(t->prepare(folder) && t->projectLoadBlocked);
    t->stopBackgroundWork();
    assert(!t->savePersistentState());
    assert(bytes(dir + "/thru-clips.bin") == before && bytes(dir + "/thru-state.json") == before);
    assert(t->startBackgroundWork());
    command(*t, "project_list", "0");
    const int damaged = entry(*t, "Renamed");
    assert(damaged >= 0);
    command(*t, "project_history", std::to_string(damaged));
    assert(t->projectListed > 0);
    command(*t, "project_recover", "0");
    assert(t->projectSuccess && !t->projectLoadBlocked &&
           std::string(t->projectTitle.data()) == "Renamed recovered" &&
           t->sequenceLive.tracks[0].trigs[3].enabled);
    assert(bytes(dir + "/thru-clips.bin") == before);
    command(*t, "project_new", "Safe New");
    assert(t->projectSuccess && !t->projectLoadBlocked && bytes(dir + "/thru-clips.bin") == before);
    t->stopBackgroundWork();
    t->stopSampleWorker();
    assert(t->savePersistentState());
    t.reset();
    std::filesystem::remove_all(root);
    std::cout << "Projects browser: Open/New/Save As/Rename, deep validation and failed pointer "
                 "preservation, retained audio/checkpoints, Recover copy, immediate activation, "
                 "startup write guard and reopen: PASS\n";
}
