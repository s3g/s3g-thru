#!/usr/bin/env bash
set -euo pipefail

repo_dir="$(cd "$(dirname "$0")/.." && pwd)"
test_dir="$(mktemp -d /tmp/s3g-thru-tests.XXXXXX)"
trap 'rm -rf "$test_dir"' EXIT

cxx_bin="${CXX:-clang++}"
common=(
  -std=c++17 -Wall -Wextra -Werror
  -Wno-deprecated-declarations
  -pthread -DS3G_THRU_HOST_TESTING=1
  -I"$repo_dir/include"
  "$repo_dir/src/dsp/thru_module.cpp"
  "$repo_dir/tests/test_thru.cpp"
)

"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -I"$repo_dir/include" \
  "$repo_dir/tests/test_live_waveform.cpp" -o "$test_dir/test-live-waveform"
"$test_dir/test-live-waveform"
"$cxx_bin" -std=c++17 -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined \
  -Wall -Wextra -Werror -I"$repo_dir/include" "$repo_dir/tests/test_live_waveform.cpp" \
  -o "$test_dir/test-live-waveform-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  "$test_dir/test-live-waveform-sanitize"

"$cxx_bin" -O2 "${common[@]}" -o "$test_dir/test-thru"
"$test_dir/test-thru"

"$cxx_bin" -O1 -g -fno-omit-frame-pointer \
  -fsanitize=address,undefined "${common[@]}" \
  -o "$test_dir/test-thru-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  "$test_dir/test-thru-sanitize"

# Scope capture has fixed storage and no effect on rendered audio or saved recipes.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_lfo_scope.cpp" -o "$test_dir/test-lfo-scope"
"$test_dir/test-lfo-scope" "$test_dir/lfo-scope.json"
"$cxx_bin" -std=c++17 -O1 -gline-tables-only -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_lfo_scope.cpp" -o "$test_dir/test-lfo-scope-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-lfo-scope-sanitize"
export S3G_THRU_LFO_SCOPE_FIXTURE="$test_dir/lfo-scope.json"

# Explicit Sequence slices exercise the real audio/Move/MIDI and stored lock paths.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_sequence_slices.cpp" -o "$test_dir/test-sequence-slices"
"$test_dir/test-sequence-slices" "$test_dir/sequence-slices.json"
"$cxx_bin" -std=c++17 -O1 -gline-tables-only -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_sequence_slices.cpp" -o "$test_dir/test-sequence-slices-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-sequence-slices-sanitize"
node "$repo_dir/tests/test_sequence_slices.mjs"
export S3G_THRU_SEQ_SLICES_FIXTURE="$test_dir/sequence-slices.json"

# Slice LFO destinations use the actual event readers, maps and scoped browser path.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_slices_lfo.cpp" -o "$test_dir/test-slices-lfo"
"$test_dir/test-slices-lfo"
"$cxx_bin" -std=c++17 -O1 -gline-tables-only -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_slices_lfo.cpp" -o "$test_dir/test-slices-lfo-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-slices-lfo-sanitize"

# Curated engine and per-hit routes share the real synthesis, persistence and UI paths.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_lfo_expansion.cpp" -o "$test_dir/test-lfo-expansion"
"$test_dir/test-lfo-expansion"
"$cxx_bin" -std=c++17 -O1 -gline-tables-only -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_lfo_expansion.cpp" -o "$test_dir/test-lfo-expansion-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-lfo-expansion-sanitize"
node "$repo_dir/tests/test_lfo_expansion.mjs"

# Browser navigation reuses the real clip mode transition and authored trig path.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_browser_navigation.cpp" -o "$test_dir/test-browser-navigation"
"$test_dir/test-browser-navigation"
"$cxx_bin" -std=c++17 -O1 -gline-tables-only -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_browser_navigation.cpp" -o "$test_dir/test-browser-navigation-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-browser-navigation-sanitize"

# Separate translation unit measures the real module before compression/limiting.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations \
  -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_dsp_transitions.cpp" \
  -o "$test_dir/test-transitions"
