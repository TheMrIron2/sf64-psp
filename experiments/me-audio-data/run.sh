#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."

out=build/experiments/me-audio-data
export PSPLINK_HOSTFS=$out/hostfs
export PACE_BUILD=${AUDIO_DATA_BUILD:-$out/timing}
export PSPSH=experiments/me-mixer/pspsh.sh
label=${1:?Specify a fresh capture label}
shift
(( $# > 0 ))
campaign=build/experiments/frame-pacing/captures/$label
[[ ! -e $campaign ]]

collect() {
    local file=$1
    local marker=$2
    for attempt in {1..20}; do
        if [[ -s $PSPLINK_HOSTFS/$file ]] && rg -q "$marker" "$PSPLINK_HOSTFS/$file"; then
            mv "$PSPLINK_HOSTFS/$file" "$capture/$file"
            return
        fi
        sleep 1
    done
    printf 'Missing complete %s for %s\n' "$file" "$capture" >&2
    return 1
}

for arm in "$@"; do
    flags=$((16809984 | (1 << 30)))
    scene=B
    expected=1
    case "$arm" in
        census) ((flags |= 1 << 17)) ;;
        census-zoness) ((flags |= 1 << 17)); scene=Z ;;
        baseline) ;;
        pcm) ((flags |= 1 << 18)) ;;
        lookup) ((flags |= (1 << 18) | (1 << 20))) ;;
        clean-ddr) ((flags |= 1 << 21)) ;;
        clean-pcm) ((flags |= (1 << 18) | (1 << 21))) ;;
        pcm-4by3) ((flags |= (1 << 18) | 4)) ;;
        pcm-zoness) ((flags |= 1 << 18)); scene=Z ;;
        baseline-zoness) scene=Z ;;
        reverb) ((flags |= 1 << 19)) ;;
        reverb-4by3) ((flags |= (1 << 19) | 4)) ;;
        pcm-audit) ((flags |= (1 << 18) | (1 << 28) | (1 << 29))); expected=2 ;;
        reverb-audit) ((flags |= (1 << 19) | (1 << 28) | (1 << 29))); expected=2 ;;
        *) printf 'Unknown audio data arm %s\n' "$arm" >&2; exit 2 ;;
    esac
    mode=$scene$flags
    capture=$campaign/$mode
    for file in mixer-resident.done audio-data-census.csv audio-data.done; do
        if [[ -f $PSPLINK_HOSTFS/$file ]]; then mv "$PSPLINK_HOSTFS/$file" "$out/prior-$label-$mode-$file"; fi
    done
    bash experiments/frame-pacing/run.sh "$label" "$mode"
    collect mixer-resident.done '^complete=1$'
    for field in imports exports requests acks; do
        rg -q "^$field=$expected$" "$capture/mixer-resident.done"
    done
    rg -q '^stale=0$' "$capture/mixer-resident.done"
    rg -q '^mode=1$' "$capture/mixer-resident.done"
    rg -q '^error=0$' "$capture/mixer-resident.done"
    if [[ $arm == census* ]]; then
        collect audio-data-census.csv '^# complete count='
        head -1 "$capture/audio-data-census.csv"
    else
        collect audio-data.done '^complete=1$'
        cat "$capture/audio-data.done"
    fi
done
