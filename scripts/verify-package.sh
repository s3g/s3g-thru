#!/usr/bin/env bash
set -euo pipefail

repo_dir="$(cd "$(dirname "$0")/.." && pwd)"
archive="${1:-$repo_dir/dist/s3g-thru-module.tar.gz}"
verify_dir="$(mktemp -d /tmp/s3g-thru-package.XXXXXX)"
trap 'rm -rf "$verify_dir"' EXIT

test -f "$archive"
tar -xzf "$archive" -C "$verify_dir"
test -f "$verify_dir/s3g-thru/module.json"
test -f "$verify_dir/s3g-thru/ui.js"
test -f "$verify_dir/s3g-thru/help.json"
test -f "$verify_dir/s3g-thru/dsp.so"
test -f "$verify_dir/s3g-thru/LICENSE"
test -f "$verify_dir/s3g-thru/THIRD_PARTY_NOTICES.md"
test ! -e "$verify_dir/s3g-thru/canvas.js"

file_count="$(find "$verify_dir/s3g-thru" -maxdepth 1 -type f | wc -l | tr -d ' ')"
test "$file_count" = "8"
test -f "$verify_dir/s3g-thru/web_ui.html"
test -s "$verify_dir/s3g-thru/assets/composer/fonts/IBMPlexMono-Regular.ttf"
test -f "$verify_dir/s3g-thru/assets/composer/fonts/OFL.txt"
for helper in bootstrap app format pack protocol catalog live move-pages workspace workspace-model clock sample-view layers-view material-view sample-picker wave-markers sequence-slices process projects warps; do
  test -f "$verify_dir/s3g-thru/assets/composer/$helper.mjs"
  node --check "$verify_dir/s3g-thru/assets/composer/$helper.mjs"
done
test -f "$verify_dir/s3g-thru/assets/composer/composer.css"

entry_count="$(find "$verify_dir" -mindepth 1 -maxdepth 1 -type d | wc -l | tr -d ' ')"
test "$entry_count" = "1"
file "$verify_dir/s3g-thru/dsp.so" | grep -Eq 'ELF 64-bit.*ARM aarch64'
"$repo_dir/scripts/verify-move-abi.sh" "$verify_dir/s3g-thru/dsp.so"
python3 - "$verify_dir/s3g-thru/module.json" <<'PY'
import json
import pathlib
import sys

module = json.loads(pathlib.Path(sys.argv[1]).read_text())
assert module["name"] == "s3g Thru"
assert module["author"] == "s3g"
PY
node --check "$verify_dir/s3g-thru/ui.js"
node "$repo_dir/scripts/stage-ui.mjs" --verify "$verify_dir/s3g-thru"
for helper in midi-map.mjs; do
  test -f "$verify_dir/s3g-thru/$helper"
  node --check "$verify_dir/s3g-thru/$helper"
done
node --input-type=module -e 'await import(process.argv[1])' "file://$verify_dir/s3g-thru/midi-map.mjs"
node "$repo_dir/scripts/validate-help.mjs" "$verify_dir/s3g-thru/help.json"

echo "s3g Thru package verification: PASS"

