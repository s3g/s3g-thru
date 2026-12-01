#pragma once
#include "thru_synth_source.h"
#include "thru_material.h"
#include <array>
#include <functional>
namespace s3g_thru_build {
// Offline-only API. No Eigen or FluCoMa implementation enters the audio TU.
struct Segment {
  std::size_t begin = 0, end = 0;
  std::array<float, 15> feature{}; // MFCC 1..12, centroid, flatness, RMS dB.
};
struct AnalysisOptions {
  float sensitivity = .5f, minimumMs = 30, maximumMs = 500, preRollMs = 3;
};
using Cancel = std::function<bool()>;
using Progress = std::function<void(unsigned)>;
std::vector<Segment> analyse(const s3g_thru_synth::SourceAudio &,
                             const AnalysisOptions &, const Cancel &,
                             const Progress &, bool describe = true);
// Called on the worker with a copied lane. The audio thread consumes only
// the fixed-size boundaries and neighbor indices.
s3g_thru_material::Arrangement arrangeMaterial(const s3g_thru_synth::SourceAudio &,
                                       const Cancel &,
                                       s3g_thru_material::Layout = {});
} // namespace s3g_thru_build
