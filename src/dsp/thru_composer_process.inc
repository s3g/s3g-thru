// Offline Process browser adapter. JSON/file work stays on the ordinary worker;
// the audio callback applies bounded commands and captures an immutable view.
struct ComposerProcessView {
  s3g_thru_synth::Recipe recipe;
  std::array<std::array<char, 768>, 9> paths{};
  std::array<bool, 9> embedded{};
  std::array<std::array<char, 768>, 4> lanes{};
  std::array<char, 41> name{};
  std::array<char, 96> message{};
  std::array<char, 512> saved{};
  std::array<float, 224> wave{};
  std::array<double, 128> markers{};
  std::array<std::array<char, 65>, 128> labels{};
  std::uint64_t revision = 0, project = 0, owner = 0;
  int clip = 0, mode = 0, count = 0, job = 0, progress = 0;
  bool ready = false, preview = false, busy = false;
  double seconds = 0;
};
struct ComposerProcessRequest {
  std::array<std::array<char, 128>, 16> values{};
  std::array<std::array<char, 32>, 16> keys{};
  std::array<char, 768> path{};
  std::array<char, 512> folder{};
  std::array<char, 41> name{};
  std::uint64_t project = 0, revision = 0, owner = 0;
  int op = 0, count = 0, slot = 0, lane = 0, clip = 0, mode = 0, value = 0;
  bool load = false, laneSource = false;
};
enum {
  processRead,
  processEdit,
  processSource,
  processRender,
  processCancel,
  processAudition,
  processSlice,
  processSave,
  processRestore,
  processClose
};
std::atomic<int> composerProcessJob{
    0}; // 1 command, 2 reply, 3 watch, 4 snapshot
std::atomic<bool> composerProcessWatching{false};
std::atomic<std::uint64_t> composerProcessStopOwner{0};
ComposerProcessRequest composerProcessRequest;
ComposerProcessView composerProcessView;
std::array<char, 128> composerProcessError{};
std::string composerProcessPath, composerProcessVersion,
    composerProcessLastText;
