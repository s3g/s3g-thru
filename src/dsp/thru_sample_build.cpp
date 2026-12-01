#include "thru_sample_build.h"
#include "thru_synth_generators.h"
#include <cctype>
#include <dirent.h>
#include <numeric>
#include <set>
#include <stdexcept>
namespace s3g_thru_build {
using namespace s3g_thru_synth;
namespace {
struct File {
  std::string path, label, key;
  std::shared_ptr<SourceAudio> audio;
  std::vector<Segment> segments;
};
struct Candidate {
  std::size_t file = 0, index = 0;
  Segment segment;
};
std::string leaf(const std::string &path) {
  const auto pos = path.find_last_of('/');
  return path.substr(pos == std::string::npos ? 0 : pos + 1);
}
bool wavePath(std::string path) {
  for (auto &c : path)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  return path.size() > 4 && path.substr(path.size() - 4) == ".wav";
}
std::vector<std::string> corpus(const char *path, const Cancel &cancel,
                                bool takeFirst = false) {
  constexpr std::size_t fileLimit = 32;
  struct stat st {};
  if (!path || path[0] != '/' || stat(path, &st))
    throw std::runtime_error("Choose an existing file or folder");
  if (S_ISREG(st.st_mode))
    return {path};
  if (!S_ISDIR(st.st_mode))
    throw std::runtime_error("Choose a WAV folder");
  DIR *dir = opendir(path);
  if (!dir)
    throw std::runtime_error("Cannot open source folder");
  struct Close {
    DIR *p;
    ~Close() { closedir(p); }
  } close{dir};
  std::vector<std::string> paths;
  while (auto *item = readdir(dir)) {
    if (cancel())
      return {};
    if (item->d_name[0] == '.' || !wavePath(item->d_name))
      continue;
    auto file = std::string(path) + "/" + item->d_name;
    struct stat info {};
    if (lstat(file.c_str(), &info) || !S_ISREG(info.st_mode))
      continue;
    const auto at = std::lower_bound(paths.begin(), paths.end(), file);
    if (takeFirst && paths.size() == fileLimit && at == paths.end()) continue;
    paths.insert(at, std::move(file));
    if (paths.size() > fileLimit) {
      if (!takeFirst) throw std::runtime_error("Use a folder with at most 32 WAV files");
      paths.pop_back();
    }
  }
  if (paths.empty())
    throw std::runtime_error("No WAV files in this folder");
  return paths;
}
std::string identity(const std::string &path, float rate,
                     const Recipe &recipe) {
  struct stat st {};
  if (stat(path.c_str(), &st))
    throw std::runtime_error("Source file disappeared");
#if defined(__APPLE__)
  const auto ns = st.st_mtimespec.tv_nsec;
#else
  const auto ns = st.st_mtim.tv_nsec;
#endif
  std::string key =
      path + ":" + std::to_string(st.st_dev) + ":" + std::to_string(st.st_ino) +
      ":" + std::to_string(st.st_size) + ":" + std::to_string(st.st_mtime) +
      ":" + std::to_string(ns) + ":" + std::to_string(rate);
  for (int f : {sbMin, sbMax, sbSensitivity, sbPreRoll})
    key += ":" + std::to_string(recipe.build[f]);
  return key;
}
float sample(const std::vector<float> &v, double at) {
  if (v.empty())
    return 0;
  at = std::clamp(at, 0., double(v.size() - 1));
  const auto i = std::size_t(at);
  const float t = float(at - i);
  return v[i] + (v[std::min(i + 1, v.size() - 1)] - v[i]) * t;
}
void append(Audio &out, const SourceAudio &audio, const Segment &segment,
            std::size_t frames, float speed, bool reverse, float joinMs,
            float gapMs, float balance, float width, const std::string &label,
            float rate, const Cancel &cancel) {
  if (frames < 2)
    return;
  std::vector<float> left(frames), right(frames);
  const double span = std::max(1., double(segment.end - segment.begin - 1));
  const double step =
      std::min(double(speed), span / std::max<std::size_t>(1, frames - 1));
  // No implicit wrapping: each fragment stays within its analysed boundaries.
  const float gain =
      std::pow(10.f, std::clamp(-18.f - segment.feature[14], -12.f, 12.f) *
                         balance / 20);
  for (std::size_t i = 0; i < frames; ++i) {
    if ((i & 2047) == 0 && cancel())
      throw std::runtime_error("Cancelled");
    const double pos = segment.begin + (reverse ? span - i * step : i * step);
    const float a = sample(audio.left, pos) * gain,
                b = sample(audio.right, pos) * gain, mid = .5f * (a + b);
    left[i] = mid + (a - mid) * width;
    right[i] = mid + (b - mid) * width;
  }
  const auto join = std::min(
      {std::size_t(joinMs * .001f * rate), frames / 3, out.left.size() / 3});
  std::size_t start = out.left.size();
  const auto gap = std::size_t(gapMs * .001f * rate);
  const auto ease = [](float t) { return t * t * (3 - 2 * t); };
  if (gap) {
    const auto tail = std::min<std::size_t>(out.left.size(),
                                            std::size_t(joinMs * .001f * rate));
    for (std::size_t j = 0; j < tail; ++j) {
      const float w =
          ease(float(tail - 1 - j) / std::max(1.f, float(tail - 1)));
      out.left[out.left.size() - tail + j] *= w;
      out.right[out.right.size() - tail + j] *= w;
    }
    out.left.resize(start + gap, 0);
    out.right.resize(start + gap, 0);
    start += gap;
  } else
    start -= join;
  if (join && !gap) {
    for (std::size_t j = 0; j < join; ++j) {
      const float w = ease(float(j) / std::max(1.f, float(join - 1)));
      out.left[start + j] = out.left[start + j] * (1 - w) + left[j] * w;
      out.right[start + j] = out.right[start + j] * (1 - w) + right[j] * w;
    }
  } else {
    const auto edge = std::min<std::size_t>(
        frames / 3,
        std::max<std::size_t>(2, std::size_t(joinMs * .001f * rate)));
    for (std::size_t j = 0; j < edge; ++j) {
      const float w = ease(float(j) / std::max(1.f, float(edge - 1)));
      left[j] *= w;
      right[j] *= w;
    }
  }
  const auto skip = gap ? 0 : join;
  out.left.insert(out.left.end(), left.begin() + skip, left.end());
  out.right.insert(out.right.end(), right.begin() + skip, right.end());
  const auto marker = out.markers.empty() ? 0 : start + (gap ? 0 : join / 2);
  out.markers.push_back(
      {double(marker),
       label.substr(0, 23)}); // Frames until final normalisation.
}
} // namespace
bool materialFolder(const char *path, float rate, std::size_t capacity,
                    SourceAudio &out, const Cancel &cancel, std::string &error) {
  try {
    struct stat info {};
    if (!path || stat(path, &info) || !S_ISDIR(info.st_mode))
      throw std::runtime_error("Choose a WAV folder");
    const auto paths = corpus(path, cancel, true);
    if (cancel()) return false;
    const float secondsPerFile = std::min(12.f, 120.f / float(paths.size()));
    struct SourceFile {
      std::string path;
      std::size_t frames;
      std::vector<Segment> segments;
    };
    std::vector<SourceFile> files;
    for (const auto &path : paths) {
      if (cancel()) return false;
      auto audio = loadSource(path.c_str(), false, rate, cancel, "sgSo", secondsPerFile);
      if (cancel()) return false;
      if (!audio) continue;
      auto segments = analyse(*audio, {}, cancel, [](unsigned) {}, false);
      segments.erase(std::remove_if(segments.begin(), segments.end(), [](const Segment &s) {
        return s.end - s.begin < 2;
      }), segments.end());
      if (!segments.empty()) files.push_back({path, audio->left.size(), std::move(segments)});
    }

    // Sample each file across its duration, reserving a fair share of anchors
    // for shorter files. The resulting WAV keeps alphabetical/time order.
    std::vector<std::size_t> quotas(files.size());
    const auto limit = std::min(s3g_thru_material::corpusCapacity, capacity / 2);
    for (std::size_t total = 0; total < limit;) {
      const auto previous = total;
      for (std::size_t i = 0; i < files.size() && total < limit; ++i)
        if (quotas[i] < files[i].segments.size()) { ++quotas[i]; ++total; }
      if (previous == total) break;
    }
    std::vector<Candidate> selected;
    for (std::size_t i = 0; i < files.size(); ++i) {
      const auto &segments = files[i].segments;
      for (std::size_t n = 0; n < quotas[i]; ++n) {
        const auto index = (2 * n + 1) * segments.size() / (2 * quotas[i]);
        selected.push_back({i, index, segments[index]});
      }
    }
    if (cancel()) return false;
    if (selected.empty()) throw std::runtime_error("No audible slices in folder");
    // Find the longest uniform cap that fits the lane. Short slices keep their
    // full length, with spare space divided among the longer slices.
    std::size_t low = 2, high = capacity;
    while (low < high) {
      const auto cap = (low + high + 1) / 2;
      std::size_t total = 0;
      for (const auto &s : selected) total += std::min(cap, s.segment.end - s.segment.begin);
      if (total <= capacity) low = cap;
      else high = cap - 1;
    }
    out = {};
    out.rate = rate;
    out.left.reserve(capacity);
    out.right.reserve(capacity);
    std::size_t previousFile = files.size();
    std::shared_ptr<SourceAudio> source;
    for (const auto &item : selected) {
      if (cancel()) return false;
      if (item.file != previousFile) {
        const auto &file = files[item.file];
        source.reset();
        source = loadSource(file.path.c_str(), false, rate, cancel, "sgSo", secondsPerFile);
        if (cancel()) return false;
        if (!source || source->left.size() != file.frames)
          throw std::runtime_error("Source changed during load");
        previousFile = item.file;
      }
      const auto start = item.segment.begin;
      const auto length = std::min(low, item.segment.end - start);
      out.slices.points[out.slices.count++] = float(out.left.size());
      out.left.insert(out.left.end(), source->left.begin() + start, source->left.begin() + start + length);
      out.right.insert(out.right.end(), source->right.begin() + start, source->right.begin() + start + length);
    }
    for (std::size_t i = 0; i < out.slices.count; ++i)
      out.slices.points[i] /= out.left.size();
    out.slices.points[out.slices.count] = 1;
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}

bool render(const Recipe &recipe, const char *input, const char *target,
            float rate, Audio &out, const Cancel &cancel,
            const Progress &progress, std::string &error) {
  if (!isSampleBuilder(recipe.type) || !valid(recipe) || !std::isfinite(rate) ||
      rate < 8000 || rate > 192000) {
    error = "Invalid build settings";
    return false;
  }
  try {
    auto paths = corpus(input, cancel);
    if (cancel())
      return false;
    if (recipe.type >= harvest && paths.size() != 1)
      throw std::runtime_error("Choose one source WAV for this process");
    // Kept on this file worker only. Cache keys include source identity and all
    // segmentation settings.
    static thread_local std::vector<File> cache;
    std::vector<File> files;
    std::vector<Candidate> pool;
    double seconds = 0;
    const AnalysisOptions options{recipe.build[sbSensitivity],
                                  recipe.build[sbMin], recipe.build[sbMax],
                                  recipe.build[sbPreRoll]};
    for (std::size_t i = 0; i < paths.size(); ++i) {
      if (cancel())
        return false;
      File file;
      file.path = paths[i];
      file.label = leaf(file.path);
      file.key = identity(file.path, rate, recipe);
      const auto found =
          std::find_if(cache.begin(), cache.end(),
                       [&](const File &f) { return f.key == file.key; });
      if (found != cache.end())
        file = *found;
      else {
        file.audio =
            loadSource(file.path.c_str(), false, rate, cancel, "sgSo", 30);
        if (!file.audio)
          throw std::runtime_error("Unreadable WAV: " +
                                   file.label.substr(0, 40));
        file.segments = analyse(*file.audio, options, cancel, [&](unsigned p) {
          progress(unsigned((i * 100 + p) * 45 /
                            std::max<std::size_t>(1, paths.size() * 100)));
        });
      }
      seconds += file.audio->left.size() / double(rate);
      if (seconds > 120.01)
        throw std::runtime_error(
            "Corpus exceeds 120 seconds; use a smaller folder");
      files.push_back(std::move(file));
      for (std::size_t j = 0; j < files.back().segments.size(); ++j) {
        pool.push_back({i, j, files.back().segments[j]});
        if (pool.size() > 2048)
          throw std::runtime_error("Too many events; raise MIN duration");
      }
    }
    cache =
        files; // Release old source buffers here, never in the audio callback.
    if (cancel())
      return false;
    if (pool.empty())
      throw std::runtime_error("No audible source events found");
    std::shared_ptr<SourceAudio> destination;
    std::vector<Segment> guide;
    if (recipe.type == mosaic ||
        (recipe.type == variations && int(recipe.build[sbTreatment]) == 5)) {
      destination = loadSource(target, false, rate, cancel, "sgSi", 30);
      if (!destination)
        throw std::runtime_error(recipe.type == mosaic
                                     ? "Choose a target WAV"
                                     : "Choose an impulse WAV");
      if (recipe.type == mosaic)
        guide = analyse(*destination, options, cancel,
                        [&](unsigned p) { progress(45 + p / 5); });
      if (recipe.type == mosaic && guide.empty())
        throw std::runtime_error("Target has no audible events");
    }
    std::array<float, 15> centre{}, scale{};
    for (int f = 0; f < 15; ++f) {
      std::vector<float> values;
      for (auto &c : pool)
        values.push_back(c.segment.feature[f]);
      std::sort(values.begin(), values.end());
      centre[f] = values[values.size() / 2];
      scale[f] =
          std::max(f == 14 ? 6.f : f == 12 ? 100.f : 1.f,
                   values[values.size() * 3 / 4] - values[values.size() / 4]);
    }
    std::vector<std::size_t> order(pool.size());
    std::iota(order.begin(), order.end(), 0);
    const int sort = int(recipe.build[sbOrder]);
    if (sort >= 2)
      std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) {
        const int f = sort < 4 ? 12 : 14;
        return sort % 2 == 0
                   ? pool[a].segment.feature[f] < pool[b].segment.feature[f]
                   : pool[a].segment.feature[f] > pool[b].segment.feature[f];
      });
    if (recipe.type == harvest && sort == 1) {
      for (std::size_t i = order.size(); i > 1; --i) {
        const auto j = std::min(
            i - 1, std::size_t(random(recipe.seed, unsigned(i + 0x5100)) * i));
        std::swap(order[i - 1], order[j]);
      }
    }
    out.left.clear();
    out.right.clear();
    out.markers.clear();
    out.recipe = recipe;
    out.buildInput = input ? input : "";
    out.buildTarget = target ? target : "";
    const auto maximum = std::size_t(recipe.v[length] * rate),
               count = recipe.type == harvest
                           ? std::min(pool.size(),
                                      std::size_t(recipe.build[sbCount]))
                           : std::size_t(recipe.build[sbCount]);
    std::vector<unsigned> used(pool.size());
    std::size_t previous = pool.size();
    for (std::size_t k = 0; k < count && out.left.size() + 2 < maximum; ++k) {
      if (cancel())
        return false;
      std::size_t chosen = order[k % order.size()];
      if (recipe.type == mosaic) {
        const auto &wanted = guide[k % guide.size()];
        float best = 1e30f;
        for (std::size_t j = 0; j < pool.size(); ++j) {
          float distance = 0;
          for (int f = 0; f < 15; ++f) {
            const float d =
                (pool[j].segment.feature[f] - wanted.feature[f]) / scale[f];
            distance += d * d * (f == 14 ? .1f : 1.f);
          }
          const float jitter = random(recipe.seed, unsigned(k * 4099 + j + 1));
          distance = distance * recipe.build[sbMatch] +
                     (1 - recipe.build[sbMatch]) * jitter * 20;
          distance += recipe.build[sbRepeat] *
                      (used[j] * 3 + (j == previous ? 8.f : 0.f));
          if (distance < best) {
            best = distance;
            chosen = j;
          }
        }
      } else if (sort == 1 && recipe.type != harvest) {
        chosen =
            std::min(pool.size() - 1,
                     std::size_t(random(recipe.seed, unsigned(k * 17 + 1)) *
                                 pool.size()));
        if (chosen == previous && pool.size() > 1 &&
            random(recipe.seed, unsigned(k * 17 + 2)) < recipe.build[sbRepeat])
          chosen = (chosen + 1) % pool.size();
      }
      if (recipe.type == variations)
        chosen = order[0];
      auto source = files[pool[chosen].file].audio;
      auto segment = pool[chosen].segment;
      if (recipe.type == variations) {
        segment.begin = 0;
        segment.end = std::min(source->left.size(),
                               std::size_t(recipe.build[sbMax] * .001f * rate));
      }
      const float signedRandom =
          random(recipe.seed, unsigned(k * 17 + 3)) * 2 - 1;
      float speed = recipe.build[sbRate] *
                    std::exp2(signedRandom * recipe.build[sbJitter]);
      bool reverse =
          random(recipe.seed, unsigned(k * 17 + 4)) < recipe.build[sbReverse];
      std::shared_ptr<SourceAudio> treated;
      if (recipe.type == variations) {
        const int selected = int(recipe.build[sbTreatment]),
                  kind = selected == 6 ? int(k % 5) : selected;
        const float depth = recipe.build[sbAmount] * float(k + 1) / count;
        if (kind == 1)
          speed *= std::exp2(
              (float(k) * 2 / std::max(1.f, float(count - 1)) - 1) * depth * 2);
        if (kind == 2)
          reverse = (k % 2) != 0;
        if (kind == 3 || kind == 4 || kind == 5) {
          SourceAudio excerpt;
          excerpt.rate = rate;
          excerpt.left.assign(source->left.begin() + segment.begin,
                              source->left.begin() + segment.end);
          excerpt.right.assign(source->right.begin() + segment.begin,
                               source->right.begin() + segment.end);
          Audio transformed;
          Recipe child;
          initializeGenerator(
              child, kind == 3 ? resynth : kind == 4 ? hybrid : convolution);
          child.v[length] = float(excerpt.left.size()) / rate;
          child.v[width] = 1;
          child.v[attack] = 0;
          child.v[release] = 0;
          child.v[loop] = 0;
          bool ok = false;
          const auto report = [](unsigned) {};
          if (kind == 3) {
            child.spectral[rsBlur] = depth * .8f;
            child.spectral[rsPitch] = (k % 2 ? 1 : -1) * depth * 12;
            ok = renderResynth(child, rate, transformed, excerpt, cancel,
                               report);
          } else if (kind == 4) {
            auto second = std::make_shared<SourceAudio>(excerpt);
            std::reverse(second->left.begin(), second->left.end());
            std::reverse(second->right.begin(), second->right.end());
            HybridInputs sources{};
            sources[0] = std::make_shared<SourceAudio>(excerpt);
            sources[1] = second;
            child.transfer[htEnvelope] = depth;
            child.transfer[htSpectrum] = depth;
            ok =
                renderHybrid(child, rate, transformed, sources, cancel, report);
          } else {
            child.conv[cIrLength] = std::min(500.f, recipe.build[sbMax]);
            child.conv[cMix] = depth;
            ok = renderConvolution(child, rate, transformed, excerpt,
                                   *destination, cancel, report);
          }
          if (!ok)
            throw std::runtime_error(cancel() ? "Cancelled"
                                              : "Variation process failed");
          treated = std::make_shared<SourceAudio>();
          treated->rate = rate;
          treated->left = std::move(transformed.left);
          treated->right = std::move(transformed.right);
          source = treated;
          segment.begin = 0;
          segment.end = source->left.size();
        } else if (kind == 0) {
          treated = std::make_shared<SourceAudio>(*source);
          const float g = 1 - std::exp(-6.2831853f *
                                       (16000 * std::pow(.02f, depth)) / rate);
          float a = 0, b = 0;
          for (std::size_t j = segment.begin; j < segment.end; ++j) {
            a += (treated->left[j] - a) * g;
            b += (treated->right[j] - b) * g;
            treated->left[j] = a;
            treated->right[j] = b;
          }
          source = treated;
        }
      }
      const auto available = maximum - out.left.size();
      auto frames = std::max<std::size_t>(
          2, std::size_t((segment.end - segment.begin) / speed));
      if (recipe.type == mosaic)
        frames = std::min(frames, guide[k % guide.size()].end -
                                      guide[k % guide.size()].begin);
      const auto gap = out.left.empty()
                           ? 0
                           : std::size_t(recipe.build[sbGap] * .001f * rate);
      if (available <= gap + 2)
        break;
      frames = std::min(frames, available - gap);
      std::string label = files[pool[chosen].file].label.substr(0, 16) + " #" +
                          std::to_string(pool[chosen].index + 1);
      const auto &original = files[pool[chosen].file].audio->slices;
      if (pool[chosen].index < original.count &&
          original.labels[pool[chosen].index][0])
        label = original.labels[pool[chosen].index].data();
      if (recipe.type == variations) {
        static constexpr const char *names[]{
            "Tone", "Rate", "Reverse", "Resynth", "Hybrid", "Convolve", "Mix"};
        const int treatment = int(recipe.build[sbTreatment]);
        label = std::string(names[treatment == 6 ? k % 5 : treatment]) + " " +
                std::to_string(k + 1);
      }
      append(out, *source, segment, frames, speed, reverse,
             recipe.build[sbJoin], out.left.empty() ? 0 : recipe.build[sbGap],
             recipe.build[sbBalance], recipe.v[width], label, rate, cancel);
      ++used[chosen];
      previous = chosen;
      progress(65 + unsigned((k + 1) * 30 / count));
    }
    if (out.left.size() < 2 || out.markers.empty())
      throw std::runtime_error("No output; raise render length");
    // Smooth outer edges independently of the source/engine envelopes.
    const auto edge =
        std::min<std::size_t>(out.left.size() / 3, std::size_t(rate * .003f));
    for (std::size_t j = 0; j < edge; ++j) {
      const float x = float(j) / std::max(1.f, float(edge - 1)),
                  w = x * x * (3 - 2 * x);
      out.left[j] *= w;
      out.right[j] *= w;
      out.left[out.left.size() - 1 - j] *= w;
      out.right[out.right.size() - 1 - j] *= w;
    }
    for (auto &marker : out.markers)
      marker.position /= out.left.size();
    finishSound(recipe, rate, out, out.left.size(), 0);
    progress(100);
    return !cancel();
  } catch (const std::exception &e) {
    error = e.what();
    out.left.clear();
    out.right.clear();
    out.markers.clear();
    return false;
  }
}
} // namespace s3g_thru_build
