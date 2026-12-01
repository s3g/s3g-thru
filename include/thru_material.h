#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace s3g_thru_material {
inline constexpr int mode = 7;
inline constexpr std::size_t cellCount = 32;
struct Cell {
    float start = 0, end = 0;
    bool occupied() const { return end > start; }
};
using Grid = std::array<Cell, cellCount>;
inline constexpr std::size_t corpusCapacity = 128;
inline constexpr std::size_t waveformBins = 63;
enum class Order : std::uint8_t { timbre, level, length, source };
enum class Fill : std::uint8_t { empty, nearest, cycle };
struct Layout {
    Order order = Order::timbre;
    Fill fill = Fill::empty;
    bool operator==(Layout other) const { return order == other.order && fill == other.fill; }
    bool operator!=(Layout other) const { return !(*this == other); }
};
inline bool validLayout(unsigned order, unsigned fill) {
    return order <= unsigned(Order::source) && fill <= unsigned(Fill::cycle);
}
struct Arrangement {
    Grid grid{};
    std::array<float, cellCount> pitchOffsets{}; // Ratio delta from unity, zero for anchors.
    std::array<Cell, corpusCapacity> slices{};
    std::array<std::array<std::uint8_t, waveformBins>, corpusCapacity> waveforms{};
    // Ordered by increasing descriptor distance, with the anchor first.
    std::array<std::array<std::uint8_t, corpusCapacity>, cellCount> neighbors{};
    std::uint32_t filled = 0; // Grid coordinates, top row first.
    std::uint16_t count = 0;
};

// The unused fields retain the FLW1 on-disk and portable clip layout.
struct Settings {
    int play = 0, rate = 4, spread = 20, join = 12;
};
inline bool valid(Settings s) {
    return s.play >= 0 && s.play <= 1 && s.rate >= 0 && s.rate <= 5
        && s.spread >= 0 && s.spread <= 100 && s.join >= 2 && s.join <= 64;
}

struct Cursor {
    int focus = -1, selectedFocus = -1, slice = -1, prior = -1;
    float pressure = 0;
    float pitchRatio = 1.0f;
    std::uint32_t random = 1;
    std::uint64_t nextPulse = 0;

    void select(const Arrangement& map, int spread) {
        const auto& nearby = map.neighbors[focus];
        int next = nearby[0];
        if (focus == selectedFocus && map.count > 1) {
            const float base = float(spread) * .01f;
            const float reach = base + (1 - base) * pressure;
            const int choices = 1 + int(reach * reach * (map.count - 1) + .5f);
            if (choices > 1) {
                random = 1664525u * random + 1013904223u;
                const int start = int((random >> 8) % std::uint32_t(choices));
                for (int n = 0; n < choices; ++n) {
                    const int candidate = nearby[(start + n) % choices];
                    if (candidate != slice && (choices < 3 || candidate != prior)) {
                        next = candidate;
                        break;
                    }
                }
            }
        }
        prior = slice;
        slice = next;
        pitchRatio = 1.0f + map.pitchOffsets[focus];
        selectedFocus = focus;
    }
};

struct VoiceSource {
    int lane = -1, clip = -1;
    std::uint64_t revision = 0, project = 0;
    bool legato = false;
    Cursor cursor{};
};

struct SourceView {
    const Arrangement* map = nullptr;
    Cursor* cursor = nullptr;
    int spread = 0;
    bool advance = false;
    explicit operator bool() const { return map && cursor; }
    float pitch() const { return cursor ? cursor->pitchRatio : 1.0f; }
    Cell current() const { return map->slices[cursor->slice]; }
    void select(bool next = true) const {
        if (cursor->slice < 0 || (advance && next))
            cursor->select(*map, spread);
    }
};

// The Move note grid numbers its rows from the bottom. Material's displayed
// map and stored cells always run from the upper left.
inline constexpr int gridIndex(int pad) { return (3 - pad / 8) * 8 + pad % 8; }
}