S3G_THRU_LOWFORM_FIXTURE="${S3G_THRU_LOWFORM_FIXTURE:-$test_dir/lowform.json}" S3G_THRU_PARTIALS_FIXTURE="$test_dir/partials.json" S3G_THRU_RESON_FIXTURE="$test_dir/reson.json" S3G_THRU_NOISE_FIXTURE="$test_dir/noise.json" S3G_THRU_FM_FIXTURE="$test_dir/fm.json" S3G_THRU_SCANNED_FIXTURE="$test_dir/scanned.json" S3G_THRU_SEQ_SOUND_FIXTURE="$test_dir/seq-sound.json" S3G_THRU_TABLE_FIXTURE="$test_dir/table.json" S3G_THRU_PLAYBACK_FIXTURE="$test_dir/playback.json" S3G_THRU_LFO_FIXTURE="$test_dir/lfos.json" S3G_THRU_SYNTH_TYPES_FIXTURE="$test_dir/synth-types.json" S3G_THRU_SYNTH_FIXTURE="$test_dir/spline.json" S3G_THRU_SOURCE_KIND_FIXTURE="$test_dir/sources.json" S3G_THRU_PATH_FIXTURE="$test_dir/paths.json" S3G_THRU_UNIT_FIXTURE="$test_dir/unit.json" S3G_THRU_GENERATOR_FIXTURE="$test_dir/generator.json" S3G_THRU_SEQUENCE_FIXTURE="$test_dir/sequence.json" S3G_THRU_GLIDE_FIXTURE="$test_dir/layers-glide.json" S3G_THRU_PROJECT_FIXTURE="$test_dir/portable.thru" S3G_THRU_EDITOR_FIXTURE="$test_dir/layers-editor.json" "$test_dir/test-transitions"
python3 "$repo_dir/tests/test_project_format.py" "$test_dir/portable.thru"
"$cxx_bin" -std=c++17 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations \
  -pthread -DS3G_THRU_HOST_TESTING=1 -fno-omit-frame-pointer -fsanitize=address,undefined \
  -I"$repo_dir/include" "$repo_dir/tests/test_dsp_transitions.cpp" \
  -o "$test_dir/test-transitions-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  "$test_dir/test-transitions-sanitize"

S3G_THRU_LOWFORM_FIXTURE="${S3G_THRU_LOWFORM_FIXTURE:-$test_dir/lowform.json}" S3G_THRU_PARTIALS_FIXTURE="$test_dir/partials.json" S3G_THRU_RESON_FIXTURE="$test_dir/reson.json" S3G_THRU_NOISE_FIXTURE="$test_dir/noise.json" S3G_THRU_FM_FIXTURE="$test_dir/fm.json" S3G_THRU_SCANNED_FIXTURE="$test_dir/scanned.json" S3G_THRU_SEQ_SOUND_FIXTURE="$test_dir/seq-sound.json" S3G_THRU_TABLE_FIXTURE="$test_dir/table.json" S3G_THRU_PLAYBACK_FIXTURE="$test_dir/playback.json" S3G_THRU_LFO_FIXTURE="$test_dir/lfos.json" S3G_THRU_SYNTH_TYPES_FIXTURE="$test_dir/synth-types.json" S3G_THRU_SYNTH_FIXTURE="$test_dir/spline.json" S3G_THRU_SOURCE_KIND_FIXTURE="$test_dir/sources.json" S3G_THRU_PATH_FIXTURE="$test_dir/paths.json" S3G_THRU_UNIT_FIXTURE="$test_dir/unit.json" S3G_THRU_GENERATOR_FIXTURE="$test_dir/generator.json" S3G_THRU_SEQUENCE_FIXTURE="$test_dir/sequence.json" S3G_THRU_GLIDE_FIXTURE="$test_dir/layers-glide.json" S3G_THRU_EDITOR_FIXTURE="$test_dir/layers-editor.json" node "$repo_dir/tests/test_ui.mjs" "$repo_dir/src/ui.js"
# Layers UI replay uses the real bounded snapshots and actual tick/cache path.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_layers_ui_poll.cpp" -o "$test_dir/test-layers-ui-poll"
"$test_dir/test-layers-ui-poll" "$test_dir/layers-ui-poll.json"
S3G_THRU_LAYERS_POLL_FIXTURE="$test_dir/layers-ui-poll.json" node "$repo_dir/tests/test_ui.mjs" "$repo_dir/src/ui.js"
"$cxx_bin" -std=c++17 -O1 -gline-tables-only -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -fno-omit-frame-pointer -fsanitize=address,undefined -I"$repo_dir/include" "$repo_dir/tests/test_layers_ui_poll.cpp" -o "$test_dir/test-layers-ui-poll-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-layers-ui-poll-sanitize"
# Browser/Manager stability: cheap polling, context ownership and edit rejection.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_release_stability.cpp" -o "$test_dir/test-release-stability"
"$test_dir/test-release-stability"
"$cxx_bin" -std=c++17 -O1 -gline-tables-only -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -fno-omit-frame-pointer -fsanitize=address,undefined -I"$repo_dir/include" "$repo_dir/tests/test_release_stability.cpp" -o "$test_dir/test-release-stability-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-release-stability-sanitize"
# RIFF metadata editing never rewrites or converts the audio payload.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -I"$repo_dir/include" "$repo_dir/tests/test_wave_markers.cpp" -o "$test_dir/test-wave-markers"
"$test_dir/test-wave-markers"
"$cxx_bin" -std=c++17 -O1 -gline-tables-only -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Werror -I"$repo_dir/include" "$repo_dir/tests/test_wave_markers.cpp" -o "$test_dir/test-wave-markers-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-wave-markers-sanitize"
node "$repo_dir/tests/test_wave_markers.mjs"

