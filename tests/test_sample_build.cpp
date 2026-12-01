#include "thru_synth_generators.h"
#include "thru_synth_worker.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <set>
#include <thread>
using namespace s3g_thru_synth;
namespace fs = std::filesystem;
static void writeTestWave(const std::string &path, float hz,
                          bool markers = false) {
  const std::size_t frames = 44100;
  FILE *f = std::fopen(path.c_str(), "wb");
  assert(f);
  std::vector<std::uint8_t> header;
  const auto tag = [&](const char *t) {
    header.insert(header.end(), t, t + 4);
  };
  tag("RIFF");
  put(header, 36 + frames * 8);
  tag("WAVE");
  tag("fmt ");
  put(header, 16);
  header.insert(header.end(), {3, 0, 2, 0});
  put(header, 44100);
  put(header, 44100 * 8);
  header.insert(header.end(), {8, 0, 32, 0});
  tag("data");
  put(header, frames * 8);
  assert(fwrite(header.data(), 1, header.size(), f) == header.size());
  for (std::size_t i = 0; i < frames; ++i) {
    const float p = float(i % 11025) / 11025,
                x = .25f * std::sin(6.2831853f * hz * i / 44100) *
                    std::min(1.f, p * 100) * std::exp(-4 * p);
    std::vector<std::uint8_t> data;
    putFloat(data, x);
    putFloat(data, -x);
    assert(fwrite(data.data(), 1, 8, f) == 8);
  }
  if (markers) {
    std::vector<s3g_thru_wave::Marker> map;
    for (int i = 0; i < 128; ++i)
      map.push_back({double(i) / 128, "Slice " + std::to_string(i + 1)});
    s3g_thru_wave::appendMarkers(f, map, frames);
  }
  assert(!fclose(f));
}
static void wait(Worker &w) {
  for (int i = 0; i < 10000 && w.state.load() != Worker::complete; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  assert(w.state.load() == Worker::complete);
  if (!w.success)
    std::fprintf(stderr, "Worker: %s\n", w.error.data());
  assert(w.success);
}
int main(int argc, char **argv) {
  std::vector<std::string> builderRecipes;
  char folder[] = "/tmp/thru-build-test.XXXXXX";
  assert(mkdtemp(folder));
  const std::string base = folder;
  fs::create_directory(base + "/corpus");
  writeTestWave(base + "/corpus/low.wav", 110);
  writeTestWave(base + "/corpus/high.wav", 2400);
  writeTestWave(base + "/target.wav", 110);
  writeTestWave(base + "/marked.wav", 220, true);
  const auto no = [] { return false; };
  const auto progress = [](unsigned p) { assert(p <= 100); };
  auto low = loadSource((base + "/corpus/low.wav").c_str(), false, 44100, no),
       high = loadSource((base + "/corpus/high.wav").c_str(), false, 44100, no);
  assert(low && high);
  auto a = s3g_thru_build::analyse(*low, {}, no, progress),
       b = s3g_thru_build::analyse(*high, {}, no, progress);
  assert(!a.empty() && !b.empty());
  assert(a[0].feature[12] < b[0].feature[12]);
  assert(std::isfinite(a[0].feature[0]));
  auto marked = loadSource((base + "/marked.wav").c_str(), false, 44100, no);
  assert(marked && marked->slices.count == 128 &&
         !std::strcmp(marked->slices.labels[127].data(), "Slice 128"));
  assert(s3g_thru_build::analyse(*marked, {}, no, progress).size() == 128);
  for (int type = assemble; type <= variations; ++type) {
    Recipe r;
    initializeGenerator(r, type);
    r.build[sbCount] = 8;
    assert(valid(r));
    auto bytes = encode(r);
    std::string encoded;
    constexpr char digits[] = "0123456789abcdef";
    for (auto byte : bytes) {
      encoded += digits[byte >> 4];
      encoded += digits[byte & 15];
    }
    builderRecipes.push_back("{\"type\":" + std::to_string(type) +
                             ",\"recipe\":\"" + encoded + "\"}");
    Recipe copy;
    assert(bytes.size() == buildRecipeBytes &&
           decode(bytes.data(), bytes.size(), copy) && copy.type == type &&
           copy.build == r.build);
    Audio out, again;
    std::string error;
    const auto path = type < harvest ? base + "/corpus" : base + "/target.wav";
    assert(s3g_thru_build::render(r, path.c_str(),
                                  (base + "/target.wav").c_str(), 44100, out,
                                  no, progress, error));
    assert(!out.markers.empty() && out.markers.size() <= 8 &&
           (type == harvest || out.markers.size() == 8) &&
           out.markers[0].position == 0 && out.left.size() <= 44100 * 12);
    assert(s3g_thru_build::render(r, path.c_str(),
                                  (base + "/target.wav").c_str(), 44100, again,
                                  no, progress, error));
    assert(out.left == again.left && out.right == again.right);
    double sum = 0, stereo = 0;
    for (std::size_t i = 0; i < out.left.size(); ++i) {
      assert(std::isfinite(out.left[i]) && std::abs(out.left[i]) < 1);
      sum += out.left[i] * out.left[i];
      stereo += std::abs(out.left[i] - out.right[i]);
    }
    assert(sum > 1 && stereo > 1);
    for (std::size_t i = 1; i < out.markers.size(); ++i)
      assert(out.markers[i].position > out.markers[i - 1].position &&
             out.markers[i].position < 1);
  }
  for (int treatment = 0; treatment <= 6; ++treatment) {
    Recipe v;
    initializeGenerator(v, variations);
    v.build[sbCount] = 3;
    v.build[sbTreatment] = float(treatment);
    v.build[sbMax] = 150;
    Audio audio;
    std::string failure;
    assert(s3g_thru_build::render(v, (base + "/target.wav").c_str(),
                                  (base + "/corpus/high.wav").c_str(), 44100,
                                  audio, no, progress, failure));
    assert(audio.markers.size() == 3);
    double power = 0;
    for (float x : audio.left)
      power += x * x;
    assert(power > 1e-6);
  }
  Recipe shuffled;
  initializeGenerator(shuffled, harvest);
  shuffled.build[sbOrder] = 1;
  shuffled.build[sbCount] = 128;
  Audio harvested;
  std::string harvestError;
  assert(s3g_thru_build::render(shuffled, (base + "/target.wav").c_str(), "",
                                44100, harvested, no, progress, harvestError));
  std::set<std::string> labels;
  for (const auto &m : harvested.markers)
    labels.insert(m.label);
  assert(labels.size() == harvested.markers.size());
  SourceAudio silent;
  silent.rate = 44100;
  silent.left.assign(4410, 0);
  silent.right = silent.left;
  assert(s3g_thru_build::analyse(silent, {}, no, progress).empty());
  fs::create_directory(base + "/too-many");
  for (int i = 0; i < 33; ++i)
    fs::create_hard_link(base + "/target.wav",
                         base + "/too-many/" + std::to_string(i) + ".wav");
  Recipe limitRecipe;
  initializeGenerator(limitRecipe, assemble);
  Audio limited;
  std::string limitError;
  assert(!s3g_thru_build::render(limitRecipe, (base + "/too-many").c_str(), "",
                                 44100, limited, no, progress, limitError) &&
         limitError.find("32") != std::string::npos);
  Recipe r;
  initializeGenerator(r, rework);
  r.build[sbCount] = 128;
  r.build[sbOrder] = 0;
  r.build[sbJitter] = 0;
  Audio out;
  std::string error;
  assert(s3g_thru_build::render(r, (base + "/marked.wav").c_str(), "", 44100,
                                out, no, progress, error));
  assert(out.markers.size() == 128);
  assert(!s3g_thru_build::render(
      r, (base + "/marked.wav").c_str(), "", 44100, out, [] { return true; },
      progress, error));
  auto worker = std::make_unique<Worker>();
  assert(worker->prepare());
  Worker::Request req;
  req.recipe = r;
  req.op = Worker::generate;
  req.revision = 17;
  std::snprintf(req.source.data(), req.source.size(), "%s/marked.wav", folder);
  assert(worker->post(req));
  wait(*worker);
  assert(worker->audio[0].markers.size() == 128);
  worker->state.store(Worker::idle);
  req.op = Worker::save;
  std::snprintf(req.directory.data(), req.directory.size(), "%s", folder);
  std::snprintf(req.name.data(), req.name.size(), "Marked build");
  assert(worker->post(req));
  wait(*worker);
  const auto saved = std::string(worker->savedPath.data());
  auto loaded = loadSource(saved.c_str(), false, 44100, no);
  assert(loaded && loaded->slices.count == 128);
  assert(std::abs(loaded->slices.points[127] -
                  worker->audio[0].markers[127].position) <
         1.f / loaded->left.size());
  worker->state.store(Worker::idle);
  req.op = Worker::restore;
  std::snprintf(req.source.data(), req.source.size(), "%s", saved.c_str());
  assert(worker->post(req));
  wait(*worker);
  assert(worker->restored.type == rework &&
         worker->restored.build[sbCount] == 128 &&
         std::string(worker->restoredBuildInput.data()) ==
             base + "/marked.wav");
  worker->stop();
  if (argc > 1) {
    std::ofstream fixture(argv[1]);
    fixture << "[";
    for (std::size_t i = 0; i < builderRecipes.size(); ++i) {
      if (i)
        fixture << ",";
      fixture << builderRecipes[i];
    }
    fixture << "]";
    assert(fixture.good());
  }
  fs::remove_all(base);
  std::puts("Sample builders: FluCoMa descriptors, stereo/silence safety, "
            "deterministic five-process output, cancellation, 128-marker WAV "
            "save/load and recipe restore: PASS");
}
