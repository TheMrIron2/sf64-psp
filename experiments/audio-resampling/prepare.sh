#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
base=ecb0306450fdef94cb40670f49237d9f5f722307
root=$PWD
out=$root/build/experiments/audio-resampling
tree=$out/tree
mkdir -p "$out"
mkdir "$tree"
git archive "$base" Makefile include src experiments | tar -xf - -C "$tree"
# Preserve exact bytes of hash checked campaign inputs
git ls-files -z include/PR src/engine src/overlays | xargs -0 cp --parents -t "$tree"
cp include/mods.h "$tree/include/"
git rev-parse "$base" > "$out/source-head.txt"
sha256sum include/mods.h > "$out/local.sha256"
cd "$tree"
ln -s "$root"/{assets,bin,lib,tests,scripts,tools,baserom,baserom.us.rev1.uncompressed.z64} .
ln -s "$root/src/assets" src/assets
mv include/assets include/tracked-assets
ln -s "$root/include/assets" include/assets
ln -s "$root/experiments/audio-resampling" experiments/
mkdir -p build/experiments/{native-bolse,audio-assets,frame-pacing}
cp -r "$root/build/experiments/native-bolse/manual-gen" build/experiments/native-bolse/
ln -s "$root/build/experiments/frame-pacing/captures" build/experiments/frame-pacing/
ln -s "$root"/build/experiments/audio-assets/{coverage.csv,offsets.txt,all.pcm} build/experiments/audio-assets/
ln -s "$out/hostfs" build/experiments/audio-assets/qualification
mkdir -p "$out/hostfs"