# Library/upload loading uses the native decoder, lane handoff and retained clip data.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_browser_samples.cpp" -o "$test_dir/test-browser-samples"
"$test_dir/test-browser-samples"
"$cxx_bin" -std=c++17 -O1 -gline-tables-only -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -fno-omit-frame-pointer -fsanitize=address,undefined -I"$repo_dir/include" "$repo_dir/tests/test_browser_samples.cpp" -o "$test_dir/test-browser-samples-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-browser-samples-sanitize"
node "$repo_dir/tests/test_browser_samples.mjs"

# Authored marker regions share the existing event readers and fixed persistence layout.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_region_sources.cpp" -o "$test_dir/test-region-sources"
"$test_dir/test-region-sources"
"$cxx_bin" -std=c++17 -O1 -gline-tables-only -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_region_sources.cpp" -o "$test_dir/test-region-sources-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-region-sources-sanitize"

# Clip timeline/recording uses the actual serialized Move control and audio paths.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_workspace.cpp" -o "$test_dir/test-workspace"
"$test_dir/test-workspace"
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_browser_tools.cpp" -o "$test_dir/test-browser-tools"
"$test_dir/test-browser-tools"
"$cxx_bin" -std=c++17 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -fno-omit-frame-pointer -fsanitize=address,undefined -I"$repo_dir/include" "$repo_dir/tests/test_workspace.cpp" -o "$test_dir/test-workspace-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-workspace-sanitize"
"$cxx_bin" -std=c++17 -O1 -gline-tables-only -Wall -Wextra -Werror -Wno-deprecated-declarations -pthread -DS3G_THRU_HOST_TESTING=1 -fno-omit-frame-pointer -fsanitize=address,undefined -I"$repo_dir/include" "$repo_dir/tests/test_browser_tools.cpp" -o "$test_dir/test-browser-tools-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 "$test_dir/test-browser-tools-sanitize"
node "$repo_dir/tests/test_workspace.mjs"
# Browser composition uses the real clip serializer and audio preparation path.
"$cxx_bin" -std=c++17 -O2 -Wall -Wextra -Werror -Wno-deprecated-declarations \
  -pthread -DS3G_THRU_HOST_TESTING=1 -I"$repo_dir/include" "$repo_dir/tests/test_composer.cpp" \
  -o "$test_dir/test-composer"