std::uint64_t composerProcessAt = 0, composerProcessSerial = 0;
static bool composerProcessType(int type) {
  return type == 3 || type == 7 || type == 11 || (type >= 15 && type <= 19);
}
void captureComposerProcess() {
  auto &v = composerProcessView;
  v.recipe = synthRecipe;
  v.revision = synthRevision;
  v.project = projectSerial;
  v.owner = composerPanelOwnerGeneration.load();
  v.clip = activeClip;
  v.mode = performanceMode();
  v.name = synthName;
  v.message = synthMessage;
  v.saved = synthLastSaved;
  v.paths[0] = synthSourcePath;
  v.embedded[0] = synthSourceEmbedded;
  for (int i = 0; i < 2; ++i) {
    v.paths[i + 1] = synthConvPaths[i];
    v.embedded[i + 1] = synthConvEmbedded[i];
  }
  for (int i = 0; i < 4; ++i) {
    v.paths[i + 3] = synthHybridPaths[i];
    v.embedded[i + 3] = synthHybridEmbedded[i];
  }
  for (int i = 0; i < 2; ++i) {
    v.paths[i + 7] = synthBuildPaths[i];
    v.embedded[i + 7] = false;
  }
  for (int i = 0; i < 4; ++i)
    std::snprintf(v.lanes[i].data(), v.lanes[i].size(), "%s",
                  currentLaneSourcePaths[i].data());
  v.ready = synthReady();
  v.preview = synthPreviewWanted;
  v.job = synthWorker ? synthWorker->state.load(std::memory_order_acquire) : 0;
  v.progress = synthWorker ? int(synthWorker->progress.load()) : 0;
  v.busy = synthWantsRender || v.job != s3g_thru_synth::Worker::idle ||
           synthSavedLoading || synthLoadPath[0];
  v.wave = {};
  v.count = 0;
  v.seconds = 0;
  if (synthWorker && synthActive >= 0) {
    const auto &a = synthWorker->audio[synthActive];
    if (a.recipe.type == synthRecipe.type) {
      v.seconds = double(a.left.size()) / sampleRate;
      for (int i = 0; i < 112; ++i) {
        v.wave[2 * i] = a.low[i];
        v.wave[2 * i + 1] = a.high[i];
      }
      v.count = int(std::min<std::size_t>(128, a.markers.size()));
      for (int i = 0; i < v.count; ++i) {
        v.markers[i] = a.markers[i].position;
        std::snprintf(v.labels[i].data(), v.labels[i].size(), "%.*s", 64,
                      a.markers[i].label.c_str());
      }
    }
  }
}
void serviceComposerProcess() {
  const auto stop =
      composerProcessStopOwner.exchange(0, std::memory_order_acq_rel);
  if (composerProcessWatching.load() &&
      ((stop && stop - 1 == composerPanelOwnerGeneration.load()) ||
       composerLease.load() < composerClock())) {
    synthPreviewWanted = false;
    composerProcessWatching.store(false);
  }

  const int state = composerProcessJob.load(std::memory_order_acquire);
  if (state != 1 && state != 3)
    return;
  if (state == 1) {
    const auto &q = composerProcessRequest;
    composerProcessError[0] = 0;
    const auto fail = [&](const char *s) {
      std::snprintf(composerProcessError.data(), composerProcessError.size(),
                    "%.*s", int(composerProcessError.size()) - 1, s);
    };
    if (q.owner != composerPanelOwnerGeneration.load() ||
        std::strcmp(composerPanelOwner.data(), composerClient.c_str()) ||
        composerLease.load() < composerClock())
      fail("Browser ownership changed; reconnect");
    else if (q.op != processRead && q.project != projectSerial)
      fail("Project changed; reopen Process");
    else if (q.op != processRead && q.op != processClose && projectLocked())
      fail("Finish the project operation first");
    else if (q.op != processRead && q.op != processClose &&
             (audioRecording() || clipRecording || bankRecordSlot >= 0 ||
              clipPreparationInFlight() || namingBusy()))
      fail("Finish recording, naming or transition first");
    else if (q.op == processSave &&
             (q.clip != activeClip || q.mode != performanceMode()))
      fail("Clip or mode changed; confirm the destination again");
    else if (q.op == processSource && q.laneSource &&
             (q.clip != activeClip || q.mode != performanceMode()))
      fail("Lane source changed; select it again");
    else if (q.op != processRead && q.op != processClose &&
             q.op != processCancel && q.op != processAudition &&
             q.op != processSlice && q.revision != synthRevision)
      fail("Process settings changed on Move; refresh and retry");
    else {
      if (!synthInitialized) {
        synthInitialized = true;
        synthSessionDirty = true;
        synthRecipe.v[s3g_thru_synth::root] =
            float(settingsForPart(splitEnabled ? splitFocus : 0).root);
      }
      if (!composerProcessType(synthRecipe.type))
        selectSynthType(s3g_thru_synth::resynth);
      const bool before = synthBrowserAccess;
      synthBrowserAccess = true;
      clearError();
      switch (q.op) {
      case processRead:
        composerProcessWatching.store(true);
        break;
      case processEdit:
        for (int i = 0; i < q.count; ++i)
          setSynthParam(q.keys[i].data(), q.values[i].data());
        break;
      case processRender:
        requestSynthRender();
        break;
      case processCancel:
        setSynthParam("synth_cancel", "1");
        break;
      case processAudition:
        setSynthParam("synth_preview", q.value ? "1" : "0");
        break;
      case processSlice: {
        std::array<char, 24> n{};
        std::snprintf(n.data(), n.size(), "%d", q.value);
        setSynthParam("synth_slice", n.data());
        break;
      }
      case processClose:
        composerProcessWatching.store(false);
        setSynthParam("synth_preview", "0");
        saveSynthSession();
        break;
      case processRestore:
        setSynthParam("synth_restore_file", q.path.data());
        break;
      case processSource: {
        const int type = synthRecipe.type;
        if (!((q.slot == 0 && type == 3) ||
              (q.slot >= 1 && q.slot <= 2 && type == 7) ||
              (q.slot >= 3 && q.slot <= 6 && type == 11) ||
              (q.slot >= 7 && type >= 15))) {
          fail("Source does not belong to this process");
          break;
        }
        const auto path = q.laneSource ? currentLaneSourcePaths[q.lane].data()
                                       : q.path.data();
        if (!path[0]) {
          fail("Record or load and save a lane sample first");
          break;
        }
        if (q.slot == 0) {
          std::snprintf(synthSourcePath.data(), synthSourcePath.size(), "%s",
                        path);
          synthSourceEmbedded = false;
          ++synthSourceEpoch;
          const char *p = std::strrchr(path, '/');
          const char *leaf = p ? p + 1 : path;
          std::size_t at = 0;
          synthSourceLabel = {};
          for (const unsigned char *c =
                   reinterpret_cast<const unsigned char *>(leaf);
               *c && at + 1 < synthSourceLabel.size(); ++c)
            if (*c >= 32 && *c < 127 && *c != '"' && *c != '\\')
              synthSourceLabel[at++] = char(*c);
          synthEdited();
        } else {
          std::array<char, 32> key{};
          if (q.slot <= 2)
            std::snprintf(key.data(), key.size(), "%s",
                          q.slot == 1 ? "synth_primary_file"
                                      : "synth_impulse_file");
          else if (q.slot <= 6)
            std::snprintf(key.data(), key.size(), "synth_hybrid%d_file",
                          q.slot - 3);
          else
            std::snprintf(key.data(), key.size(), "%s",
                          q.slot == 7 ? "synth_build_input_file"
                                      : "synth_build_target_file");
          setSynthParam(key.data(), path);
        }
        break;
      }
      case processSave:
        if (!synthReady()) {
          fail("Render current settings before saving");
          break;
        }
        if (synthWorker->state.load() != s3g_thru_synth::Worker::idle) {
          fail("Wait for the current Process job");
          break;
        }
        if (!q.name[0]) {
          fail("Enter a filename before saving");
          break;
        }
        synthSetName(q.name.data());
        synthSessionDirty = true;
        {
          s3g_thru_synth::Worker::Request job;
          job.op = s3g_thru_synth::Worker::save;
          job.recipe = synthRecipe;
          job.revision = synthRevision;
          job.rate = sampleRate;
          job.lane = q.lane;
          job.clip = q.clip;
          job.project = projectSerial;
          job.mode = performanceMode();
          job.slot = synthActive;
          job.load = q.load;
          job.name = synthName;
          job.directory = q.folder;
          synthWorker->post(job);
        }
        break;
      }
      synthBrowserAccess = before;
      if (lastError[0] && !composerProcessError[0])
        fail(lastError.data());
    }
  }
  captureComposerProcess();
  composerProcessJob.store(state == 1 ? 2 : 4, std::memory_order_release);
}
// Source waveforms are cached by source identity and file metadata; never
// polled or rescanned in the audio callback.
std::array<std::string, 9> composerProcessSourceStamps{};
std::array<ComposerJson, 9> composerProcessSourceWaves{};
void publishComposerProcess() {
  const auto &v = composerProcessView;
  std::string recipe;
  recipe.reserve(s3g_thru_synth::maximumRecipeBytes * 2);
  constexpr char hex[] = "0123456789abcdef";
  s3g_thru_synth::serializeRecipe(v.recipe, [&](std::uint8_t b) {
    recipe += hex[b >> 4];
    recipe += hex[b & 15];
  });
  auto sources = ComposerJson::array();
  for (int i = 0; i < 9; ++i) {
    const std::string path = v.paths[i].data();
    struct stat st {};
    const bool exists = !path.empty() && ::stat(path.c_str(), &st) == 0;
    const auto stamp = path + ":" + std::to_string(exists ? st.st_size : 0) +
                       ":" + std::to_string(exists ? st.st_mtime : 0) + ":" +
                       std::to_string(v.embedded[i]) + ":" +
                       std::to_string(v.recipe.type >= 15);
    if (stamp != composerProcessSourceStamps[i]) {
      composerProcessSourceStamps[i] = stamp;
      composerProcessSourceWaves[i] = ComposerJson();
      if (exists && S_ISREG(st.st_mode) && !v.embedded[i])
        try {
          composerProcessSourceWaves[i] =
              composerWavMetadata(path, v.recipe.type >= 15 ? 30 : 12);
        } catch (...) {
        }
    }
    const auto slash = path.rfind('/');
    sources.push(composerObject(
        {{"slot", i},
         {"name",
          path.empty()
              ? ""
              : path.substr(slash == std::string::npos ? 0 : slash + 1)},
         {"embedded", v.embedded[i]},
         {"missing", !path.empty() && !exists},
         {"directory", exists && S_ISDIR(st.st_mode)},
         {"audio", composerProcessSourceWaves[i]}}));
  }
  auto markers = ComposerJson::array(), wave = ComposerJson::array(),
       lanes = ComposerJson::array();
  for (int i = 0; i < v.count; ++i)
    markers.push(composerObject(
        {{"position", v.markers[i]}, {"label", v.labels[i].data()}}));
  for (float x : v.wave)
    wave.push(x);
  for (const auto &lane : v.lanes) {
    const std::string p = lane.data();
    const auto slash = p.rfind('/');
    lanes.push(
        p.empty() ? "" : p.substr(slash == std::string::npos ? 0 : slash + 1));
  }
  auto doc = composerObject({{"v", 1},
                             {"project", std::to_string(v.project)},
                             {"owner", std::to_string(v.owner)},
                             {"clip", v.clip},
                             {"mode", v.mode},
                             {"revision", std::to_string(v.revision)},
                             {"recipe", recipe},
                             {"name", v.name.data()},
                             {"message", v.message.data()},
                             {"saved", v.saved.data()},
                             {"ready", v.ready},
                             {"preview", v.preview},
                             {"busy", v.busy},
                             {"job", v.job},
                             {"progress", v.progress},
                             {"seconds", v.seconds},
                             {"waveform", std::move(wave)},
                             {"markers", std::move(markers)},
                             {"sources", std::move(sources)},
                             {"lanes", std::move(lanes)}});
  const auto text = s3g_thru_json::stringify(doc);
  if (text != composerProcessLastText || composerProcessPath.empty()) {
    composerProcessPath = composerRoot + "/cache/process-state.json";
    s3g_thru_pack::atomicFile(composerProcessPath, text);
    composerProcessLastText = text;
    composerProcessVersion = std::to_string(++composerProcessSerial);
  }
}
std::string composerProcessSelectSource(const ComposerJson &q,
                                        bool directory = false) {
  using namespace s3g_thru_pack;
  if (const auto *upload = q.find("upload")) {
    need(!directory, "process", "choose a folder already on Move");
    const auto leaf = upload->string(), name = q.at("name").string();
    need(composerWavName(leaf) && safeId(leaf.substr(0, leaf.size() - 4)),
         "process", "invalid upload");
    need(!name.empty() && name.size() <= 180 && name[0] != '.' &&
             composerWavName(name) && name.find('/') == std::string::npos &&
             name.find('\\') == std::string::npos &&
             name.find('\0') == std::string::npos,
         "process", "invalid WAV filename");
    for (unsigned char c : name)
      need(c >= 32 && c != 127, "process", "invalid filename");
    const auto path = composerRoot + "/uploads/" + leaf;
    struct stat st {};
    need(::lstat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
             st.st_size >= 44 && st.st_size <= 128 * 1024 * 1024 &&
             projectWavValid(path),
         "process", "invalid WAV upload");
    const auto dest =
        composerStoreNamedFile(path, composerUploadDirectory(q), name);
    std::remove(path.c_str());
    return dest;
  }
  const auto path = composerSampleResolve(
      composerSampleInteger(q, "root", 0, 2), q.at("path").string(), directory);
  need(directory || projectWavValid(path), "process", "unsupported WAV source");
  return path;
}
void composerPrepareProcess(const ComposerJson &q) {
  using namespace s3g_thru_pack;
  keys(q, "process",
       {"op", "project", "revision", "clip", "mode", "lane", "slot", "value",
        "commands", "root", "path", "directory", "upload", "name", "folder",
        "load", "laneSource"});
  ComposerProcessRequest request;
  const auto op = q.at("op").string();
  const std::array<const char *, 10> ops{
      "read",     "edit",  "source", "render",  "cancel",
      "audition", "slice", "save",   "restore", "close"};
  const auto found = std::find(ops.begin(), ops.end(), op);
  need(found != ops.end(), "process", "unknown operation");
  request.op = int(found - ops.begin());
  const auto number = [&](const char *key) {
    const auto &s = q.at(key).string();
    need(!s.empty() && s.size() <= 19 &&
             s.find_first_not_of("0123456789") == std::string::npos,
         "process", "invalid version");
    return std::stoull(s);
  };
  if (request.op != processRead) {
    request.project = number("project");
    request.revision = number("revision");
  }
  request.owner = composerPanelOwnerGeneration.load();
  if (request.op == processEdit) {
    const auto &commands = q.at("commands").arrayValue();
    need(!commands.empty() && commands.size() <= 16, "process",
         "use at most sixteen edits");
    for (const auto &row : commands) {
      keys(row, "process edit", {"key", "values"});
      const auto key = row.at("key").string();
      const std::array<const char *, 19> allowed{
          "type",      "edit",           "build",
          "resynth",   "conv",           "transfer",
          "trace",     "hybrid",         "mod",
          "point",     "delete",         "point_edit",
          "lock",      "detail_lock",    "extended_lock",
          "work_lock", "hybrid_upgrade", "transfer_lock",
          "mutate"};
      need(std::find(allowed.begin(), allowed.end(), key) != allowed.end(),
           "process", "unsupported control");
      const auto &values = row.at("values").arrayValue();
      need(!values.empty() && values.size() <= 4, "process",
           "invalid control values");
      if (key == "type")
        need(values.size() == 1 && values[0].number() >= 0 &&
                 values[0].number() <= 19 &&
                 values[0].number() == std::floor(values[0].number()) &&
                 composerProcessType(int(values[0].number())),
             "process", "choose an offline process");
      std::string text;
      for (const auto &x : values) {
        const auto n = x.number();
        need(std::isfinite(n) && std::abs(n) < 1e8, "process",
             "invalid numeric control");
        if (!text.empty())
          text += ',';
        text += s3g_thru_json::stringify(x);
      }
      need(text.size() < 128, "process", "control too long");
      const int i = request.count++;
      std::snprintf(request.keys[i].data(), request.keys[i].size(), "synth_%s",
                    key.c_str());
      std::snprintf(request.values[i].data(), request.values[i].size(), "%s",
                    text.c_str());
    }
  }
  if (request.op == processSource || request.op == processRestore) {
    request.slot = request.op == processSource
                       ? composerSampleInteger(q, "slot", 0, 8)
                       : 0;
    request.laneSource = q.find("laneSource") && q.at("laneSource").boolean();
    if (request.laneSource) {
      request.lane = composerSampleInteger(q, "lane", 0, 3);
      request.clip = composerSampleInteger(q, "clip", 0, 63);
      request.mode = composerSampleInteger(q, "mode", 0, s3g_thru_material::mode);
    } else {
      const bool directory = q.find("directory") && q.at("directory").boolean();
      need(!directory || (request.op == processSource && request.slot == 7),
           "process", "this source requires one WAV");
      const auto path = composerProcessSelectSource(q, directory);
      need(path.size() < request.path.size(), "process",
           "source path too long");
      std::snprintf(request.path.data(), request.path.size(), "%s",
                    path.c_str());
      if (request.op ==
          processRestore) { // Restrict recipe restore to offline methods.
        std::ifstream in(path, std::ios::binary);
        unsigned char head[12]{};
        in.read(reinterpret_cast<char *>(head), 12);
        bool valid = false;
        while (in) {
          unsigned char h[8]{};
          in.read(reinterpret_cast<char *>(h), 8);
          if (!in)
            break;
          const auto size = s3g_thru_wave::u32(h + 4);
          if (!std::memcmp(h, "sgSy", 4)) {
            need(size <= s3g_thru_synth::maximumRecipeBytes, "process",
                 "invalid recipe size");
            std::vector<std::uint8_t> bytes(size);
            in.read(reinterpret_cast<char *>(bytes.data()), size);
            s3g_thru_synth::Recipe recipe;
            valid =
                bool(in) &&
                s3g_thru_synth::decode(bytes.data(), bytes.size(), recipe) &&
                composerProcessType(recipe.type);
            break;
          }
          in.seekg(std::streamoff(size) + (size & 1u), std::ios::cur);
        }
        need(valid, "process", "this WAV has no supported offline recipe");
      }
    }
  }
  if (request.op == processSave) {
    request.lane = composerSampleInteger(q, "lane", 0, 3);
    request.clip = composerSampleInteger(q, "clip", 0, 63);
    request.mode = composerSampleInteger(q, "mode", 0, s3g_thru_material::mode);
    request.load = q.at("load").boolean();
    const auto name = q.at("name").string();
    need(!name.empty() && name.size() <= 40, "process",
         "use a name of 1–40 characters");
    for (unsigned char c : name)
      need((c < 128 && std::isalnum(c)) || c == ' ' || c == '-' || c == '_',
           "process", "use letters, numbers, spaces, hyphens or underscores");
    need(name.find_first_not_of(' ') != std::string::npos, "process",
         "enter a filename");
    std::snprintf(request.name.data(), request.name.size(), "%s", name.c_str());
    const auto folder =
        q.find("folder")
            ? composerSampleResolve(0, q.at("folder").string(), true)
            : composerLibraryRoot(2);
    need(folder.size() < request.folder.size(), "process",
         "output folder too long");
    std::array<char, PATH_MAX> own{};
    need(!realpath(composerRoot.c_str(), own.data()) ||
             (folder != own.data() &&
              folder.rfind(std::string(own.data()) + "/", 0) != 0),
         "process", "choose a library folder outside Composer");
    std::snprintf(request.folder.data(), request.folder.size(), "%s",
                  folder.c_str());
  }
  if (request.op == processAudition)
    request.value = composerSampleInteger(q, "value", 0, 1);
  if (request.op == processSlice)
    request.value = composerSampleInteger(q, "value", 1, 128);
  composerProcessRequest = request;
  composerProcessJob.store(1, std::memory_order_release);
  composerPhase.store(composerProcessWaiting, std::memory_order_release);
}
bool processComposerProcessWorker() {
  const int job = composerProcessJob.load(std::memory_order_acquire);
  if (job == 2 || job == 4) {
    try {
      publishComposerProcess();
      if (job == 2) {
        const bool ok = !composerProcessError[0];
        composerResult = composerProcessPath;
        composerStatus(ok ? "ready" : "error", ok,
                       ok ? "Process updated" : composerProcessError.data(),
                       true);
        composerCompleted[composerCompletedAt++ % 16] =
            composerClient + "-" + composerRequestId;
      }
    } catch (const std::exception &e) {
      if (job == 2)
        composerStatus("error", false, e.what(), true);
    }
    composerProcessJob.store(0, std::memory_order_release);
    if (job == 2)
      composerPhase.store(composerIdle, std::memory_order_release);
    return true;
  }
  if (job == 0 && composerPhase.load() == composerIdle &&
      composerProcessWatching.load() &&
      composerLease.load() > composerClock() &&
      composerClock() >= composerProcessAt) {
    composerProcessAt = composerClock() + 250;
    composerProcessJob.store(3, std::memory_order_release);
  }
  return false;
}
