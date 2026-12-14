#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
label=${1:-fixed}
specs=()
for scene in B A; do
    for mode in ref:0:0 large:6144:0 medium:512:0 small:256:0 byte:0:1; do
        specs+=("$label-${mode%%:*}:$scene:0:${mode#*:}")
    done
done
bash experiments/audio-assets/run.sh final "${specs[@]}" \
    "$label-large-byte:B:0:6144:1" "$label-2m:B:0:2048:0" \
    "$label-meteo-ref:B:101:0:0" "$label-meteo:B:101:6144:0" \
    "$label-zoness-ref:B:108:0:0" "$label-zoness:B:108:6144:0" \
    "$label-scalar-ref:B:0:0:2" "$label-scalar:B:0:6144:2" \
    "$label-switch:B:0:6144:4" "$label-transition:B:0:6144:16" \
    "$label-sync-ref:B1:0:0:0" "$label-sync:B1:0:6144:0" "$label-fallback:B:0:6144:8"
