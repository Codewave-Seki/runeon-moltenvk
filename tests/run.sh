#!/usr/bin/env bash
# Builds the probe and runs it against a libMoltenVK.dylib, by default the one that scripts/build.sh made, on every
# architecture that the dylib and this machine have. Prints PASS or FAIL per check, and exits with 0 only if all passed.
# The draws run without and with Metal's validation layers. usage: tests/run.sh [dylib]
# The Vulkan headers come from the build tree; VULKAN_INCLUDE selects others.

set -euo pipefail

# shellcheck source=../scripts/common.sh
source "$(dirname "${BASH_SOURCE[0]}")/../scripts/common.sh"

load_manifests
require_command clang++
require_command perl
tree="$work_root/build/$patch_set_id"
dylib="${1:-$tree/Package/Release/MoltenVK/dynamic/dylib/macOS/libMoltenVK.dylib}"
include="${VULKAN_INCLUDE:-$tree/External/Vulkan-Headers/include}"
require_file "$dylib"
require_file "$include/vulkan/vulkan.h"

out="$(mktemp -d "${TMPDIR:-/tmp}/moltenvk-probe.XXXXXX")"
trap 'rm -rf "$out"' EXIT
failed=0
ran=0

# usage: run <description> [VAR=value...] <probe arguments...>
run() {
  local description="$1" status=0
  shift
  printf -- '--- %s: %s\n' "$arch" "$description"
  # Each run starts with an empty Metal shader cache of its own, never the user's.
  rm -rf "$out/metal" && mkdir "$out/metal"
  perl -e 'alarm shift; exec @ARGV or exit 127' 300 env PROBE_METAL_SHADER_CACHE="$out/metal" "$@" 2>"$out/log" || status=$?
  if [[ $status -ne 0 ]]; then
    printf 'FAIL  exit status %s (142 is the time limit); last messages:\n' "$status"
    tail -n 15 "$out/log"
    failed=1
  fi
}

for arch in arm64 x86_64; do
  lipo "$dylib" -verify_arch "$arch" && arch "-$arch" /usr/bin/true 2>/dev/null \
    || { printf -- '--- %s: skipped\n' "$arch"; continue; }
  ran=1
  probe="$out/probe-$arch"
  clang++ -std=c++17 -Wall -O1 -arch "$arch" -I "$include" "$repo_root/tests/probe.cpp" -framework CoreFoundation -o "$probe"

  run "draws" "$probe" "$dylib" draw
  run "draws, API validation" MTL_DEBUG_LAYER=1 "$probe" "$dylib" draw
  run "draws, API and shader validation" MTL_DEBUG_LAYER=1 MTL_SHADER_VALIDATION=1 MTL_SHADER_VALIDATION_ABORT_ON_FAULT=1 "$probe" "$dylib" draw
  run "draws, attributes from a vertex buffer, API and shader validation" MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER=1 MTL_DEBUG_LAYER=1 MTL_SHADER_VALIDATION=1 MTL_SHADER_VALIDATION_ABORT_ON_FAULT=1 "$probe" "$dylib" draw
  run "draws, vertex buffer variable not 1" MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER=2 "$probe" "$dylib" draw
  run "null pipelines, API validation" MTL_DEBUG_LAYER=1 "$probe" "$dylib" null
  # MVK_FIX_MISSING_VERTEX_ATTRIBUTES=0 also turns off the vertex buffer reads that the other variable turns on.
  run "switches off" MVK_FIX_COLOR_ATTACHMENT_TYPES=0 MVK_FIX_MISSING_VERTEX_ATTRIBUTES=0 MVK_FIX_MISSING_VERTEX_OUTPUTS=0 MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER=1 "$probe" "$dylib" off
  run "write a cache" "$probe" "$dylib" write "$out/lz4"
  run "write a cache, compression off" MVK_CONFIG_SHADER_COMPRESSION_ALGORITHM=0 "$probe" "$dylib" write "$out/plain"
  run "read a cache" "$probe" "$dylib" read "$out/lz4"
  run "read a cache that is not compressed" "$probe" "$dylib" read "$out/plain"
  run "pipeline cache identity" "$probe" "$dylib" identity "$out/lz4"
  run "read a compressed cache, compression off" MVK_CONFIG_SHADER_COMPRESSION_ALGORITHM=0 "$probe" "$dylib" read "$out/lz4"
  run "compile stored shaders on first use" "$probe" "$dylib" defer "$out/lz4"
  run "read a cache saved before use" "$probe" "$dylib" read "$out/lz4.saved"
  run "read a cache merged before use" "$probe" "$dylib" read "$out/lz4.merged"
  run "compile stored shaders on several threads" MallocPreScribble=1 MallocScribble=1 "$probe" "$dylib" parallel "$out/lz4"
  run "macro-specialized stored shaders on several threads, API and shader validation" MTL_DEBUG_LAYER=1 MTL_SHADER_VALIDATION=1 MTL_SHADER_VALIDATION_ABORT_ON_FAULT=1 "$probe" "$dylib" macro
  run "destroy a cache read and never used" MallocPreScribble=1 MallocScribble=1 "$probe" "$dylib" destroy "$out/lz4"
  run "a stored shader that fails to compile" MVK_CONFIG_SHADER_COMPRESSION_ALGORITHM=0 "$probe" "$dylib" fail
done

if [[ $ran -eq 0 ]]; then printf 'FAIL  no architecture could run\n'; failed=1; fi
if [[ $failed -eq 0 ]]; then printf 'all checks passed\n'; else printf 'some checks FAILED\n'; fi
exit "$failed"
