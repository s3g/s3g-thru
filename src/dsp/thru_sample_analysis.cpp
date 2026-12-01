#include "thru_sample_analysis.h"
#include "thru_spectral.h"
#include <flucoma/algorithms/public/DCT.hpp>
#include <flucoma/algorithms/public/MelBands.hpp>
#include <flucoma/algorithms/public/SpectralShape.hpp>
#include <flucoma/data/TensorTypes.hpp>
#include <numeric>
#include <stdexcept>
namespace s3g_thru_build {
std::vector<Segment> analyse(const s3g_thru_synth::SourceAudio &audio,
                             const AnalysisOptions &opts, const Cancel &cancel,
                             const Progress &progress, bool describe) {
  using Plan = s3g_daisy::ThruSpectralPlan;
  const auto n = audio.left.size();
  if (!n || n != audio.right.size() || !std::isfinite(audio.rate) ||
      audio.rate < 8000 || audio.rate > 192000)
    return {};
  const auto &plan = Plan::get();
  constexpr std::size_t hop = 128;
  fluid::Allocator allocator;
  fluid::algorithm::MelBands mel(26, Plan::size, allocator);
  fluid::algorithm::DCT dct(26, 13, allocator);
  fluid::algorithm::SpectralShape shape(allocator);
  mel.init(30, std::min(16000., audio.rate * .48), 26, Plan::bins, audio.rate,
           Plan::size, allocator);
  dct.init(26, 13, allocator);
  fluid::RealVector magnitude(Plan::bins, allocator), bands(26, allocator),
      mfcc(13, allocator), stats(7, allocator);
  std::array<Plan::Complex, Plan::size> left{}, right{};
  const auto spectrum = [&](std::size_t at, std::size_t end) {
    for (std::size_t j = 0; j < Plan::size; ++j) {
      const auto pos = at + j;
      left[j] = {pos < end ? audio.left[pos] * plan.window[j] : 0, 0};
      right[j] = {pos < end ? audio.right[pos] * plan.window[j] : 0, 0};
    }
    plan.fft(left);
    plan.fft(right);
    for (std::size_t j = 0; j < Plan::bins; ++j)
      magnitude(j) = .5 * (std::hypot(left[j].real, left[j].imag) +
                           std::hypot(right[j].real, right[j].imag));
  };
  const bool marked = audio.slices.count && s3g_thru::validSliceMap(audio.slices);
  const auto hops = (n + hop - 1) / hop;
  std::vector<float> flux(marked ? 0 : hops), energy(marked ? 0 : hops);
  std::array<double, Plan::bins> previous{};
  float peak = 0;
  for (std::size_t f = 0; f < hops; ++f) {
    if ((f & 31) == 0) {
      if (cancel())
        return {};
      progress(unsigned(f * 35 / hops));
    }
    if (!marked) {
      spectrum(f * hop, n);
      double positive = 0, sum = 0;
      for (std::size_t j = 0; j < Plan::bins; ++j) {
        const double x = magnitude(j);
        positive += std::max(0., x - previous[j]);
        sum += x;
        previous[j] = x;
      }
      flux[f] = float(positive / std::max(1e-8, sum));
    }
    double squares = 0;
    for (std::size_t j = f * hop; j < std::min(n, (f + 1) * hop); ++j)
      squares += .5 * (double(audio.left[j]) * audio.left[j] +
                       double(audio.right[j]) * audio.right[j]);
    const float rms = float(std::sqrt(squares / hop));
    peak = std::max(peak, rms);
    if (!marked) energy[f] = rms;
  }
  const auto minFrames = std::max<std::size_t>(
      2, std::size_t(std::max(1.f, opts.minimumMs) * .001f * audio.rate));
  const auto maxFrames =
      std::max(minFrames,
               std::size_t(std::max(1.f, opts.maximumMs) * .001f * audio.rate));
  const auto lead =
      std::size_t(std::clamp(opts.preRollMs, 0.f, 30.f) * .001f * audio.rate);
  std::vector<std::size_t> bounds{0};
  for (std::size_t f = 1; f + 1 < flux.size(); ++f) {
    const auto at = f * hop;
    const auto since = at - bounds.back();
    const float threshold =
        .12f + .62f * (1 - std::clamp(opts.sensitivity, 0.f, 1.f));
    const bool onset = flux[f] > threshold && flux[f] >= flux[f - 1] &&
                       flux[f] > flux[f + 1] &&
                       energy[f] > std::max(1e-5f, peak * .003f);
    if ((onset && since >= minFrames) || since >= maxFrames) {
      const auto cut = at > lead ? at - lead : at;
      if (cut >= bounds.back() + minFrames && cut < n)
        bounds.push_back(cut);
    }
    if (bounds.size() >= 2048)
      throw std::runtime_error("Too many detected events; raise MIN duration");
  }
  if (marked) {
    bounds.clear();
    for (std::size_t i = 0; i < audio.slices.count; ++i)
      bounds.push_back(std::min(
          n - 1, std::size_t(std::llround(audio.slices.points[i] * n))));
  }
  if (!marked && n - bounds.back() < minFrames && bounds.size() > 1)
    bounds.pop_back();
  bounds.push_back(n);
  std::vector<Segment> result;
  result.reserve(bounds.size() - 1);
  for (std::size_t k = 0; k + 1 < bounds.size(); ++k) {
    if (cancel())
      return {};
    Segment s;
    s.begin = bounds[k];
    s.end = bounds[k + 1];
    double squares = 0;
    for (std::size_t j = s.begin; j < s.end; ++j)
      squares += .5 * (double(audio.left[j]) * audio.left[j] +
                       double(audio.right[j]) * audio.right[j]);
    const float rms =
        float(std::sqrt(squares / std::max<std::size_t>(1, s.end - s.begin)));
    if (rms < std::max(1e-4f, peak * .001f))
      continue; // Do not turn silence into gain-normalised material.
    const auto frames = describe ? std::min<std::size_t>(16, 1 + (s.end - s.begin) / hop) : 0u;
    for (std::size_t f = 0; f < frames; ++f) {
      const auto at = s.begin + (s.end - s.begin - 1) * f / frames;
      spectrum(at, s.end);
      shape.processFrame(magnitude, stats, audio.rate, 20, -1, 95, false, false,
                         allocator);
      // MelBands may normalise its input in place; shape sees the original
      // first.
      mel.processFrame(magnitude, bands, false, false, true, allocator);
      dct.processFrame(bands, mfcc);
      for (int j = 0; j < 12; ++j)
        s.feature[j] += float(mfcc(j + 1)) / frames;
      s.feature[12] += float(stats(0)) / frames;
      s.feature[13] += float(stats(5)) / frames;
    }
    s.feature[14] = 20 * std::log10(std::max(1e-9f, rms));
    for (auto &x : s.feature)
      if (!std::isfinite(x))
        x = 0;
    result.push_back(s);
    progress(35 + unsigned((k + 1) * 65 /
                           std::max<std::size_t>(1, bounds.size() - 1)));
  }
  return result;
}

s3g_thru_material::Arrangement arrangeMaterial(
    const s3g_thru_synth::SourceAudio &audio, const Cancel &cancel, s3g_thru_material::Layout layout) {
  using namespace s3g_thru_material;
  Arrangement map{};
  auto segments = analyse(audio, {}, cancel, [](unsigned) {});
  segments.erase(std::remove_if(segments.begin(), segments.end(), [](const Segment &s) {
    return s.end - s.begin < 2;
  }), segments.end());
  if (segments.empty() || cancel()) return map;

  map.count = std::min(segments.size(), corpusCapacity);
  std::array<const Segment*, corpusCapacity> corpus{};
  const auto frames = static_cast<double>(audio.left.size());
  for (std::size_t i = 0; i < map.count; ++i) {
    const auto &segment = segments[(2 * i + 1) * segments.size() / (2 * map.count)];
    corpus[i] = &segment;
    map.slices[i] = {float(segment.begin / frames), float(segment.end / frames)};
    auto& wave = map.waveforms[i];
    const auto length = segment.end - segment.begin;
    std::array<float, waveformBins> minimum{}, maximum{};
    float peak = 0.f;
    for (std::size_t bin = 0; bin < wave.size(); ++bin) {
      const auto start = segment.begin + bin * length / wave.size();
      const auto end = segment.begin + (bin + 1) * length / wave.size();
      for (auto frame = start; frame < std::max(start + 1, end); ++frame) {
        const auto left = audio.left[frame], right = audio.right[frame];
        minimum[bin] = std::min({minimum[bin], left, right});
        maximum[bin] = std::max({maximum[bin], left, right});
      }
      peak = std::max({peak, -minimum[bin], maximum[bin]});
    }
    const float scale = 7.f / std::max(peak, 1.e-5f);
    for (std::size_t bin = 0; bin < wave.size(); ++bin) {
      const int low = std::clamp(int(std::lround(minimum[bin] * scale)), -7, 0);
      const int high = std::clamp(int(std::lround(maximum[bin] * scale)), 0, 7);
      wave[bin] = std::uint8_t((low + 7) * 16 + high + 7);
    }
  }

  // Standardize the corpus descriptors so units like Hz do not swamp MFCCs.
  std::array<double,15> mean{}, scale{};
  for (std::size_t i = 0; i < map.count; ++i)
    for (std::size_t f = 0; f < mean.size(); ++f) mean[f] += corpus[i]->feature[f];
  for (auto &m : mean) m /= map.count;
  for (std::size_t i = 0; i < map.count; ++i)
    for (std::size_t f = 0; f < mean.size(); ++f) {
      const auto d = corpus[i]->feature[f] - mean[f];
      scale[f] += d * d;
    }
  constexpr std::array<double,15> weight {
    .55,.55,.55,.55,.55,.55,.55,.55,.55,.55,.55,.55,1.,1.,.25
  };
  for (std::size_t f = 0; f < mean.size(); ++f)
    scale[f] = weight[f] / std::max(1.e-8, scale[f] / map.count);

  // Spread the anchors throughout the file. FLOW can reach intervening slices.
  const auto count = std::min<std::size_t>(map.count, cellCount);
  std::array<std::uint8_t,cellCount> anchors{};
  for (std::size_t i = 0; i < count; ++i) anchors[i] = (2 * i + 1) * map.count / (2 * count);
  const auto comparing = [&](int feature) {
    return [&, feature](int a, int b) {
      if (corpus[a]->feature[feature] != corpus[b]->feature[feature])
        return corpus[a]->feature[feature] < corpus[b]->feature[feature];
      return a < b;
    };
  };
  const auto place = [&](std::size_t cell, std::uint8_t anchor) {
    map.grid[cell] = map.slices[anchor];
    auto &neighbors = map.neighbors[cell];
    std::iota(neighbors.begin(), neighbors.begin() + map.count, std::uint8_t{0});
    std::array<double, corpusCapacity> distance{};
    for (std::size_t j = 0; j < map.count; ++j)
      for (std::size_t f = 0; f < mean.size(); ++f) {
        const auto d = double(corpus[j]->feature[f]) - corpus[anchor]->feature[f];
        distance[j] += scale[f] * d * d;
      }
    distance[anchor] = -1;
    std::sort(neighbors.begin(), neighbors.begin() + map.count, [&](auto a, auto b) {
      return distance[a] == distance[b] ? a < b : distance[a] < distance[b];
    });
  };
  if (layout.order == Order::timbre) {
    std::sort(anchors.begin(), anchors.begin() + count, comparing(12));
    for (std::size_t row = 0; row < 4; ++row) {
      const auto first = (3 - row) * count / 4;
      const auto last = (4 - row) * count / 4;
      std::sort(anchors.begin() + first, anchors.begin() + last, comparing(13));
      const auto width = last - first;
      for (std::size_t i = 0; i < width; ++i) {
        const auto column = width == 1 ? 3 : i * 7 / (width - 1);
        place(row * 8 + column, anchors[first + i]);
      }
    }
  } else {
    if (layout.order == Order::level)
      std::sort(anchors.begin(), anchors.begin() + count, comparing(14));
    if (layout.order == Order::length)
      std::sort(anchors.begin(), anchors.begin() + count, [&](auto a, auto b) {
        const auto lengthA = corpus[a]->end - corpus[a]->begin;
        const auto lengthB = corpus[b]->end - corpus[b]->begin;
        return lengthA == lengthB ? a < b : lengthA < lengthB;
      });
    for (std::size_t i = 0; i < count; ++i) place(i, anchors[i]);
  }

  if (layout.fill != Fill::empty && count < cellCount) {
    constexpr std::array<float, 8> semitones{3, -3, 5, -5, 7, -7, 12, -12};
    std::array<std::size_t, cellCount> cells{}, copies{};
    std::size_t n = 0, repeated = 0;
    for (std::size_t i = 0; i < cellCount; ++i)
      if (map.grid[i].occupied()) cells[n++] = i;
    for (std::size_t i = 0; i < cellCount; ++i) {
      if (map.grid[i].occupied()) continue;
      std::size_t from = cells[repeated++ % n];
      if (layout.fill == Fill::nearest) {
        const auto distance = [i](std::size_t cell) {
          const int x = int(i % 8) - int(cell % 8), y = int(i / 8) - int(cell / 8);
          return x * x + y * y;
        };
        from = *std::min_element(cells.begin(), cells.begin() + n, [&](auto a, auto b) {
          return distance(a) < distance(b);
        });
      }
      map.grid[i] = map.grid[from];
      map.neighbors[i] = map.neighbors[from];
      const auto interval = semitones[copies[from]++ % semitones.size()];
      map.pitchOffsets[i] = std::exp2(interval / 12.0f) - 1.0f;
      map.filled |= std::uint32_t{1} << i;
    }
  }
  return map;
}
} // namespace s3g_thru_build
