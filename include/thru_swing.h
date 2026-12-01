#pragma once
#include <algorithm>
#include <cmath>

// One unit is a subdivision. Keep each pair's total time unchanged.
// floor() also handles negative microtime before the first step correctly.
namespace s3g_thru_swing {
inline double amount(double value) { return std::clamp(value, .5, .75); }
inline double warp(double phase, double value) {
  const double swing = amount(value);
  if (swing == .5) return phase;
  const double pair = 2 * std::floor(phase / 2), x = phase - pair;
  return pair + (x < 1 ? x * 2 * swing : 2 * swing + (x - 1) * 2 * (1 - swing));
}
inline double unwarp(double phase, double value) {
  const double swing = amount(value);
  if (swing == .5) return phase;
  const double pair = 2 * std::floor(phase / 2), x = phase - pair;
  return pair + (x < 2 * swing ? x / (2 * swing) : 1 + (x - 2 * swing) / (2 * (1 - swing)));
}
// A partial final pair is normalized locally so any clip length retains its
// exact endpoint. Earlier pairs keep the same groove and total duration.
inline double clip(double time, double duration, double subdivision, double value, bool inverse) {
  if (amount(value) == .5 || !(duration > 0) || !(subdivision > 0)) return time;
  time = std::clamp(time, 0., duration);
  const double tail = 2 * subdivision * std::floor(duration / (2 * subdivision));
  if (time >= tail && duration > tail) {
    const double length = (duration - tail) / subdivision;
    const double mapped = warp(length, value);
    const double x = (time - tail) / subdivision;
    return tail + (inverse ? unwarp(x * mapped / length, value) : warp(x, value) * length / mapped) * subdivision;
  }
  return (inverse ? unwarp(time / subdivision, value) : warp(time / subdivision, value)) * subdivision;
}
}