THRU_COMPOSER_FIXTURE="$test_dir/native.thrupack" "$test_dir/test-composer"
THRU_COMPOSER_FIXTURE="$test_dir/native.thrupack" node "$repo_dir/tests/test_composer.mjs"
"$cxx_bin" -std=c++17 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations \
  -pthread -DS3G_THRU_HOST_TESTING=1 -fno-omit-frame-pointer -fsanitize=address,undefined \
  -I"$repo_dir/include" "$repo_dir/tests/test_composer.cpp" -o "$test_dir/test-composer-sanitize"
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  "$test_dir/test-composer-sanitize"
node "$repo_dir/tests/test_composer_protocol.mjs"
node "$repo_dir/tests/test_composer_live.mjs"
node "$repo_dir/scripts/generate-composer-pages.mjs" --check
node "$repo_dir/scripts/generate-composer-catalog.mjs" --check
node "$repo_dir/scripts/generate-composer-schema.mjs" --check
node "$repo_dir/tests/test_e16.mjs"
node "$repo_dir/tests/test_e16_remote.mjs"
node "$repo_dir/tests/test_e16_nrpn.mjs"
node "$repo_dir/tests/test_e16_native_feedback.mjs"
node "$repo_dir/controllers/oxi-e16/generate-remote-scene.mjs" --check
node "$repo_dir/controllers/oxi-e16/generate-layout.mjs" --check
node "$repo_dir/controllers/oxi-e16-monolit/generate-scene.mjs" --check
node "$repo_dir/scripts/generate-custom-midi.mjs" --check
node "$repo_dir/scripts/generate-sequence-locks.mjs" --check
node "$repo_dir/scripts/generate-midi.mjs" --check
node "$repo_dir/scripts/generate-lfo-destinations.mjs" --check
node "$repo_dir/scripts/generate-midi-ui.mjs" --check
node "$repo_dir/scripts/validate-help.mjs"

set_dir="$test_dir/set data"
set_archive="$test_dir/exported set.tar.gz"
mkdir -p "$set_dir/captures" "$set_dir/project-data/test/captures"
touch "$set_dir/thru-state.json" "$set_dir/thru-clips.bin" \
  "$set_dir/thru-state.json.bak" "$set_dir/thru-clips.bin.bak" \
  "$set_dir/thru-midi-maps.bin" "$set_dir/thru-midi-maps.bin.bak" \
  "$set_dir/thru-lane-1.wav" "$set_dir/captures/t0000000001-c01-l1-input.wav" \
  "$set_dir/captures/unfinished.wav.tmp" "$set_dir/thru-active-project.txt" \
  "$set_dir/project-data/test/captures/portable.wav"
"$repo_dir/scripts/export-set.sh" "$set_dir" "$set_archive"
archive_entries="$(tar -tzf "$set_archive")"
grep -qx 'thru-state.json' <<<"$archive_entries"
grep -qx 'thru-clips.bin' <<<"$archive_entries"
grep -qx 'thru-state.json.bak' <<<"$archive_entries"
grep -qx 'thru-clips.bin.bak' <<<"$archive_entries"
grep -qx 'thru-midi-maps.bin' <<<"$archive_entries"
grep -qx 'thru-midi-maps.bin.bak' <<<"$archive_entries"
grep -qx 'thru-active-project.txt' <<<"$archive_entries"
grep -qx 'project-data/test/captures/portable.wav' <<<"$archive_entries"
grep -qx 'thru-lane-1.wav' <<<"$archive_entries"
grep -qx 'captures/t0000000001-c01-l1-input.wav' <<<"$archive_entries"
if grep -q '\.tmp$' <<<"$archive_entries"; then
  echo "set export included a temporary file" >&2
  exit 1
fi
if "$repo_dir/scripts/export-set.sh" "$set_dir" "$set_archive" >/dev/null 2>&1; then
  echo "set export overwrote an existing archive" >&2
  exit 1
fi

echo "s3g Thru host and sanitizer tests: PASS"

