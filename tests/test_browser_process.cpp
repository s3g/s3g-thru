#define S3G_THRU_STORAGE_TESTING 1
#include "../src/dsp/thru_module.cpp"
#include <cassert>
#include <filesystem>
#include <iostream>
#include <thread>
using J = s3g_thru_json::Value;
namespace fs = std::filesystem;
static void drive(ThruInstance &t) {
  t.serviceComposer();
  t.processComposerWorker();
  std::array<int16_t, 256> out{};
  t.render(out.data(), 128);
  std::this_thread::sleep_for(std::chrono::microseconds(100));
}
int main() {
  char dir[] = "/tmp/thru-browser-process.XXXXXX";
  assert(mkdtemp(dir));
  auto t = std::make_unique<ThruInstance>();
  assert(t->prepare(dir));
  t->stopBackgroundWork();
  const std::string root = fs::canonical(dir).string();
  fs::create_directories(root + "/library/Source");
  fs::create_directories(root + "/library/Processed");
  std::snprintf(t->synthDirectory.data(), t->synthDirectory.size(),
                "%s/library/Processed", root.c_str());
  std::array<float, 22050> l{}, r{};
  for (int i = 0; i < 22050; ++i) {
    const float env = (i % 4410) < 3307 ? 1.f : 0.f;
    l[i] = env * .4f * std::sin(i * .043f);
    r[i] = env * .3f * std::sin(i * .057f);
  }
  const auto source = root + "/library/Source/input.wav";
  assert(t->writeStereoWavFile(l.data(), r.data(), l.size(), 44100,
                               source.c_str(), (source + ".tmp").c_str(),
                               true));
  int serial = 0;
  auto begin = [&](const std::string &op, const J &q) {
    const auto id = std::to_string(++serial), file = "req-" + id + ".json";
    if (op != "hello")
      s3g_thru_pack::atomicFile(t->composerRoot + "/uploads/" + file,
                                s3g_thru_json::stringify(q));
    const auto packet = "test|" + id + "|" + op + "|" +
                        (op == "hello" ? "" : file) + "|" +
                        std::to_string(t->persistentRevision);
    assert(t->setComposerParam("composer_command", packet.c_str()));
    return id;
  };
  auto finish = [&](const std::string &id) {
    for (int i = 0; i < 20000; ++i) {
      drive(*t);
      const auto p = t->composerRoot + "/replies/test-" + id + ".json";
      if (fs::exists(p))
        return s3g_thru_json::parse(s3g_thru_pack::readFile(p, 1024 * 1024));
    }
    std::cerr << "Process timeout " << t->composerPhase.load() << " "
              << t->composerProcessJob.load() << "\n";
    std::abort();
  };
  auto command = [&](const std::string &op, J q) {
    return finish(begin(op, q));
  };
  assert(command("hello", J()).at("ok").boolean());
  auto request = [&](const char *op) {
    return t->composerObject({{"op", op},
                              {"project", std::to_string(t->projectSerial)},
                              {"revision", std::to_string(t->synthRevision)}});
  };
  auto run = [&](J q) { return command("process", std::move(q)); };
  auto edit = [&](const char *key, J values) {
    auto q = request("edit");
    q["commands"] = J::Array{
        t->composerObject({{"key", key}, {"values", std::move(values)}})};
    auto reply = run(q);
    assert(reply.at("ok").boolean());
  };
  assert(run(request("read")).at("ok").boolean());
  assert(!t->synthOpened);
  assert(t->synthRecipe.type == 3);
  auto bad = request("edit");
  bad["commands"] = J::Array{
      t->composerObject({{"key", "type"}, {"values", J::Array{17.5}}})};
  assert(!run(bad).at("ok").boolean());
  bad["commands"] = J::Array{
      t->composerObject({{"key", "type"}, {"values", J::Array{1e100}}})};
  assert(!run(bad).at("ok").boolean());
  for (int type : {3, 11, 7, 15, 16, 17, 18, 19}) {
    edit("type", J::Array{type});
    edit("edit", J::Array{0, .18});
    for (int slot :
         (type == 3
              ? std::vector<int>{0}
              : type == 11 ? std::vector<int>{3, 4}
                           : type == 7 ? std::vector<int>{1, 2}
                                       : type == 16 ? std::vector<int>{7, 8}
                                                    : std::vector<int>{7})) {
      auto q = request("source");
      q["slot"] = slot;
      q["root"] = 0;
      q["path"] = "Source/input.wav";
      assert(run(q).at("ok").boolean());
    }
    if (type >= 15) {
      edit("build", J::Array{0, 4});
      edit("build", J::Array{1, 10});
      edit("build", J::Array{2, 60});
    }
    assert(run(request("render")).at("ok").boolean());
    for (int i = 0; i < 60000 && !t->synthReady(); ++i)
      drive(*t);
    assert(t->synthReady());
    if (const char *out = std::getenv("S3G_THRU_PROCESS_FIXTURES")) {
      fs::create_directories(out);
      const auto reply = run(request("read"));
      assert(reply.at("ok").boolean());
      s3g_thru_pack::atomicFile(
          std::string(out) + "/" + std::to_string(type) + ".json",
          s3g_thru_pack::readFile(reply.at("result").string(), 1024 * 1024));
    }
    assert(t->synthActive >= 0);
    assert(!t->synthWorker->audio[t->synthActive].left.empty());
    auto aud = request("audition");
    aud["value"] = 1;
    assert(run(aud).at("ok").boolean());
    assert(t->synthPreviewWanted);
    if (type >= 15) {
      auto q = request("slice");
      q["value"] = 1;
      assert(run(q).at("ok").boolean());
      assert(t->synthSliceAudition);
    }
    const auto revision = t->synthRevision;
    edit("edit", J::Array{2, .85});
    assert(t->synthRevision > revision && !t->synthReady());
    assert(t->synthActive >= 0);
    auto save = request("save");
    save["clip"] = t->activeClip;
    save["mode"] = t->performanceMode();
    save["lane"] = 2;
    save["load"] = false;
    save["name"] = "Test Process";
    assert(!run(save).at("ok").boolean());
    assert(run(request("render")).at("ok").boolean());
    for (int i = 0; i < 60000 && !t->synthReady(); ++i)
      drive(*t);
    assert(t->synthReady());
  }
  // Save retains markers/recipe and does not silently replace a lane.
  auto save = request("save");
  save["clip"] = t->activeClip;
  save["mode"] = t->performanceMode();
  save["lane"] = 2;
  save["load"] = false;
  save["name"] = "Marked Test";
  assert(run(save).at("ok").boolean());
  for (int i = 0; i < 20000 && !t->synthLastSaved[0]; ++i)
    drive(*t);
  assert(fs::exists(t->synthLastSaved.data()));
  assert(!t->currentLaneSourcePaths[2][0]);
  const std::string saved = t->synthLastSaved.data();
  // Library audition stays nondestructive when the device Process page is open.
  t->synthOpened = true;
  auto sourcePreview = t->composerObject({{"clip", t->activeClip},
                                          {"mode", t->performanceMode()},
                                          {"part", 0},
                                          {"lane", 0},
                                          {"file", false},
                                          {"preview", true},
                                          {"root", 0},
                                          {"path", "Source/input.wav"}});
  assert(command("sample", sourcePreview).at("ok").boolean());
  assert(t->synthOpened && !t->currentLaneSourcePaths[0][0]);
  t->synthOpened = false;
  t->stopPreviewWithFade();
  // Closing a tab stops Process audition without touching instrument voices.
  {
    auto q = request("audition");
    q["value"] = 1;
    assert(run(q).at("ok").boolean());
    assert(t->synthPreviewWanted);
    assert(t->setComposerParam("composer_process_stop", "another-client"));
    drive(*t);
    assert(t->synthPreviewWanted);
    assert(t->setComposerParam("composer_process_stop", "test"));
    drive(*t);
    assert(!t->synthPreviewWanted);
    assert(run(request("read")).at("ok").boolean());
  }
  // Saved output reopens its recipe without relying on the original source.
  auto restore = request("restore");
  restore["root"] = 2;
  restore["path"] = fs::path(saved).filename().string();
  assert(run(restore).at("ok").boolean());
  for (int i = 0; i < 20000 &&
                  t->synthWorker->state.load() != s3g_thru_synth::Worker::idle;
       ++i)
    drive(*t);
  assert(t->synthRecipe.type == 19);
  assert(t->synthBuildPaths[0][0]);
  assert(!t->synthOpened);
  assert(run(request("render")).at("ok").boolean());
  for (int i = 0; i < 60000 && !t->synthReady(); ++i)
    drive(*t);
  assert(t->synthReady());
  // A finished save cannot load into a different project, even with the same
  // clip number.
  auto load = request("save");
  load["clip"] = t->activeClip;
  load["mode"] = t->performanceMode();
  load["lane"] = 2;
  load["load"] = true;
  load["name"] = "Before project change";
  const auto staleId = begin("process", load);
  // Apply the save command without running serviceSynth: simulate the project
  // changing after the job is posted but before its result can be consumed.
  for (int i = 0; i < 20 && t->composerPhase.load() !=
                                ThruInstance::composerProcessWaiting;
       ++i) {
    t->serviceComposerProcess();
    t->processComposerWorker();
  }
  assert(t->composerPhase.load() == ThruInstance::composerProcessWaiting);
  t->serviceComposerProcess();
  assert(t->composerProcessJob.load() == 2);
  ++t->projectSerial;
  assert(finish(staleId).at("ok").boolean());
  for (int i = 0; i < 20000 && (t->synthWorker->state.load() !=
                                    s3g_thru_synth::Worker::idle ||
                                t->synthLoadPath[0]);
       ++i)
    drive(*t);
  assert(!t->currentLaneSourcePaths[2][0] && !t->synthLoadPath[0]);
  // The ordinary loader actually assigns a successful Save & Load to its frozen
  // lane.
  assert(t->startBackgroundWork());
  auto good = request("save");
  good["clip"] = t->activeClip;
  good["mode"] = t->performanceMode();
  good["lane"] = 2;
  good["load"] = true;
  good["name"] = "Loaded result";
  const auto gid = begin("process", good);
  for (int i = 0; i < 30000 && !t->currentLaneSourcePaths[2][0]; ++i) {
    std::array<int16_t, 256> audio{};
    t->render(audio.data(), 128);
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }
  assert(t->currentLaneSourcePaths[2][0]);
  assert(
      std::string(t->currentLaneSourcePaths[2].data()).find("Loaded result") !=
      std::string::npos);
  assert(t->selectedLane == 2);
  t->stopBackgroundWork();
  assert(fs::exists(t->composerRoot + "/replies/test-" + gid + ".json"));
  // Project/clip changes reject old requests, even when a worker prepared them.
  auto stale = request("save");
  stale["clip"] = t->activeClip + 1;
  stale["mode"] = t->performanceMode();
  stale["lane"] = 2;
  stale["load"] = true;
  stale["name"] = "Wrong clip";
  assert(!run(stale).at("ok").boolean());
  auto q = request("edit");
  q["project"] = "999";
  q["commands"] = J::Array{
      t->composerObject({{"key", "edit"}, {"values", J::Array{0, 1}}})};
  const auto unchanged = t->synthRecipe;
  assert(!run(q).at("ok").boolean());
  assert(t->synthRecipe.v == unchanged.v);
  q = request("source");
  q["slot"] = 7;
  q["root"] = 0;
  q["path"] = "../escape.wav";
  assert(!run(q).at("ok").boolean());
  assert(run(request("close")).at("ok").boolean());
  assert(!t->synthOpened && !t->synthPreviewWanted);
  t.reset();
  fs::remove_all(root);
  std::cout << "Browser Process: eight methods, shared draft, explicit "
               "render/audition/slices/save, stale output protection, source "
               "boundaries and project/clip ownership: PASS\n";
}
