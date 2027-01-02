# Corneria graphics trials

Use the [adaptive audio fixture](../corneria-me.md#first-completion-check-by-command-count)
for every run, including the control. The original control was the
`first-slow` capture at `2dc182b6`. The trials reused its source snapshot,
local settings, libraries and build command. Use the same version string
across builds to avoid changing unrelated inputs.

Start each trial with an independent copy of the current snapshot.
Apply one patch only, then use the unified build command printed when
preparing the snapshots. For example, from the project root run

```sh
root=/tmp/sf64-corneria-me-ab/current
python3 experiments/frame-pacing/me-first-check.py prepare "$root"
git -C "$root" apply "$PWD/experiments/frame-pacing/corneria-gu/cursor.patch"
```

- `cursor.patch` advances the GU command pointer locally and stores it
  once per draw. It keeps publication every eight draws.
- `rotate.patch` skips zero-angle application and feeds the VFPU sine
  and cosine directly into the aligned row rotation for angles up to
  eight pi in magnitude. Other inputs use the existing trigonometry.
- `pixels.patch` indexes texture slots by the source pixel pointer,
  checking all other fields after bucket selection. Retired entries
  remain linked for refresh until released. The trial also skips the
  frame-start retirement scan when no ordinary releases are pending.
  The insertion helper occupies the replaced lookup function's slot.

Create the empty `cm-backoff` marker in the HostFS root before each
launch. Use fresh saves, reset PSPLink between trials and follow the
capture procedure above. Keep the PRX and settings in each directory.
Run the report from the project root.

```sh
bench=build/experiments/psplink-mist/corneria-me
python3 experiments/frame-pacing/corneria-gu/report.py "$bench/first-slow" \
    "$bench/gu-cursor-slow" "$bench/gu-rotate-slow" "$bench/gu-pixels-slow"
```

See the [hardware results](../../../docs/optimisation.md#corneria-graphics-trials).
