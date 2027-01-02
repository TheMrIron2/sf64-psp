Rules for optimising PSP code for Star Fox 64.

See [code layout](code-layout.md) for why the order of functions matters and how
to update it.

See [tidying the display list](display-list-tidy.md) for how repeated state is
removed before rendering.

See [GE utilisation](ge-utilisation.md) for which hardware features the renderer
uses, which are left and the order to take them in.

## Measuring 222 MHz presentation

Start with the [presentation campaign](presentation.md) and the earlier
[memory investigation](memory-architecture.md). Native GU queues a completed
image for the next refresh and draws into a third color surface. Count
generations observed at VBlank alongside swap returns. Earlier actor builds
coupled the clock and a one-VI interpolation shift. The fixture now uses
bit 24 for 222/111, bit 25 for that shift, bit 29 for the immediate control
and bit 30 to skip framebuffer copies during timing runs.

[Parallel rendering experiments](parallel-rendering.md) found a small
repeatable benefit from preparing whole dynamic water packets during
simulation. Matrix batches often reached first use before completion.
Measure simulation through Fresh ready, Replay cost and actual VBlank
selection together. Account for the active audio block size at admission.

On Macbeth, [the aspect ratio controls](parallel-rendering.md#macbeth-and-aspect-ratio)
show more CPU clipping in 4:3 even though widescreen issues four more
ground lists. Check the effective GU viewport and active scissor before
rejecting retained geometry. For GE sampling, match the stall pointer
alias to the GE address. An uncached pointer hid every sampled stall.

Investigate exceptional frames inside their command source. Macbeth's
tick 596 effects spike included a 26.8 ms conversion of a 128 KiB atlas.
The GU startup path now prepares that immutable atlas directly in resident
swizzled form. Recheck first use and cache churn separately. See the
[Macbeth measurements](presentation.md#macbeth-fire-and-smoke).

For sustained load see the [222 MHz workload measurements](/codex/workload-222.md).
Check which retained spans miss after a dynamic texture changes. A hit can
skip material commands, so the next miss should restore only the pending
range. Count compatibility draws and measure the work per draw before
increasing the coverage of a native path.

Since `75a4c28c`, full GU and unified builds use scratchpad execution
automatically with the pinned layout. The old `SCRATCHPAD` flag is gone.
Configurations that disable pinning use RAM. Check the packed image and
the live targets when switching instrumentation.

Count parts before geometry when an actor is slow. Aquas Sculpins drew 4.5
triangles for each matrix, bounds test and draw. [Skinned actors](skinned-actors.md)
gives the GE all limbs as bone weights and raised Aquas from 39 to 49
presentations a second. The same page covers how editing a source file can
silently drop reviewed meshes.

## Graphics quality policy

Fast is the primary development and experimentation target for renderer optimisation.

Accurate is intended to preserve original rendering semantics, not the original N64 command-processing implementation.

Optimisations that preserve rendering semantics should ultimately be shared between Accurate and Fast. Examples include redundant state elimination, batching, caching, equivalent geometry preparation and native submission.

Optimisations that intentionally relax numerical or visual precision must remain conditional on Fast mode.

During development, classify new optimisations as:
- Semantically equivalent.
- Intentional approximation.
- Equivalence not yet established.

Do not duplicate renderer implementations unnecessarily. Prefer shared infrastructure with quality-dependent behaviour only where rendering semantics differ.

Continue prioritising Fast development for now. A subsequent dedicated qualification pass will promote proven equivalent optimisations into the shared GU path.

Retain compatibility fallbacks and validate promoted capabilities on physical hardware.

## OOT gap audit — October 2026

The [current-head comparison](OOT_PSP_OPTIMISATION_GAP_AUDIT.md) recommends a
game-matrix census and a narrow scalar ME ADPCM MADD trial, not another texture
policy. Recent Corneria reservation work is small and allocation reuse leaves
decode/writeback traffic intact. Renderer VFPU support does not cover engine
matrices; the linked calculation stack is not 16-byte aligned, so charge staging
before reusing the aligned n64psp multiply. OOT keeps scalar ADPCM predictor sums
in integer HI/LO while current SF64 emits repeated MULT/MFLO; preserve exact
low-32-bit semantics and distinguish this from rejected VME ADPCM. Neither lead
has a new SF64 hardware result. SF64 already has independent audio production
and hardware SRC; OOT's deeper ME command construction is deferred.

The [matrix census](oot_matrix_census.md) counts source entries rather than
symbol calls: Allegrex splits Mult and inlines some operations into angle and
LookAt helpers. Count NEW copies separately from APPLY work, and keep partial
capture scopes visible. GAME_UPDATE includes DRAW_GENERATION; their wall times
and thread run-clock windows must not be added together. Census off/on retains
diagnostic call sites and cannot establish clean release savings.

The [ten-scene hardware review](matrix_census_hardware_review.md) confirms only
one fully aligned engine Mult per gameplay generation and strong NoTranslate
frequency in Corneria/Zoness. Titania's roughly 2,071 translated Vec3 calls per
update support investigating its duplicated 1,024-pixel wheel rotation first.
Keep both chain scrolls. GU's `texture upload` timer mostly counts texture binds,
not pixel uploads; converted-cache counts mix CI4/IA8/IA16. Approximate lighting
must compensate model scale and preserve the matrix used for positions.

The [Titania wheel A/B](titania_wheel_ab.md) now compares two passes with one in
a single GU executable. Keep both scrolls and latch selection before Game_Update.
Use its coarse update timer and eligibility count; the GFX timer excludes wheel
update work. Host equality and preserved GU reservations pass. On 14 October
the owner reports E=30–32, no visual discrepancies and a possible small gain;
manual timing windows cannot be matched usefully in the advancing level. Keep
the saving unquantified and do not demand more of the same manual comparison.
The owner approved promotion on 14 October. Production removes only the duplicate
call, preserving both scrolls and Macbeth; the A/B flag, controls and timers are
removed. The clean production regression passes 4,204 exact host comparisons.
Paused or boss-active windows were controls.

The next [texture residency census](texture_residency_census.md) records source
format and final PSM separately. Seed residency from warm cache allocations at
the first recorded task, include retired storage until freed, and do not count
mutable refresh as a new allocation. Track simultaneous aggregate peaks rather
than adding cohort peaks. The [six-sweep review](texture_census_hardware_review.md)
finds only slot-pressure evictions, no RAM fallback or allocation failure, and
IA8 decode averaging at most 4.43 microseconds per task. That motivated the
IA8 memory/sampling trial reviewed below. Old hardware upload-byte counters
assume four bytes per texel; use final-upload payloads.
Retained meshes also leave source command counts incomplete; use tagged times
with their coverage limit rather than source command fractions.

The 192-slot trial is closed: fewer evictions did not establish a clean hardware
performance benefit, so 128 remains production. The [IA8 4444 trial](codex/ia8_4444_trial.md)
keeps that capacity and halves final IA8 storage. Quantise after SF64 transfer,
environment blending and soft coverage; native four-bit inputs do not make those
outputs lossless. Host errors reach 8/255 RGB and 7/255 soft alpha. Preserve GE
flushes and distinguish the hardware texture cache from software residency.
The 21 October screen rejects promotion: 4444 mean task time is +0.32% at
Title, +1.61% at Aquas and +19.39% at Zoness. Bolse's −5.80% mean comes with
worse P95/P99 and sharply varying task times within the recording. There is only one
A/B pair per scene, so repeatability and causal format regressions remain
unproven. Visual acceptance is also unrecorded. Close the trial and keep 8888;
no further census or format heuristics are warranted for this trial. Smaller
allocations alone do not justify promotion.

The independent [whole-list GE probe](ge_execution_replay.md) reuses a completed
list at its original address before the next frame can reclaim its data.
Retained indices and inline vertices must both survive. Save initial GE state
and colour/depth contents, validate replay output, then restore completed state
before presentation. Texture-cache contents cannot be snapshotted; report the
explicit flush policy. Serial enqueue/wait time has a different overlap and bus
condition from normal DIRECT frontend/task time. Neither a short finish tail
nor a fast serial result alone establishes a hardware-lighting speedup.

The 22 October Aquas captures now pass exact colour/depth replay validation,
including retained indexed draws. Warm serial GE medians are 1.513 and 1.768 ms,
against preceding DIRECT frontend means of 17.630 and 21.535 ms. Empty-list
overhead is about 16 microseconds. This strongly supports a CPU-side bottleneck
in those views and makes a bounded retained-lighting trial reasonable; it does
not price that trial's saving under normal bus contention. Warmed Title never
reached replay: holding the main/render thread can prevent VI forwarding needed
to reach the probe's required task wait. Treat this as an observation-point
limitation, not insufficient warmup or a rendering mismatch. See the
[hardware review](ge_execution_replay.md#hardware-results--22-october).

Close GE replay with those two Aquas results and retain the isolated diagnostic.
The next [small audit](scratchpad_code_feasibility.md) concerns executable
scratchpad placement, independent of the failed data-cache experiment. Five
VFPU leaves total 1,840 bytes with no object relocations, making a bounded
correctness test plausible. Their instruction-stall cost remains unmeasured;
aggregate misses and fast serial GE execution do not prove an I-cache bottleneck.
Do not develop this and GE lighting simultaneously. Limit further optimisation
to these bounded experiments before returning to PSP UI and gameplay polish.

The [review and standalone code probe](scratchpad_code_feasibility.md#review-fact-check-and-standalone-experiment)
add an aligned RAM-copy control, a RAM-only power-lock check and warm versus
instruction-pressure workloads. Animal Forest does include state/draw code,
but source annotations do not prove instruction-cache eviction or a saving.
The probe builds and passes static checks. On 23 October the owner accepted
the RAM-only power-lock check after a passing second attempt; the first attempt
shut down and required a full boot, with cause unconfirmed. Scratchpad execution
then passed all 432 comparisons, code guards and restoration at stable
222/111 MHz, and ordinary suspend/resume after completion also passes.
Warm 32-vertex timing is effectively neutral; pressure totals
fall 0.12–0.34% against original code and include the executed pressure loop.
One capture without miss counters or whole-task timing establishes feasibility,
not an SF64 speedup. No VFPU cluster expansion is justified by this result alone.

The bounded [draw-state trial](scratchpad_state_trial.md) redirects four calls
after compilation while preserving all backend instruction sections and pins.
Preserve private callee register assumptions when adding diagnostic dispatch;
matching a C signature alone does not guarantee this. The shared 2,848-byte GU
state helper is the only copied function. All four hardware captures pass guards
and restoration at stable 333/166 MHz. Fixed recorded work in Aquas, Bolse and
Macbeth yields savings of 0.213 ms (1.09%), 0.045 ms (0.20%) and 0.306 ms
(1.62%) per device task. Scratchpad beats original code and the aligned RAM copy
in every balanced round of those three views. The changing-work first capture's
1.39% slower mean remains inconclusive. Loaded-vertex counts are disabled in
this build and submitted vertices omit retained mesh draws; equal coarse counts
do not prove identical commands or an I-cache cause. The additional scenes
supersede the earlier closure recommendation and pass the diagnostic timing
gate. Proceed with production integration for this helper only, resolving
ownership and safe suspend/resume before persistent scratchpad execution.
Validate the cleaned build before promotion. The owner subsequently authorised
one bounded [combination screen](scratchpad_combination_trial.md): all subsets
of state application, effective material resolution, texture preparation and
batch flush, totalling 5,212 code bytes in 5,888 guarded bytes. Compare every
addition against state alone; spare SRAM is not a reason to copy more code.
Viewport selection has a compiler jump table and is excluded. No general
relocation framework or further shortlist expansion is planned.
The isolated Bolse/Macbeth/Aquas screens now pass with fixed recorded work in
each. State + material + texture (4,692 bytes) saves a further 0.337/0.233/0.172 ms
against state alone, consistently across all nine scene/round comparisons.
The finalist confirmation also wins all nine comparisons, saving
0.287/0.219/0.270 ms (1.51/1.19/1.50%) in its own Bolse/Macbeth/Aquas views.
Flush helps Bolse by a further 24 microseconds but is effectively neutral in
Macbeth and slower by 9 microseconds in Aquas. It fails the cross-scene gate.
Select the 4,692-byte three-function set and close combination selection.
Title's incomplete sweep is excluded; absolute times are not pooled across
different views or binaries. Next resolve production ownership and safe resume,
then validate the cleaned build. Spare SRAM does not justify more candidates.

## Build-time preprocessing audit

The [asset audit](ASSET_PREPROCESSING_AUDIT.md) separates recurring conversion
from startup construction. Current 396-leaf retained storage requests 484,048
bytes including material programs; the 3 MiB limit is not a reserved arena.
Moving that storage to rodata does not by itself reduce total RAM or warm draw
work. Latest Corneria attribution assigns 96.5% of texture decode time to
invalidated keys, so do not price those as immutable texture opportunities.
The proposed first experiment replaces water animation's finite integer row
and column mappings with 48 bytes of tables, preserving dynamic pixels and
invalidation. Its 16 cosine and 32 sine calls survive PSP compilation and use
software double arithmetic. No hardware saving is established yet. Skeleton
index searches are another compact metadata candidate. Starfield generation
is deterministic, but Andross mutates star 109; a read-only global replacement
would be incorrect.

## Native asset investigation

The independent span-program review is in `NATIVE_MESH_REVIEW.md`. Actual asset
inspection finds 386 of 396 leaves establish all texture support inputs before
drawing. The RC4 prototype folds material runs at initialization and validates
these immutable requirements there; palettes and texture contents remain live.
Do not confuse retained topology with fully compiled state. Folding state must
preserve intermediate mirror invalidation and trailing state writes. The old
preflight omitted inherited mirror flags; its corrected guard has a host
regression check. Clean builds compile fine mesh timers out and retain coarse
capture plus work counters. The user reports RC4 saving about 0.6 ms against RC3
in both Title and Venom, with matching reported work counters after correcting
Venom D192 to D196. Treat this as a successful experiment; promotion and cleanup
are explicitly deferred. See `NATIVE_MESH_CONTRACT_REVIEW.md` for the next review.
Current projection writers keep render and fog projections identical, so the
retained box admission performs a duplicate projection test. A 4096-transition
actual-handler host probe passes; a same-binary hardware test is proposed before
removing that work. Do not infer inside containment from object-origin culling.

The approved RC5 now removes the repeated projection pass through a shared
n64psp primitive. Allegrex assembly confirms that the old pass survived
compilation and uses scalar FPU transforms despite the VFPU conventional TnL
path. Verify the actual selected primitive before labelling work as VFPU.
The complete writer review includes invalidation, viewport, snapshots and special
paths; 9382 handler/edge comparisons and all 396 asset tests pass. The physical
RC4/RC5 sweep is accepted below. See
`build/experiments/native-single-projection/README.md` for delivery and checks.

The full hardware sweep establishes broad RC5 as the production candidate:
Title 13.7–14.0 ms against conventional 15.3–15.5 and subset 14.1–14.2 ms;
Venom 20.4 ms against both 20.7 ms references. Freeze the tested executable and
source before removing controls. Cleanup changes compiler specialization and
layout even when semantics stay fixed; benchmark one clean candidate against
frozen RC5 and retain existing reservations. The 65 current Venom fallback
attempts are not 65 complete box tests: most failures in the older capture
stopped at the initial state guard. See `NATIVE_MESH_PROMOTION_PLAN.md`; cleanup is now approved and the selector-free candidate is built. All 396 leaves
match frozen RC5 host output/work, while compiler decisions changed five
unchanged AOT bodies. Retain the hardware gate despite preserved pins. See
`NATIVE_MESH_PRODUCTION_REPORT.md`; hardware validation of cleanup is pending.

The 10 October packed candidate compares the original thirteen leaves with
396 qualified leaves in one executable. Its cache is sized to actual data and
draw spans follow material changes rather than N64 vertex loads. Pack referenced
vertices densely; a first/last index range can otherwise include unused loads.
Keep cold packing outside the interpreter unit to limit compilation coupling.
The backdrop weld also needs a depth-free predicate: tiny 3D models can appear
flat enough to satisfy a geometric-only tolerance. See the candidate section
in asset_aot.md; hardware acceptance remains pending.

First same-build hardware reports are RC0/RC1/RC2 15.9/14.4/15.6 ms, with
Corneria seams correct. Broad execution saves 0.3 ms against conventional but
costs 1.2 ms over the small subset. Fixed code/pins and prebuilt capacity rule
out cross-build movement as that comparison's cause; accessed data and draw
traffic still differ. Price aggregate restoration, production and submission
before more asset selection. The comparison remains experimental.

The next candidate proves dead outputs from bounded actual caller continuations
before discarding them. Unknown calls and limits retain restoration. Discard
must release old projection references and invalidate stale flags. RC2/RC3
prices proof overhead and omitted reconstruction in the same binary.
The hardware comparison now reports RC2 15.6–15.8 ms and RC3 14.3–14.6 ms
with identical H70/F3/D140/V2608. Restoration falls from 1103 to 181 slots,
with 922–986 skipped. Broad coverage matches the subset timing. Outgoing-slot
reconstruction is therefore a major architectural cost in this view; the result
does not isolate arithmetic from working-set effects. Matched Venom saves only
0.2 ms (20.2→20.0), and broad discard remains 0.2 ms behind the subset (19.8).
The user reports visuals all OK. Skipped-slot totals alone cannot predict savings;
price admission, fallback and proof costs before promoting broad coverage.

The material-first RC4 experiment failed: Title RC3 15.1–15.3 ms versus
RC4 15.2–15.4 ms, Venom both 21.0 ms with matching counters. Stop reorders.
The new executable moves 793 common executable symbols outside the 200 pins,
including retained dispatch. Preserved pins do not isolate the whole layout;
linked-byte changes can be relocations and do not prove a cache cause. Measure
aggregate successful/failed admission, vertex preparation, caller proof and
CPU/GE boundaries before further code changes. Set a production stopping rule:
one diagnostic build, then one clean acceptance build; reject broad coverage
if it still loses to the saved accepted subset. Exact cache attribution is
separate research, not a prerequisite for that production decision.
The aggregate diagnostic buffers captures before writing, separates CPU frontend
from finish/sync, and marks nested intervals as inclusive. Timing-off probes and
coarse clocks still perturb the executable; use its same-binary off/on control.
The remaining GE wait is not total GE execution time. Diagnostic probes can change
conventional inlining enough to exceed pins; preserve the production plan for cleanup.
The completed diagnostic finds timing-off broad penalties of 1.131 ms Title
and 0.372 ms Venom. Venom rejects 54 draws on initial state and nine on bounds,
with no material failures. Fine probes add 1.1–3.3 ms depending on workload.
Reject broad promotion; finish with accepted coverage, packed packets and proven
discard, then remove diagnostics and selectors. That combined clean subset still
needs its hardware gate; restore the saved accepted reference if it loses.

The 9 October [architecture audit](asset_aot.md#architecture-audit-9-october-2026)
distinguishes generated executable AOT from retained geometry data. Geometry
in RAM does not directly displace I-cache, and allocated capacity is not the
accessed working set. The retained adapter still lights and streams each draw,
restores final CPU vertex slots, preserves load-driven draw splits and repeats
model-matrix submission. Price those costs before expanding coverage. The
survival guide repeats this project's evidence; it does not independently prove
cache causality. The remembered 14.8/16.0 ms pair also changed retained coverage.

The [AOT working document](asset_aot.md) now holds the coverage, hardware results
and next steps. Keep the accepted 168 leaves and Fast3D fallback. The broad
233-leaf expansion loses against baseline; compact runs, improved lookup and
several placement controls have not established a production win. Restoring
writable addresses was insufficient, and the cache mechanism remains unproven.
Pause placement trials and keep representation fixed.

Prioritise recurring essential models using measured fallback use and
interpretation cost. The ordinary Arwing skeleton, normal pilot heads and cockpit
glass are already native (15 leaves), as are the Blue Marine body/propeller/rudders.
Landmaster, space Arwings, Star Wolf, Bill/Katt and Great Fox main lists remain
supported direct-read candidates. Their exclusion is not caused by aliases.

Qualify read-only alias consumers through shared data-flow contracts. Skeletons
copy a list pointer into a local selector; a callback can replace that pointer
without mutating command bytes. Unknown callbacks/escapes and actual writers
still need review. Do not create per-actor manifests, audit all 634 held lists
or enable a broad set based only on command counts.
The missing-model review verifies eleven core lists with the current compiler.
The detailed Arwing is native, but its space detail fallbacks are not; the planet
fallback is accepted. Landmaster body/cannon form the clearest first two-leaf
test (237 commands per visible non-versus draw). No archived capture measures
these candidates. The source audit also misses plain `.c` includes such as
`fox_edata_info.c`; uncovered compiled users keep those aliases held. Repair
include traversal before qualifying read-only ObjectInfo consumers. Validate a small measured
selection through the existing compiler, report text/data growth and require a
hardware gain against 168 leaves. Further notes go into the same working document.
The focused GU 170-leaf test adds only Landmaster body/cannon through named
selection in the shared compiler: 8,084 bytes of text and no data. It also loses:
Title 15.5 to 16.5–16.7 ms, paused Titania start 17.0 to 17.2 ms. Title does not
execute the new lists, so this is further evidence of a common binary/dispatch
cost, not proof that native Landmaster execution is slower. Two additions are
enough to trigger it; small code growth does not guarantee an unaffected scene.
Keep 168 and do not subtract Title's loss from Titania to infer a native gain.
The cause remains unresolved; do not resume blind placement or broad conversion.
Object comparison now establishes whole-file inlining coupling: adding the two
lists changes 19 existing function instruction streams, including six Title
leaves growing by 876 bytes. GCC's dump shows a Title triangle-helper call
rejected at the unit-growth limit in 168 but inlined in 170. Identical generated
source is insufficient to control the executed code. Three controls restore
Title code, wider changed code, or lookup while preserving candidate module
offsets, data and load/file sizes. Hardware results must establish how much of
the loss comes from compilation versus dispatch or remaining placement effects.
The user reports 16.5/16.6/16.6 ms for Title Code/Shared Code/Dispatch: none
recovers 15.5 ms. The inlining coupling is real but does not explain the loss
on this evidence. Stop those controls; keep the cause unresolved.

OOT-PSP commit `035bc7d` suggests bounded retained GE meshes instead of generated
functions or interpreted native tables. Its unlit, fog-free terminal-suffix
contract does not cover SF64's lit Title models or lit/fogged Titania player.
Landmaster's final eligible shape is only 12 body and 2 cannon triangles because
material changes break the suffix. Evaluate genuine runtime coverage and
referenced-data immutability before implementing; command immutability alone
does not permit freezing vertices or textures. Preserve slot side effects,
shared lighting/clip semantics and buffer lifetime. Details remain in the AOT
working document. A bounded host prototype now retains whole supported leaves
across materials, including all 114/34 Landmaster triangles. Eighteen payloads
pass 147,456 scalar differential cases; existing lighting-only n64psp matches
fused TnL colours. The shared PSP builder is 1,348 bytes text plus 96 rodata.
These establish a starting point, not a GE or hardware win. Lit instances still
need fresh interleaved colours/UVs; the existing renderer already batches draws.
Pilot one already-native large Title limb, preserve final slots eagerly and
validate clip/cull/matrix state and GE lifetime before gameplay coverage.
The Peppy GU pilot is ready with RM0/1/2 and a single bounded heap cache.
It adds 8,920 text bytes, 96 rodata and 64 BSS against frozen 168; shader and
final-slot host checks pass but hardware gain is pending. Mechanically correct
Peppy, including neutral timing, must be followed by the roughly thirty-instance
Venom fighter stress case before deciding whether retained GE TnL is worthwhile.

## Current direction: GU frontend mechanics

The next phase investigates list publication and cache maintenance, not more
generic redundant-work removal. Installed libGU publishes the DIRECT stall at
GetMemory, DrawArray and Finish; a short final sync does not price those calls.
The five SF64 vertex writebacks target inline uncached list storage, unlike the
cached texture producers. The same-binary WB0 test saved 0.2 ms at Title and in gameplay on PSP, as
reported by the user. The five inline vertex writebacks are removed in production,
with the selector, controls and now-unused reserved-draw byte calculation deleted.
Texture writebacks remain necessary for cached producers. The cleaned binary
needs a final PSP check; no aspect-specific or audio-on result was supplied.
Two-list SEND also requires extending texture lifetime beyond the CPU frame;
alternating command arrays alone would permit premature texture reuse.
See `docs/codex/gu_frontend_review.md` for the lifecycle, census, source evidence,
experiment order, accepted hardware result and measurement limits.

Allocation-publication suppression is also accepted: the user reports a clean
production saving of 0.1–0.2 ms. Earlier Title/Corneria intro counter captures
(16:9, audio off) verified removal of all allocation publications, with no errors
or reported visual issues. Their 0.445/0.255 ms diagnostic differences included
AP1-only timer overhead and unequal workloads; those are not the accepted gain.
The production device overrides GetMemory with the SDK allocation path minus
its stall call. Draw/finish publication remains in the installed SDK, with the
same DIRECT scheduling and no extra frame of latency. All experiment controls,
flags, state and counters are removed. No Makefile option is added.

The draw-publication trial favours DP8. Clean paused 16:9 tests report Venom
23.7→23.0 ms and heavy Aquas 22.1→21.6–21.7 ms, with Title/Menu unchanged at
overlay resolution and no visual discrepancies. DP16 only adds 0.1 ms at Venom
and raises Menu from 2.7–2.8 to 3.1 ms. Menu counter build time falls 0.086 ms
but final sync rises 0.457 ms: fewer syscalls can lose useful overlap, even in a
light scene. A final short tail does not predict the effect of delaying draws.
The accepted fixed-DP8 implementation publishes the first draw immediately, then
every eight, with SDK Finish publishing the remainder and no cross-frame
latency. All trial controls/state/diagnostics are retired. The user accepts the
cleaned build, reports Title about 16.3 ms and commits it as `2c8eeb6b`. An older
Zoness water time is recalled as 4.8 ms versus current 5.5 ms; this is not a
controlled regression measurement and the user declines historical bisection.
Keep the accepted cadence. Same-frame SEND lost on PSP: Title 16.5→18.0 ms,
Menu +0.7 ms and Fortuna +1.6 ms. Its controls and instrumentation are removed.
This serial result does not price a two-list design: without measured build,
writeback, enqueue and wait costs, do not attribute the entire loss to one cause.
Defer cross-frame lifetime/latency machinery; price hot GU packing under DP8
before choosing a small direct GE primitive. Avoid scene policies or byte
thresholds without new hardware evidence. The restored clean baseline is
confirmed at 16.3 ms. GUPACKING hardware census (16:9, audio off, no visual
changes) finds small state/matrix packing costs and substantial timer overhead;
Corneria GT1 aggregate/calibration is excluded for a frame-boundary anomaly.
No broad direct GE rewrite is justified by these samples. One new source of
unused work is demonstrated: high-water CheckList calls survive when their
phase-profiler consumer is a no-op, about 104/54/129 per Title/Corneria/Venom
frame. Clean HQ1/HQ0 removal is neutral at Title and Venom on PSP. Retain the
accepted queries and allocation safety checks; census and HQ machinery are
retired. Fewer external calls alone did not yield a measured wall-time win.
Nested Clear/Draw/publication timings overlap, and empty calibration does not
remove all observer cost. See the frontend review for exact results.

## Work Harder, Not Smarter

Zoness exposed a recurring PSP optimisation lesson: **do not assume that avoiding arithmetic by caching or reusing larger intermediate results will be faster.** The level’s water renderer issues ~1,218 tiny `G_VTX` batches per task, averaging only 3.5 vertices each, and repeats much of the same geometry. A reuse experiment successfully cut VFPU instructions by ~39%, but task time still regressed by ~4.6 ms because the cached transformed representation was far larger than the compact source data, driving up D-cache misses, memory stalls, bus traffic, and writebacks.

In several other scenarios, indexing was shown to be slower, because the cost of bookkeeping was more expensive than allowing the PSP to perform compact calculations straight.
Indexed geometry was slower in the earlier SF64 tests. A retained mesh built
once changes the CPU bookkeeping cost, so those results do not establish its
net performance; compare retained indexed and nonindexed submission on hardware.
For indexed batching, extra bookkeeping/cache traffic beat the reduced vertex writes; for GE T&L, extra representations and state traffic beat reduced arithmetic; transformed water cut VFPU instructions by 39% and still lost because of memory and cache misses... 
The practical rule is therefore: **prefer compact data and cheap repeated computation over “smart” reuse unless the reuse path is demonstrably lighter on memory.** On Allegrex, the better optimisation target is often the fixed overhead around tiny batches—kernel setup, state reloads, avoidable stalls, redundant branches, or scheduling gaps—rather than storing more precomputed results.

A later source-display-list regrouping won where the transformed-water cache
lost. It kept compact source vertices and the existing vertex slots, preserved
triangle order, and removed repeated loads and tiny kernel calls. A matched
light Zoness A/B saved 1.20 ms/task (4.57%) despite D-cache misses rising 27.7%
and memory stalls rising 2.3%. This is evidence for eliminating source work,
not a general promise that larger batches win. The standard GU build also passed hardware checks
with no visual issues or performance regression. See `docs/codex/zoness_water_rebatch.md` for the result.

## Eliminate Work Before Caching It

When repeated work is found, the first question should not be “can this result be cached?” It should be **“why are we doing the work again?”**
This distinction has repeatedly mattered on PSP.

Material classification showed enormous repetition, but a one-entry last-result cache still regressed even with an 83% immediate hit rate. Raw combiner caching also regressed. Both added comparisons, key construction, branches, data accesses and/or code-layout pressure to avoid work that was already cheap.
The successful solution for material classification was instead to track its actual dependencies and only mark the classification dirty when those dependencies changed. Similarly, exact raw-light comparison avoids normalization, staging, dirty propagation and later work when an unchanged directional light is loaded again. The effective-state early return avoids entire chains of setters and pool lookups when there is no state change to apply.

The practical rule is:

**Prefer preventing unnecessary work over computing it and remembering the result.**

Triangle-only runs provide a bounded lifetime for sharing applied state, but
geometry still affects projection and fallback mirror wrapping. The accepted
GU change shares only projected TRI2 state with fixed wraps and the same
projection serial, and resets at generic emission or a state command. Host
comparisons pass. Hardware reported Title 16.3–16.6 ms, Map 8.7 ms and the
Zoness opening 12.3 ms against previous measurements of 16.4–16.6, 9.0 and
12.2 ms respectively. The user accepted this as a small win; the reference
was not remeasured. No transformed cache is added.

Before adding a cache, consider whether precise invalidation, an unchanged-state test, a no-op early return, or a more appropriate lifetime can make the operation disappear entirely. A high theoretical cache hit rate is not evidence of a performance win.

## Projected Lit Scheduling

The TnL scheduling change moves the input/view pointer advances into the two
padding slots after normal transfers, removing their old loop-tail copies.
Their current-vertex reads/writes are complete; arithmetic and VFPU register
order are unchanged. This removes two instructions per vertex. PSP hardware
passed all three 9,720-case comparisons, including exact old/new bits, and all
160 timing samples favoured the candidate. Summed kernel time fell 1.097%
across the benchmark, or 0.843% for seven lights. Both execution orders win,
but order affects the magnitude; these are not game workload weights.

The user reports effectively neutral game performance and Title at 16.3 ms,
possibly about 0.1 ms lower. Retain the measured kernel improvement without
claiming a whole-game gain. No new cache, dispatch path or production flag is
added.

The expanded smoke covers 9,720 batch, lighting, stride and clip cases. Host
ASan/UBSan validates the scalar test harness only. The PSP A/B checks baseline
and candidate against scalar, then exact old/new output bits before timings.
See `build/experiments/gu-tnl-schedule/` for binaries and commands.

After changing n64psp, check that the final game ELF actually contains the new
kernel. The nested library build can update an archive without relinking the
game on its first invocation. A second make relinked this candidate; the final
ELF kernel size is 744 bytes versus the baseline's 752. Comparing EBOOT hashes
caught the initially stale artifact before hardware testing.

## Static Size Is Not Dynamic Locality

Do not assume that smaller code or data structures will run faster on Allegrex.
Several apparently favourable size reductions lost on hardware:

`noinline(psp_gfx_dl_handle_vtx)` reduced the main display-list dispatcher by 18%, but Title and Map both became slower and I-cache misses increased. The extracted handler remained part of the hot working set and the new layout/call boundary was worse.
Reducing `PspGfxDlVertex` from 72 bytes to 64 bytes reduced context size and produced a convenient power-of-two stride, but nevertheless increased task time, memory stalls and I-cache misses. Compiling the texture implementation with `-Os` reduced its `.text` size by 16.9%, yet texture-creating Zoness workloads became approximately 4–5% slower. The smaller binary created more helpers and worse dynamic locality/call overhead in the path that actually executed.
Conversely, unchanged-light suppression made the dispatcher slightly larger and still won because it removed enough executed work.

Therefore:

**Optimise the dynamic working set, not the static byte count.**

Inspect generated dispatch before pricing a long source condition chain.
The GU dispatcher already compiles much of state dispatch into a jump table;
a consecutive-triangle loop removes remaining dispatch work. Its hardware
comparison reported Title 17.5 to 16.4–16.6 ms, Map 8.9 to 9.0 ms and the
static Zoness opening 12.4 to 12.2 ms. Title is the strongest result; the
smaller changes need caution at overlay resolution. The new baseline differs
from the preceding wrap comparison, so savings must not be summed across runs.

Inlining, outlining, structure packing, compiler size options and power-of-two strides are hypotheses only. Their effect on the actual instruction/data access sequence must be measured on hardware. Small perturbations in executable layout can themselves move PSP performance. For small frontend experiments, prefer a same-binary runtime A/B where possible to remove link-layout variance, then use matched scenes and repeated intervals to control workload noise. The October 2026 asset experiment checkpoint had overlapping title skeleton timings (13.5–13.6 ms A, 13.4–13.6 ms B), no observable title-logo timing change, and inconclusive moving-water timings. Same-binary A/B removes one confounder; it does not establish a speedup. If accepted, test the cleaned production binary again after the selector and experimental code are removed.

## Scratchpad Is Not Automatically Faster RAM

The Allegrex scratchpad is 16 KiB at `0x00010000`, and direct CPU access is usable. `PSP_THREAD_ATTR_SCRATCH_SRAM` should not be used; it is rejected as an illegal thread attribute on tested hardware. More importantly, fitting a structure into scratchpad does not imply that moving it there will improve performance.

The real renderer's 4.5 KiB vertex cache was tested in ordinary cached RAM, cached scratchpad and uncached scratchpad. Cached scratchpad was effectively neutral or slightly slower in matched Title and Zoness tests. Uncached scratchpad was roughly 18–19% slower. A synthetic benchmark did show scratchpad winning when another workload deliberately evicted the working set from the normal cache.

The lesson is:

**Scratchpad is useful for a demonstrated cache-displacement problem, not as a generic upgrade from RAM.**

Before moving data to scratchpad, prove that the target is suffering meaningful cache misses, that its lifetime and ownership are safe, and that the additional addressing/copy/coherency work is smaller than the misses eliminated. Prefer the cached alias for ordinary CPU working sets unless the producer/consumer topology specifically justifies uncached access. Mixing cached and uncached aliases requires explicit coherency handling.
The full research can be found at `docs/codex/scratchpad.md`.

## Memory Placement Includes the Producer and the Consumer

A reduction in stored bytes or a move to “faster” memory is not itself an optimisation. Measure the entire lifetime of the data.

Compact PSP texture formats reduced memory traffic substantially, but the first RGBA16-to-5551 implementation spent enough additional CPU time producing them to cancel most of the gameplay benefit. Replacing that producer with a small transformed-channel LUT allowed the bandwidth reduction to become a real win.

The next IA8 candidate also targets the producer: two sixteen-entry tables
replace repeated intensity/alpha work within an upload, keeping exact 8888
output and the existing cache policy. They occupy 128 temporary bytes, not a
persistent variant cache. Host comparisons pass. The 222 MHz PSP converter
benchmark reduced elapsed time by 39–68.5% with equal output in every case,
but static game timings did not establish a frame-time win. This shows why a
producer improvement must be weighted by actual uploads and checked against
the full renderer. See `build/experiments/gu-ia8-conversion/README.md`.

The user promoted this converter in `77b73396`: neutral non-upload scenes
were acceptable alongside the demonstrated upload-work reduction. This is
not evidence that the heavy gameplay tail or a 30/60 Hz target is resolved.

Likewise, EDRAM texture residency was measurably faster when compared against RAM at equal capacity, but making it production-safe required correct aliasing, cache writeback, lifetime handling and RAM spill. The final useful topology was not simply “use uncached EDRAM”: CPU production through the cached alias followed by an explicit writeback, with the GE consuming the uncached alias, proved more appropriate.

When comparing memory placement, keep capacity and policy constant unless the purpose of the experiment is explicitly to change them. A 1.2 MiB EDRAM cache versus a 2 MiB RAM cache is not a clean test of EDRAM versus RAM. Do not remove cache flushes, synchronization or lifetime barriers simply because they appear redundant. PSP hardware has disproved several generic coherency assumptions; effective texture-image changes, for example, require texture-cache invalidation even when texture memory itself has not just been modified.

The practical unit of optimisation is:

**producer cost + storage traffic + coherency + lifetime + consumer cost.**

A GU cache trial showed why slot pressure alone is not a reason to grow the cache.
Raising entries from 128 to 255 cut uploads from 4.20 to 2.60 per frame and
slot retirements from 3.19 to 1.41, but EDRAM allocation retirements rose from
21 to 1,830 across the two captures. Measured reservation time rose from 2.22
to 3.17 ms/task, D-cache misses rose, and task time did not improve. The level
runs had different work and the reservation timer included diagnostic overhead,
so these timings do not prove an isolated regression. The entry count was
restored to 128. Before changing capacity again, account for allocator work,
fragmentation, dynamic locality and clean task time alongside cache hits.

## Optimise the Critical Path, Not the Instruction Total

Check task pickup separately from buffer swaps. The GU path already swapped
immediately, but newly queued tasks waited for the main thread's next VI event.
A ready-task notification removes that avoidable scheduling gap in the GU
candidate without another framebuffer. Host models escape the 30 FPS step for
17–20 ms rendering; PSP validation is pending. Triple buffering would cost
272 KiB of the texture arena and cannot remove the task pickup delay by itself.
See `docs/codex/legacy/frame_interpolation.md` for the ownership limits and tests.

On PSP, a fixed-seed Meteo GU Fast capture measured about 21 ms at the
software swap p99 while every sampled VBlank advanced by one framebuffer
generation. Fresh tasks run simulation and build their lists before dispatch,
so their immediate swaps occur later within the refresh than replay swaps.
Compare hardware Vcount and framebuffer generation with software timings
before using the latter to justify a scheduler change. In immediate mode a
VBlank pointer sample still leaves scanline tearing and panel latency
unobserved. [Frame pacing measurements](psp-frame-pacing.md)

The historical two-buffer queued GU swap changes SDK buffer roles before the hardware latch.
Flipping at VSync with two color buffers therefore requires proving the former
front buffer is free before starting the next GE list. On Bolse this improved
the VBlank generation intervals at 60 Hz while moving first observed selection
about one refresh later relative to its logical sample. At 30 Hz the buffer
was already released at all 300 ownership checks. Measure both caps before
judging the pacing and latency cost of queued swaps. [Queued VSync experiment](psp-frame-pacing.md#bounded-follow-up-on-bolse-and-queued-vsync)

When multiple PSP processors are involved, reducing the total amount of computation is not necessarily the objective.

It can be profitable for the Allegrex and ME/VME to perform some duplicate work if that duplication allows a much larger body of work to execute concurrently and disappear from the Allegrex frame-critical path.
Conversely:

`move 5 ms to ME + wait 5 ms for ME`

has achieved essentially nothing. This applies to ME graphics experiments, VME audio, GE offload and DMA. Always measure the inclusive cost of an offload: staging, cache ownership, DMA where applicable, setup, synchronization, execution, result publication, extraction and any wait introduced on the critical processor. Avoid tiny accelerator invocations. Batch or fuse enough work to amortize setup and synchronization. Keep reusable accelerator state resident where possible. Do not move data merely to justify DMA.
Treat accelerator handoff as an explicit cache-ownership boundary. The GE consumes display lists through DMA and may run concurrently with the CPU. CPU-produced data handed to the GE must use an appropriate uncached mapping or be explicitly written back. Do not assume hardware cache coherency, and avoid unnecessary synchronization that prevents CPU/GE overlap.

Judge an offload primarily by how much **critical-path Allegrex time** disappears, not by how many Allegrex instructions were moved elsewhere.

## Tiny Batches Make Fixed Costs Important

Star Fox 64 frequently presents the PSP with many small pieces of work. In those workloads, fixed per-command, per-batch, per-call or per-state-transition costs can dominate the arithmetic performed for the vertices themselves. Historical PSPGL profiling measured approximately 50 microseconds of largely fixed submission cost per draw. Reducing draw count and removing a second vertex-stream copy produced multi-millisecond improvements while several arithmetic micro-optimisations produced nothing.

Zoness water is an even more extreme example: roughly 1,218 G_VTX batches per task averaging only about 3.5 vertices each. Any optimisation that introduces setup, lookup, copying or a function/accelerator invocation per batch starts from a severe disadvantage. Therefore, when batches are small, investigate command-dispatch overhead, redundant state traversal, batch setup, unnecessary copies, allocator/reservation overhead, synchronization and opportunities to process several commands with one setup.
Do not evaluate a kernel using throughput for a large ideal batch when the game actually feeds it batches of three or four elements.

A later 11,106-frame Zoness command-source capture found a fixed 2,280 ground commands per task: six calls to the 374-command rebatched water lists plus 36 setup commands. That is 42.6% of all interpreted commands, even in light scenes. Nine-command RCP setup lists add about 830 commands per task across the scene, or 15.5% of the total. These are concrete sources of repeated frontend work, but command share is not time share. The ground count never varies in this capture, so per-frame correlations cannot price its CPU cost; measure source time or a controlled A/B before changing it.

A paused display-mode comparison later exposed the source of much of that
fixed water work: widescreen drew six meshes, including a farther row, while
4:3 drew one. GFX was 21.2 versus 11.8 ms. Level initialization also chose mesh
dimensions by mode, while drawing used the current mode, making live switches
unsafe. The new candidate uses the original dimensions in all modes and three
side-by-side copies at the original depth. Check world coverage and mesh
lifetime when investigating aspect-ratio cost; pixel count alone is incomplete.
The user accepted the distant-row removal but reported stretched scrolling at
the sides. The extended outer cells span 700 units while their original S
range covers only a 100-unit cell. Matching position and UV values at a join
does not prove matching texture density. The follow-up recalculates S from X
once at initialization for both Zoness buffers, preserving interior UVs,
geometry and the reduced copy count. Retry initialization is idempotent;
Solar is unchanged. The user accepted the visual fix and reported widescreen
Zoness now close to 4:3 performance, without new exact timings. Details are in
`build/experiments/gu-zoness-water-uv/`.

Titania then measured 16.2 ms paused in 4:3 versus 25.7 ms wide. Its wide
terrain draws five complete copies of 26 rows. The next candidate removes
the outer two copies, reducing requested triangles from 3900 to 2340 while
keeping the three retained surfaces unchanged. This requires a PSP coverage
check; it does not establish the frame-time saving.

The user confirmed scrolling is fixed, but the three-copy build still shows
16.6/22.0 ms and 20.0/25.8 ms in paused 4:3/wide comparisons, with an early
gameplay comparison around 56/40 FPS. Unlike Zoness, Titania's copies have
identical Z positions and row counts; they add no distant row. Repeating the
whole depth of terrain at the sides still costs work. The follow-up retains
the central terrain and adds two side quads per row at the same Z positions.
This reduces wide terrain from 2340 to 884 requested triangles and 78 to 26
row matrices. Four compact edge vertices per row copy current edge heights
and normals after terrain updates, with S extended at the original density.
They affect rendering only; the central and collision meshes are unchanged.
Artificial side hills become extensions of the central edge profile rather
than complete mirrored terrain. The user accepted the fix and committed it in `f4cf6622`; no new exact
timings were supplied. Artifacts are in `build/experiments/gu-titania-skirts/`.

Titania also exposed a periodic interpolation fault in 4:3. The shared ground
transform resets backward by 220 units when the row ring advances, but the
terrain is not a repeating plane. Treat surviving rows as persistent objects:
record their full positions with row identities and discard history when a
row is recycled. A host test reproduces eleven baseline wrap jumps and passes
over 33,000 corrected terrain midpoint checks. The flat plane uses ordinary
texture-period wrapping instead. Retired PSP row matrices and excess list
capacity are removed. See `build/experiments/gu-titania-ground/README.md`.

The shared All-Range ground grid also moves its origin in 12,000-unit steps
on X and Z. Blending raw transforms across a step shifts the ground texture
by half a tile on the midpoint frame. Record the grid origin with each
ground matrix and move the previous sample into the current cell before
blending. The rotating Bolse ground uses a single matrix on GU and stable
tile identities when emitted through the culled display-list path.

A timed 10,463-frame follow-up measured the ground-marked display-list region at 12.77 ms/task on average, or 47.4% of attributed traversal time. In the lightest 1% of frames, its median was 13.07 ms and it occupied about 97% of traversal. The marked region includes the six water calls and adjacent setup, and the timer includes diagnostic overhead, so 12.77 ms is a priority signal rather than an isolated saving. Inspect per-tile visibility and cost before removing or reusing water work. The heavy tail has a different cause: in the slowest 1% of tasks, the effects region had a 29.29 ms median while ground remained near 13 ms. Profile effects by type after addressing the fixed water floor.

A clean 3,007-frame first-half Zoness capture measured the six water calls at 13.61 ms/task, almost all of the 13.79 ms ground region. Every tile processed 512 input triangles on every frame. Only 370 of 18,042 tile calls emitted zero triangles; their combined measured time was 0.112 ms/task on average, or 0.077 ms/task after the first 28 startup frames. Full-tile culling therefore has a small ceiling in this segment, before visibility-test cost and display-list state effects. After startup, the two side tiles at x=-1 and x=1 in the near row emitted triangle counts equal to just 5.3% and 2.6% of their input counts, yet consumed 1.69 and 1.09 ms/task. Investigate coarse sub-tile rejection if bounds can be proven conservative without undoing the rebatched list's win. The same capture attributed 62% of tagged effect time to multipurpose object ID 395; classify its draw states before specialising it. These are instrumented timings, not a production speedup estimate.

Zoness's source water vertices initially have Y=0, but `Play_UpdateDynaFloor` changes their heights every frame. `Play_InitLevel` can also rewrite the outer X/Z coordinates according to display mode. Partial-water bounds must use current heights and detect later X/Z changes; static asset bounds alone are unsafe. The existing rebatch has eight ordered geometry windows per tile, with no material commands between them, so a conservative per-window test can skip loads and triangles while preserving the final vertex-slot restoration. Test the visibility predicate and its memory cost on hardware before promoting it.

The first 1,004/1,002-frame partial-water A/B was invalid as a culling test: both captures skipped zero groups, and each water tile still interpreted all 382 commands. The custom marker used opcode `0x00`, but this project's active `G_NOOP` is `0xC0`, so the dispatcher did not recognize any marker. The `WC1` metadata alone did not prove that the path ran. Compare marker counts and actual skipped work before interpreting timing; the `WC1` run was 0.10 ms/task slower but tested no rejection.

With the marker corrected, a 500-frame `WC1` run saw and evaluated all 24,000 expected groups and skipped 6,277 groups, 176,269 triangle pairs and 253,376 source commands. After an opening transition, frames 42–499 consistently skipped 11 groups, 302 pairs and 436 commands per task. The water input-triangle totals exactly match the skipped-pair count. This proves the clip test removes work, but the run has no matched `WC0` capture or visual report, so it does not yet establish a hardware speedup or correctness.

A subsequent near-matched 503-frame `WC0` and 502-frame `WC1` pair did show a hardware win. In the stable portion, aligning the runs by one frame of emitted water geometry gives 452 pairs: task time fell 0.82 ms on average (about 3.7%), and measured water time fell 0.75 ms, improving in 451 of 452 pairs. The runs had nearly identical emitted water triangles, submitted vertices, texture uploads and non-water command counts. `WC1` consistently removed 436 water commands and 302 triangle pairs per stable frame. VFPU instructions fell while memory stalls and I-cache misses rose slightly, again showing why wall time decides. No visual issues were observed on hardware. The cull was then promoted into the standard renderer and the runtime switch removed; this cleaned build still needs a hardware performance check.

The generic triangle path already rejects shared-clip-code triangles before texture work. A 1,383-frame Zoness hardware capture found 17,926 generic actor face culls, including 14,077 that called deferred texture preparation before rejecting the triangle. Moving texture preparation and UV wrap resolution after the fully visible face-cull check reduced those calls from 11,907 to zero in a later 1,201-frame diagnostic A/B. Raw task time fell only 0.083 ms/frame (26.915 to 26.832 ms), while commands and loaded/submitted vertices also fell. Matching workload at seven- and eight-frame offsets gave inconsistent task changes (+0.001 and -0.076 ms/frame). The uninstrumented candidate was then performance-neutral on PSP hardware, with no visual issues reported. The ordering change and temporary cull diagnostics were removed. Avoiding these calls did not produce a measurable speedup in the tested scene.

The initial diagnostic capture counted zero opcode `0xBE` commands and reconciled all 4,869,882 loaded vertices across the generation outcomes. Vertex outcomes identify work to investigate, not its exact time; diagnostic timing includes the accounting overhead.

In that capture, 44.2% of ground, 51.3% of actor, 51.8% of player, and 57.7% of scenery vertex generations had no surviving triangle reference. Those percentages are an upper bound on avoidable loads: mixed visible and rejected geometry may share a `G_VTX` batch. Measure whole batches that contribute zero surviving triangles before estimating the gain from broader early culling.

Whole-batch diagnostics retain each `G_VTX` load until all its slots are overwritten or the task ends. Any emitted triangle referencing any retained slot makes that entire batch surviving, including clipped triangles. The hardware CSV reports batches, loaded vertices and vertex-handler microseconds by load-time source, unlit/lit/texgen class and outcome. It also ranks loading command addresses with a bounded site table; overflow affects site attribution only, and its totals are reported. Check `loaded_vertex_mismatch` is zero before using the results. `vertex_us` includes matrix preparation, texgen, transforms, lighting, fog and attribute work, excludes batch accounting, and overlaps frontend/source time. Its timer overhead and the extra tracking make this a diagnostic estimate of work to investigate, not a predicted production saving. No rendering work is skipped by these diagnostics.

A 1,259-frame whole-batch capture reconciled all 817,587 loads and 4,404,576 vertices, including frame-row totals. Batches with no surviving triangle contained 926,090 vertices (21.0%) and measured 1.732 ms/frame of vertex-handler work: ground 1.214 ms, actors 0.386 ms, player 0.076 ms and scenery 0.026 ms. All ground vertex work mapped to the rebatch. Its shared-reject-only batches accounted for 0.967 ms/frame; the six final restoration loads per tile accounted for another 0.245 ms/frame and were never referenced in this run (36 loads and 96 vertices per frame). Audit downstream slot consumers before suppressing those restores; their current purpose is to preserve the original list's outgoing vertex state. Bird display lists accounted for about 0.250 ms/frame of actor work with no surviving triangle; these named debris assets also form the live bird skeleton. Preserve post-limb callbacks if culling their geometry, since they capture positions used to spawn debris. No texgen batches occurred. Site overflow omitted only 0.21% of measured vertex time from address attribution; source/class/outcome totals remain complete. These findings favour a specific water audit over a general lazy vertex pipeline, but establish no new production speedup.

The restoration audit found no later Zoness geometry that reads incoming water vertex slots. Recursive inspection of all 1,508 compiled static display lists from the PSP source manifest found that each loads its own triangle vertices; all 89 RCP setup rows contain only state commands. Runtime draw-list producers were checked separately. The change removes only the six final loads, reducing each rebatch from 382 to 376 commands. Both actual water meshes passed triangle-order and bounds comparison against the restoring builder, all 256 group-skip combinations per mesh, and ASan/UBSan checks. This removes 36 loads and 96 vertices per six-tile frame, or six loads and 16 vertices for a single tile. The caller contract permits a different outgoing vertex cache; any future direct triangle producer following water must load its own slots. The measured 0.245 ms/frame is diagnostic work, not a promised saving.

A 303-frame baseline and 304-frame no-restoration candidate reconciled all frame rows, work, counters, sources, batch sites and water totals with no tracking overflow or mismatch. Each candidate frame removed exactly 36 ground commands and 96 ground vertices; never-referenced ground batches fell from 36 to zero. Water input and emitted triangles and all group-skip counts were identical throughout both runs. Measured water time fell from 16.530 to 16.215 ms/frame, while raw task time changed only from 29.484 to 29.428 ms. A six-frame offset best aligned unaffected command workloads. After excluding the first 30 frames, 105 pairs matched all non-ground source commands, submitted vertices, texture upload bytes and texture activity, with the expected vertex-load reduction. In these pairs ground time fell 0.309 ms, but task time rose 0.105 ms; later player, actor and HUD time and memory stalls increased. These instrumented captures confirm the intended removal and a lower water-region cost, but establish no whole-task win. Removing diagnostic batch accounting also contributes to the instrumented saving.

A subsequent hardware observation reported an approximately 0.1 ms improvement in water scenes. The restoration removal is retained in the standard path with no runtime or Makefile switch. No visual issues were reported.

The whole-batch ownership, timing and site-table diagnostic was removed during
the material-wrap commit cleanup after completing its water-restoration audit.
Its source is archived under `build/experiments/gu-material-wrap/retired-diagnostics/`.

In that short `WC1` run, ground still consumed about 13.9 ms of the 21.2 ms stable task, mostly from four substantially visible water tiles. The slowest frames instead added actor and effect work while ground stayed nearly flat. Effect ID 395 accounted for 402 ms of the 477 ms effect region across the capture, and its `aOrbTex` source was recreated 152 times, mostly after evictions or variant changes. The actor region also reached about 8 ms at p95 but lacks actor-ID attribution. Measure effect 395 by state and actors by ID before trying a specific fast path; texture creation time overlaps those source timings and must not be added to them.

## Measure the Machine, Not the Intended Optimisation

Interpolation can suppress presentations without missing scheduler deadlines.
The former whole-world topology check rejected a midpoint when even one object
changed the matrix stream. Host reproductions produced 48.0 or 54.9 FPS with
30 Hz simulation and no deadline misses. The repair matches compact matrix
indices by object and draw site within each player and reflection view, keeping
fallback local to incompatible groups. Initialization invalidates reused object
history. Stable objects now receive every midpoint in those tests; PSP speed and
visual validation are pending. GFX still excludes simulation and presentation.
The profiler now counts actual successful swaps and no longer calls exact
endpoints repeats. Separate dropped frames from partial interpolation and check
motion as well as FPS. See `build/experiments/frame-pacing/FIX.md`.

Depth sorting and material batching also require stable interpolation identities.
The map reused each planet draw site without an identity, allowing a sort change
to blend different planets. Scope history to the planet in both painter and
batched layer paths; do not use draw order as identity. Host map tests pass,
including batch transitions; the existing batching policy is retained.

Matching planet identity alone is insufficient when material batching changes
matrix call sites or repeat counts. A body can interpolate while its shadow
falls back to the current sample, exposing moving edges. Share the layer draw
helpers across painter and batched paths and preserve their call-site identity.
GU debug text must be written to the completed draw buffer before an immediate
swap; writing to the displayed buffer races scanout and capture. Host regressions
cover these cases; the user accepted both fixes on PSP.

Average FPS and mean GFX time do not establish even presentation spacing or a
per-frame budget. A map refresh-wait experiment evened idealized host timing but
did not fix PSP manual camera stutter, so it was removed. The FPS overlay now
reports mean/peak GFX and interpolation skips. Project painter bounds with the
same camera used for drawing: the map calculated them before input, then drew
with the new camera, allowing an unsafe batch or wrong depth order during pans.
Moving projection into Draw also removes repeated view calculations and unused
matrix commands. Host camera-crossing tests pass; PSP acceptance is pending.
Draw mod HUD text after the scene clear, not during Update, where it can be erased.

Map hardware readings show 30–70 ms moving-camera GFX peaks despite an 11–12 ms
mean. GFX includes frontend work and GE completion wait; map sorting runs outside
it. Use per-frame phase traces to separate these costs before changing painter
fallback or texture caching. Static workload bounds cannot explain rare wall-time
stalls, and a long GE wait alone does not establish a rasterization bottleneck.

Real PSP hardware timing is the acceptance criterion. Instruction counts, cache misses, profiler percentages, static disassembly, emulator performance and theoretical operation counts are diagnostic evidence only. Whole-task or frontend wall time is the primary performance endpoint. Hardware counters should explain why that time changed.

Validate CSV frame rows before using them for per-frame comparisons. Two long Zoness captures contained fewer physical `[frames]` rows than their reported frame counts, with merged rows, duplicated digits and incorrect field counts. Their aggregate sections and shorter `[texture frames]` rows parsed cleanly, but the malformed frame rows cannot support paired timing claims. The source formatter passed an 18,000-row host stress test; the corruption point between PSP file output and pasted text is unconfirmed. Keep the original CSV for the next capture and compare it with any pasted copy.

Do not treat stall counters as additive percentages of time that can simply be removed. Do not treat fewer cache misses as automatically faster: uncached accesses can reduce reported cache misses while increasing total memory stalls and making the program much slower. Instrumentation can materially perturb the workload. Fine hardware-counter scopes, logging, gprof, overlays and diagnostics are appropriate for locating or classifying work, not for claiming production timing.
Gprof in particular must be treated as reconnaissance. Compiler-generated constprop functions can be attributed to neighbouring symbols unless the complete ELF symbol table is supplied, and the PSP profiling implementation can leave time attributed to the last entered instrumented function rather than the instruction actually executing. Never derive an expected millisecond saving by multiplying a gprof percentage by a guessed per-call optimisation.

The extended GU Zoness capture gives a concrete attribution failure: supplying
the full `psp-nm` table changes matrix-multiply self time from 19.18 s to 0.06 s,
and exposes 6.94 million environment-blend pixel operations previously attributed
to texture support checks. Its separate phase capture measures 68.49 ms/task
with substantial nested instrumentation and cannot price a production saving.
Source inspection also found eager texture preparation at `G_SETTILESIZE`,
before geometry rejection or later material changes. Deferring it to existing
draw consumers remains a provisional candidate. Initial overlay observations
were Title 17.6 to 17.2 ms, Map 9.3 to 9.4 ms and the brief static Zoness opening
cutscene 12.7 to 12.6 ms. Moving gameplay was not compared; the 0.1 ms changes
are inconclusive and these results establish no heavy-scene gain. See
`docs/codex/gu_zoness_profile_review.md` for evidence, priorities and A/B binaries.

A following wrap experiment uses the existing material wrap fields to resolve
clamp/repeat at material changes and inspect triangle UVs only for fallback
mirrors. This avoids new context fields and removes the old per-triangle helper
calls. 15,376,960 differential host checks and material-resolver transitions
passed with ASan/UBSan, including encoded mirror precedence, zero masks and
signed/boundary UVs. GU and guarded/shared frontend builds passed. Against the
texture-deferral baseline, reported hardware timings improved from 17.2 to
16.8 ms on Title, 9.4 to 8.9 ms on Map and 12.6 to 12.4 ms in the static Zoness
opening. The user accepted the generic speedup and it is retained without a
selector. This supports removing repeated state work at its actual dependency
lifetime without adding a cache or enlarging the context. It establishes no
heavy-gameplay saving; a separate visual-test report was not supplied.

Commit cleanup also removes the deferred-texture statistic because it now
duplicates the total texture count. The cleaned binary needs a quick hardware
check because removing a field changes renderer layout.

For performance A/B tests use real PSP hardware. Keep clock, backend, audio state, presentation policy and build configuration constant. Warm the scene before measurement. Match commands, loaded vertices, submitted vertices, texture activity and presentation behaviour as closely as possible. Use deterministic scenes for exact comparisons and repeat moving gameplay tests rather than explaining away large workload differences through normalization.
If a candidate successfully lowers its intended micro-metric but does not improve clean wall time, it is not a successful optimisation.
Additionally, do not optimise waits only because they appear prominently in a profile. PSP software is expected to sleep when no useful work is available; semaphore, event, GE or VBlank waits are only performance problems if they delay the frame's critical path.

Fresh post-optimisation gameplay profiling builds and capture instructions are
in `docs/codex/zoness_reprofile.md`. Keep clean audio-off/on timing references
alongside phase/frame traces and hardware counters; gprof alone cannot rank
simulation/effects costs reliably. Title-only component markers add no useful
gameplay attribution and stay disabled. Preserve the matching ELF and full
symbols with every raw capture, and record source/configuration fingerprints.

## Prefer Exact Specialisation Over General Machinery

PSP wins in this project have often come from exploiting a proven invariant rather than introducing a more general optimisation framework. Examples include exact unchanged-light suppression, precise material-classification invalidation, direct construction into the final vertex stream, compact texture conversion specialised around the actual source representation, and explicit no-op state suppression.

A specialised fast path is attractive when its predicate is cheap, exact and overwhelmingly common, and when failure immediately falls through to the established path. Do not generalise a solution merely because a reusable abstraction appears cleaner. On PSP, abstraction often has measurable costs in code footprint, calls, metadata and cache traffic.
First prove the common case. Generalise into n64psp only after the primitive has demonstrated that its interface and setup costs remain appropriate for real N64-port workloads.

## VME Audio

`sf64-psp` is the first PSP game to attempt a custom, real world implementation of the Virtual Mobile Engine (VME). When experimenting with and implementing VME code, be mindful of this - ensure findings are well documented. It is imperative that new agents should be able to pick up from this work and avoid repeating experiments and mistakes.
Search ONLY mcidclan's repositories as VME samples and documentation - `mcidclan/psp-virtual-mobile-engine-ext` for samples and `mcidclan/psp-media-engine-cracking-the-unknown` for low-level information about the VME chip. The VME is a powerful reprogrammable chip that has proven to have potential to speed up audio processing, so consider it in relation to audio.

## Textures

Texture churn is a real problem that has not yet seen a good solution. A Zoness test run from September 27 recorded 33,197 converted-texture uploads and 33,176 evictions, plus 14,651 RGBA16 uploads. Increasing texture cache size from 128 to 255 reduced texture reloads, but produced more reservation work and thus no task time win. 

Check whether every cache-key field affects decoded pixels before changing cache
capacity or eviction policy. Moving-map captures show 1,456 uploads versus 16
with a stationary camera; the worst task spends 102.295 ms preparing textures
and only 0.053 ms waiting for GE completion. RGBA and IA requests incorrectly
carried the last loaded CI palette, creating identical copies as planet order
changed. Requests now include a palette only for CI textures. Production-cache
host tests reproduce the churn and eliminate these false variants; PSP timing
acceptance remains pending. See `frame_interpolation.md` for the captures.

Baked IA8/RGBA32 texture colours use only RGB. Their requests now mask off
primitive/environment alpha, which remains in material and vertex state.
Alpha-only setters already retained the current texture handle; this change
prevents duplicate variants when a texture is requested again after other
state or texture changes. PSPGL already normalised these colours internally.
The production-cache ASan/UBSan regression sweeps both alpha channels across
32 format/dimension/mirroring/premultiplication cases: each produces identical
bytes with 4 uploads instead of 2,048, and RGB changes still produce different
textures. This synthetic result does not establish the current Zoness saving.
GU and shared PSPGL builds pass. The user reported no visual side effects and
Zoness running well, and accepted the exact redundancy removal without a new
matched timing comparison. The normalization is retained unconditionally;
no numerical scene speedup is claimed. Binaries and exact commands are in
`build/experiments/gu-texture-alpha/`.

### References

- "The Naked PSP" (TyRaNID, 2006): https://uofw.github.io/upspd/docs/software/naked_psp.pdf
- "PSP Media Engine Cracking the Unknown" - mcid's low-level VME and ME research: https://github.com/mcidclan/psp-media-engine-cracking-the-unknown

## Warm Title Audit — October 2026

The October 3 GU Title capture has one texture creation and no evictions across
606 counter frames. Its task mean is 17.539 ms, frontend 17.461 ms and final
Submit/sync 0.064 ms; frame intervals average 19.126 ms. Do not import Zoness
texture-churn priorities or infer GE utilisation from the short final wait.
The phase build measures 55.513 ms and changes some lookup paths, so its nested
phase times cannot price release savings. Counter `one_vblank` buckets round
durations and do not prove 16.667 ms deadlines were met.

The matching ELF's captured static lists account for all 196 loads and 2,900
vertices per task, with no unreferenced load generations or repeated source
vertex addresses within a list. Source rebatching is therefore not the obvious
win it was for water. Mixed-cull TRI2 plus other direct triangles cover 24.3% of
direct output vertices, making three-vertex colour-mode hoisting a bounded lead.
GE UV scale/offset is another hypothesis, provided coefficient state does not
fragment material batches and reduced GE precision preserves sampling. Neither
has measured savings yet. See `gu_title_profile_review.md` for evidence and gates.

The mixed-cull three-vertex colour hoist passed 37,175,872 exact host comparisons
but lost on PSP: Title baseline 16.3–16.5 ms versus candidate 16.5–16.6 ms.
Its helper grew by 376 bytes. The user rejected it and the helper was restored;
no generic TRI1 colour change was made. Arithmetic removal with modest coverage
still needs a clean hardware win. Artifacts are in `build/experiments/gu-title-colours/`.

The 599-frame Title state/UV census reconciles exactly. OtherMode-L has 21 unchanged
writes out of 26, but classification/depth/fog resolve only 9/7/7 times per task.
Write repetition alone does not price redundant consumed work. Skipping unchanged
masked OtherMode-L writes was neutral in clean PSP timing and is reverted. Its
586-frame counter capture averages 17.442 ms/task with different animation
geometry, so it does not establish a release gain. Tests passed 13,041,136 exact
handler comparisons and the dispatcher grew only four bytes: neither correct
work removal nor small code growth replaces the clean hardware gate.

UV coefficients never mix within direct-only draws. Uniform draws cover 98.95%
of direct textured vertices and 93.91% of all emitted vertices; 0.386 draws/task
mix direct and normalised fallback. This supports testing GE affine UV state
without general coefficient-driven fragmentation, while retaining mixed-draw
fallback and validating GE precision/sampling. The completed census is removed;
raw results and source snapshots remain in `build/experiments/gu-title-state-uv/`.

The isolated GE UV candidate preserves pool keys and the 24-byte vertex stream.
Mixed coefficients or normalised fallback convert the pending batch instead of
splitting it. Command-exact finite coefficients avoid parameter truncation;
GE arithmetic and texture sampling still need hardware validation. Exact host
fallback/replay checks and PSP builds pass, but the extra coefficient checks,
commands and metadata remain costs. Clean text/BSS grow by 912/3,648 bytes.
Hardware rejected this implementation: the clean candidate was about 0.5 ms
slower. Its 587-frame counters confirm 94.14% GE UV vertex coverage and only
0.491% fallback rewriting. Against the original baseline, FPU instructions fall
11.54%, but memory stalls rise 18.54%, D-cache misses 28.17% and writebacks
41.64%, with nearly unchanged geometry and final completion time. These are
separate instrumented captures, not causal timing budgets. GE setup and coverage
were adequate; unchanged vertex traffic plus repeated coefficient checks and
pool/replay metadata failed the net hardware gate. The whole candidate and its
UV counters are reverted. Artifacts and exact commands remain in
`build/experiments/gu-title-ge-uv/`. A future offload must lower producer work or
traffic, not rely on fewer arithmetic instructions alone.

## Retained mesh hardware checkpoint

Peppy RM2 improves Title from 15.5 to 14.8–15.0 ms and passes motion, edges,
state restoration and transitions on PSP. The Venom fighter stress build
compares retained drawing with accepted conventional AOT; broader coverage
awaits that result. Details and exact commands remain in asset_aot.md.

[GBAdhoc layout pinning](https://gbadhoc.rayquaza.ca/docs/layout-pinning/) suggests
profiled hot-path ordering, archive-member handling for library code, actual
load-address logs and a padding-invariance check. Its heap JIT mechanism is
different from SF64's retained data cache. Do not copy its offset or treat its
results as an explanation of SF64's unresolved layout cost.

Venom now passes the stress test: RM0/1/2 20.0/21.1/18.6 ms, H30 F0 T720,
all visual/transition checks passed. This is 1.4 ms beyond conventional AOT.
The fighter-only Title is 16.0 ms in every mode; it excludes retained Peppy,
and a common binary cost remains. All 62 common Title leaf bodies compare
identically between these two objects. The paired control enables only the two
validated leaves through one shared adapter and two bounded cache owners.

Paired hardware confirms 0.5 ms Title and 1.5 ms Venom gains (16.1→15.6 and
20.2→18.7), H30 F0 T720 in Venom. External Title remains roughly neutral
against the older 15.5 ms reference. The completed RM test controls are removed
and a clean two-leaf GU candidate is provided for hardware confirmation. Keep
the common binary tax unresolved and do not expand coverage yet.

Clean retained GU regresses Title to 16.2–16.3 ms; reject it as the marker.
Cleanup changes four graphics instruction streams, including one Title leaf,
while retained build/draw helpers and GU backend bodies stay equivalent.
A single control runs clean code at paired function/data offsets and preserves
allocated extents. Absolute PSP load addresses remain unmeasured. Price that
control before concluding layout is the cause or attempting profile-based pins.

Do not transplant function bytes independently of compiler-owned data or IPA
calling conventions. The cleanup control corrupted visuals and crashed because
it retained old interpreter jump-table offsets with a different body. That
control is withdrawn and proves nothing about layout. The replacement links
complete clean objects into reserved text slots and verifies all jump-table
targets against their original compiler addends. Subsequent hardware results
validate the full-object approach below.

Full-object linker pins recover Title to 15.5 ms and pass visuals/transitions.
Venom 18.7–19.3 ms observations are unmatched; do not infer an exact delta.
Peppy-only remains faster at 14.8–15.0 ms. The next profile-derived candidate
groups shared TnL/state/texture work, fixes 200 function starts, and records
runtime anchors at startup. Archived counts/census are useful provenance;
gprof samples and inferred retained-path weights do not predict cache misses.
Hardware must decide whether the order improves the proven reference.

Profile-derived full-object linker reservations improve hardware Title to
14.6–14.8 ms; Venom is approximately matched at 18.7 ms. Normal release GU
builds now generate and verify the same 200 function starts/sizes. Padding
2 KiB cold text plus 4 KiB read-only data preserves those pins. Pinning fixes
relative placement, not physical cache residency; data and unpinned code can
still move. The integrated build removes the cold address logger and is now
hardware accepted: Title 14.4–14.6 ms, Venom observed at 18.5 ms on
7 October 2026. Use this normal GU build as the next baseline; Venom workload
matching remains approximate. No further layout changes are needed for promotion.

A small retained registration table inside the interpreter unit can still
change unrelated inlining: the Fox addition grows the matrix handler beyond
its pinned slot. A separate shared registration unit restores the matrix and
texture helper sizes, preserving all 200 starts. Keep registration growth
separate from renderer compilation; slot checks remain essential. The Fox
coverage candidate adds 100 text bytes and one 38,064-byte lazy cache.

The full Title model experiment registers 73 accepted immutable leaves with
the same retained representation. Packed N64 vertex sources need only 8-byte
alignment when copied into aligned retained storage; validate the real linked
alignment rather than aligning every test payload to 16 bytes. Bound the fixed
cache workspace by bytes: the current experiment caps it at 3 MiB, with about
2.69 MiB used if all 74 entries including Venom are loaded. Compact storage is
needed before corpus expansion; hardware must price small-limb coverage.

Full Title retention loses at 14.9–15.1 ms; large-leaf retention reaches
14.1–14.3 ms with correct visuals, but Venom drifts to 19.5 ms. Do not promote
from Title alone. Forty-four Title leaves save no position transforms under
eager final-slot restoration. Start qualification with avoided transforms and
final-slot fraction rather than triangle count: the proven Venom fighter has
only 24 triangles. A 32-saved/one-third-final heuristic reproduces the seven
winning selections here; broader thresholds require hardware evidence. Remove
completed activation controls and verify new header prerequisites and ELF sizes.

Removing the completed activation control yields Title 13.8–13.9 ms and Venom
19.0 ms on 7 October 2026. Use the clean seven-leaf build as the next reference.
All 200 function pins remain fixed, while data addresses change: the earlier
14.1–14.3 ms Title and 19.5 ms Venom control still carried inactive metadata.
Do not infer exact cache causality or recovery to an unmatched 18.5 ms scene.
Broader coverage should be generated from qualified inputs and measured in both
Title and gameplay; the seven-leaf cost heuristic is not a universal cutoff.

Retained selection now uses the existing shared asset generator and manifest.
Keep cost eligibility distinct from mutation evidence: large Solar geometry can
pass a size-only rule while using mutable vertices. Generate registry data and
slot counts together, make both renderer objects depend on those outputs, and
verify linked array sizes. Four gameplay candidates add no linked text growth
to this experiment; clipping and instance frequency still determine real benefit.

Retained qualification is optional at build time. Stale or missing source
evidence, changed vertex payloads, new runtime vertex users and changed reviewed
table consumers exclude affected leaves with a warning and use normal rendering.
Unchanged qualified leaves remain enabled. An empty selection emits an inert
entry so the same renderer still builds without zero-sized arrays. A changed
setup-table contract disables only its outgoing-slot proof shortcut, preserving
vertex outputs at those calls. Keep safety checks active and never refresh hashes
automatically to silence a build error. Saved qualifications can be reviewed
later to recover coverage; ordinary source edits must not require that review
before compilation. Scratchpad verification must accept the resulting registry
count and check texture helper growth against its reserved space rather than
an enumerated list of past compiler sizes.
Generate renderer pin sizes from the current object, use earlier reservation
padding for growth first, and move following slots only when needed. Keep
alignment, non-overlap and linked-size verification; changed placement still
needs hardware performance validation.

For repeated-mesh selection, rank avoided position loads by measured gameplay
calls/frame. Aggregate source labels and exclude Title; archived peak rates
are selection evidence rather than millisecond predictions. Two reviewed
event-table aliases now form a bounded Venom experiment without relaxing the
cost rule or auditing the whole alias corpus. Fingerprint reviewed consumer
sources and reject added consumers; retain vertex and fallback checks.

The repeated-mesh experiment reports a 0.2 ms Granga-scene saving, passes
visual checks and is promoted at the user's request. The default registry has
13 retained leaves. Keep reviewed render-table consumer checks active after
hardware acceptance; the tank has no separate timing measurement yet.

Deferred final-slot positions preserve load-time colours/UVs and matrix leases,
then resolve only CPU-consumed slots. Ordinary VTX overwrite and task reset
discard work. The first prototype keeps thirteen meshes and the 72-byte vertex
ABI. Test mixed-projection inheritance and drain batch queues when comparing
emission; a mock that only accepts ordinary projected output misses this case.
One compiler-grown Title leaf needs a new reservation while 199 starts and the
8 KiB core remain fixed, so hardware timing is not a fully isolated layout test.
Refresh archive timestamps after recursive builds and verify linked library
code against current objects; an empty prerequisite recipe can retain stale
ELF code on the first build after a library update.

The deferred-position prototype regresses to 14.8 ms Title and 20.7 ms Venom
and is rejected. Restore the committed thirteen-mesh baseline before further
research. Preserved function starts do not prove stable instruction/data cache
behaviour, and one moved function prevents clean attribution. Stop speculative
mesh changes; establish renderer-stage costs and repeatability with a fixed
workload before choosing another architecture change.

For native-mesh bounds checks, inspect the linked Allegrex path before assuming
matrix work reaches the VFPU. A proven affine modelview plus point W=1 removes
11 multiplies and 3 adds per corner while projection clip W still requires its
full calculation. The direct version also hoists matrix loads, but its larger
callee-save set and 364-byte helper growth can offset that work. Use one
same-binary comparison and hardware counters before promotion. A measured
placement effect does not establish I-cache causality. On the same A/B EBOOT,
the owner reports matched bounds counts and BM0/BM1 at 14.6–14.8/14.3–14.5 ms
in Title, 20.9/20.8 ms in paused Venom and 18.2/18.2 ms in Zoness. This supports
a small Title gain, a marginal Venom change and no Zoness change. At the owner's
direction, BM1 is promoted as the production bounds path in a separate change;
the A/B switch and native-mesh HUD rows are removed. The tested EBOOT remains
preserved. Hardware visual/fallback checks were not separately recorded.

The outgoing-slot proof begins after each retained draw and scans at most 32
commands across the live caller stack. Reads before overwrite, unknown list
effects, malformed loads, and depth/budget limits keep restoration. Its result
depends on the current continuation stack, mesh output mask and remaining task
budget. A profile-only census EBOOT now records aggregate proof work and repeated
command addresses in the hardware CSV; its timings are not comparable because
the counters add work to the measured build. Audit repeated addresses for stable
source and command contents before choosing a reusable summary.

The caller census resolves those addresses to `masterDL` inside the two rotating
`gGfxPools`, so address reuse across a capture does not make a continuation
immutable. Title examined 543 commands and 201 registry targets per frame;
Corneria examined 121/56 and Venom 234/94. All 436 Title addresses stayed
unchanged during its capture, while 94–96% of repeated gameplay addresses changed
at least once. Measure same-task reuse before adding a cache; the current totals
combine visits across frames and do not identify identical continuation stacks.

## Settings overlay boundaries

Keep controller polling on the simulation scheduler thread and publish bounded
snapshots to the serial and render threads. Apply display changes only after the
active graphics task completes and before generating the next simulation task;
reset interpolation history and invalidate HUD replay together. Append GU menu
sprites after the scene flushes and before the normal Submit. Closed-menu CPU
performance text needs the completed back buffer before swapping; PSPGL overlays
belong in the pending draw stream. Capture file writes run after graphics
completion on the scheduler thread. Cached host raster timings cannot price
uncached PSP VRAM blending: the owner observed a large slowdown with the CPU
menu, so menu rectangles and antialiased text now use GPU sprites and immutable
RAM font textures. The owner confirmed the performance fix on a physical PSP
with the GU backend.

Runtime audio starts Off and skips synthesis without restarting the sequencer or
output thread. Existing PCM drains before silence; enabling audio resumes the
retained audio clock rather than replaying missed ticks. Only the audio scheduler
changes mixer ownership after ME completion. CPU-to-ME handover writes back the
mixer and invalidates it on ME before execution; ME-to-CPU handover invalidates
the CPU copy. PCM queues stay shared. A timed-out ME still running must block
synthesis and buffer reuse even if its pending-job flag has already cleared.
Off and blocked handovers wait on VI because no PCM backpressure can pace them.

## Unified PSP graphics backend

The normal PSP build is one EBOOT containing the GU and PSPGL backends. The
SELECT settings overlay saves `sf64-settings.cfg` beside the EBOOT and applies
the chosen backend only at the next launch; missing or invalid settings default
to GU. The startup dispatcher binds one backend before graphics initialization,
and device initialization touches only that backend. Audio mode remains a
separate live setting.

Graphics & Display also switches the CPU and bus between 222/111 and
333/166 MHz. The change applies straight away and is saved as
`cpu_clock=222` or `cpu_clock=333`. The default is 333.

`make psp` builds the unified EBOOT. `PSP_GFX_BACKEND=gu` and
`PSP_GFX_BACKEND=pspgl` remain useful for standalone builds. In the unified
build, Fast3D calls use the selected operations table; draw submission remains
batched, while individual texture and draw-state operations add an indirect
call. The PSP build validates the production placement plan, retained-mesh
qualification, and GU scratchpad relocation with both implementations linked.
The unified plan grows the `PspGfxDl_Run` slot from 704 to 768 bytes and moves
later pinned functions by 64 bytes. The standalone GU plan also grows the
direct-call MTX handler slot from 1408 to 1472 bytes for its 1424-byte function;
its pinned end moves 128 bytes from the original GU plan. Hardware A/B timing
and PSP-1000 heap measurements are still required before claiming GU
performance parity.

The [matched-build 60 Hz census](codex/gu_60hz_census.md) finds current Run slots
are 768 bytes in both plans; standalone's larger matrix slot moves 122 later
section starts by 64 bytes relative to unified. Unified also outlines the HUD
anchor helper and changes several frontend bodies. These are host findings,
not evidence that dispatch or I-cache explains the remembered Title delta.
Phase/hardware-counter builds disable production pins and scratchpad execution;
use clean A/B binaries for parity and the optional coarse census for delivery
accounting. Render-only tasks still traverse Fast3D, while missing-history
fallbacks can deliberately keep the displayed image without rendering a task.
Completed buffer swaps are not physical scanout timestamps.


The [Aquas Fast graphics candidate](codex/psp_fast_graphics_aquas.md) replaces only
Aquas effect 346 in optional GU Fast mode. Capture 000 from 25 October has a
10.339 ms effect mean in its first 300 tasks, but 4.915 ms across all 1789 tasks;
those scoped diagnostic times are not recoverable production savings. The orb
is already a quad: ordered native runs target repeated interpretation/state work.
Keep frame-owned interpolated matrices, the four tints and opacity, then restore
inherited material and vertex state. Diagnostic tags split runs, so price clean
batching separately. Accurate/Fast and a separate skip build were prepared for PSP acceptance.

The first owner Fast screen submitted 85 particles in 14 draws without fallback,
but displayed no flecks. Native UVs were incorrectly in pixels; the existing GU
vertex contract uses normalized coordinates, so clamp sampling hit transparent
atlas edges. Correct U/128 and V/32 and test actual-texture sample alpha, not just
vertex counts. The invisible candidate's timing reduction is not acceptance.

The corrected 26 October owner screen accepts the Aquas substitution: matching
visuals, Accurate 42.5 FPS / 21.3 ms versus Fast 57.9 FPS / 15.6 ms, P99 D4 F0 O0.
This is a 5.7 ms gain in that view, with 99 particles in four native draws and no
fallback or capacity failure. Keep the frozen accepted EBOOT; neither the older
invisible screen nor a single rounded result establishes a sustained 60 Hz lock.
Do not expand Fast mode to other effects without their own evidence.

After acceptance, remove Aquas overlay counters, per-task particle statistics,
capture exports and the diagnostic skip switch. Keep the accepted binary for
comparison and recheck the clean candidate in the same view on hardware.

Aquas native batching is now standard GU rendering in Accurate and Fast. Hardware
acceptance found no visual compromise, so it should not depend on quality. The
`PSP_FAST_AQUAS` build flag is removed; PSPGL and failure paths retain the original
renderer. The historical 5.7 ms result measures the representation change, not
a current Accurate/Fast difference.

The [Corneria Boss 2 investigation](codex/corneria_explosion_optimisation.md)
identifies effect 357's metal quad subtype in both main and reflected passes,
not the already retained six-triangle debris meshes. Its first 60 diagnostic
tasks average 10.24 ms for 357 across both passes. The separate actor region is
detailed Arwing rendering; the carrier has its own boss category. The later
sphere also comes from effect 395 state 12 as well as 383, and has no reflected
geometry. Measure these workloads independently before replacing rendering;
frontend timing does not establish the large blended sphere's GE pixel cost.

The [stage-one debris skip experiment](codex/corneria_debris_skip.md) now has
independent main/reflection controls and a debug Corneria checkpoint start.
Validated skipped runs keep only the last object's state-only commands while
preserving simulation and matrix records. Clean and coarse EBOOTs are prepared;
the hardware skip ceiling and visual-state checks were the first review gate.
Effect-tagged captures deliberately split runs; use clean GFX timings
and the coarse census for counts.

The viewport FPU fix in `53ff2f75` changes several compiled helper sizes when
outlining shared viewport resolution. The reviewed layout adapter expands two
slots using existing padding, moving 23 pins back 64 bytes without growing the
pinned extent. Texture preparation is now 1,228 bytes: scratchpad code totals
4,736 bytes with 5,248 bytes of guarded storage. Keep explicit size and
relocation checks; a small source fix can change distant compiler decisions.
Both Corneria EBOOTs rebuild with all 198 pins and ten scratchpad routes verified;
matched production timing for the placement change remains unmeasured.

The owner's 26 October retest `census-000` records Original/Original throughout:
up to 40 eligible metal fragments per pass, 32+8 runs at that population and
zero fallback. Debris-bearing tasks average 23.328 ms GFX in the coarse build.
This confirms adjacency and the validated source pattern on PSP, not a skip
ceiling; the changing recovery interval cannot substitute for a matched Skip run.

Retest `census-001` confirms Skip/Skip with zero fallback and exactly reconciled
command removal. Debris-bearing mean GFX is 19.021 versus 23.328 ms Original;
balancing exact per-pass counts, runs and presentation type gives a 4.760 ms
descriptive difference. Independent runs still differ in camera/other effects,
and the owner has not checked visual isolation. This supports the debris trial,
but clean matched-cue timing and skipped-state visual acceptance remain unverified.

The owner authorised the [native debris experiment](codex/corneria_debris_native.md)
on 26 October. Developer controls now cycle Original, Skip and Native separately
for main/reflection, independent of Accurate/Fast. Native consumes bounded,
frame-owned matrix records and uses the original quad, texture and lighting;
clipped or unsupported runs replay original bodies. Replay final vertex slots
as well as material state. Census records actual native coverage and fallback,
because eligible counts alone do not prove batching occurred. The clean/coarse
renderer objects match; eleven scratchpad routes and all layout checks pass.
Native performance and visual acceptance require PSP testing before promotion.

The first native-debris launch exposed a separate undefined gameplay read:
`ActorMissileSeek_Update` compared an uninitialised local steering delta when
banking without a steering update. Initialise the delta before the branches;
masking FPU exceptions or changing layout would leave the bug intact. The host
regression uses NaN auto-initialisation and checks floating-point invalid flags,
and rejects the original function while passing the corrected one.

The native-debris retest records 23.486 / 18.881 / 23.982 ms mean GFX for
Original / Skip / Native on debris-bearing tasks. Native has no demonstrated
overall win. Only 50.97% of eligible instance visits use Native; a single clipped
corner rejects the whole run, with particularly low middle-phase coverage.
The dense 33–40 population band achieves 100% coverage and lower descriptive
GFX time, but the scene is not fully matched. Do not equate run-fallback counts
with individually clipped fragments. Split native runs around original-path
fragments before another narrow A/B; visual acceptance is still unrecorded.

## PSPLink smoke flow — 2 November 2026

The one-command smoke helper is `scripts/psp/psplink_smoke.sh`. With PSPLink
running on the PSP, PSP Type B shared through usbipd, and the PSPDEV udev rule
installed, it builds an isolated unified PRX, attaches the device to WSL if
needed, launches through `host0`, captures a BMP after eight seconds, and records
hashes and logs. The 2 November run began with the device already attached to WSL;
it reached the Star Fox title screen and produced a 480×272 screenshot. This
verifies delivery and startup, not a benchmark result; gameplay input and
profiler capture are not automated yet.

PSP Type B is USB ID `054c:01c9`; use the bundled
`/home/dwelch/pspdev/share/psplinkusb/50-psplink.rules` for WSL device access.
`reset` returns to the PSPLink bootstrap and disconnects USB while the device
re-enumerates; reattach it with `usbipd` before the next run. `exit` leaves
PSPLink. The smoke script leaves the game running after it saves the capture.

## Hardware performance phase one — 3 November 2026

The direct PSPLink runner can start test-hook builds at a selected gameplay
scene, capture 1,800 low-instrumentation GU tasks, and retrieve the raw profile
and screenshot without extending the smoke script. Keep runtime audio state
separate from the audio compile flag: these captures built audio code but RAM
inspection confirmed requested and active audio were both Off.

Measure completion-to-completion intervals after `sceGuSwapBuffers` returns,
and sample `sceDisplayGetVcount` for the exact intervening VBlank pulses. These
are software Present completion timings, not LCD scanout timestamps. The PSP
hardware counter source was unavailable, so combined `sceGuFinish`/`sceGuSync`
CPU time must not be described as GE execution time. Run `PROFILE_PHASES`
captures separately: in Bolse, phase instrumentation raised mean task time
from about 14.4 ms to 26.6 ms while still providing useful simulation and
render-only counts.

Two solo split-screen Versus captures on 27 December averaged 32.06 and
31.77 ms per graphics task in the phase build. The regular GU Fast build at
333 MHz was reported at 10–15 ms after restarting. The phase build uses the
default link layout and disables GU scratchpad routing. Both captures also
recorded zero component markers, leaving all render cost unattributed to
individual scene components. Use `PROFILE_CENSUS=1` for the solo and hosted
timing comparison. With dispatch counting and phase profiling disabled, the
coarse census retains the production layout and records simulation, frontend,
submission and presentation intervals.

The 27 December solo census recorded 1,095 presentations over an 18.3-second
closed-menu window at 480 × 272 and 333 MHz with GU and Async audio requested.
It delivered 59.7 FPS, with graphics work averaging 14.40 ms and reaching
15.98 ms at the 95th percentile. The capture has one gameplay window and
does not identify the room lifecycle state, so the slowdown after hosting
still needs a paired capture. The census and phase profiler now share the
`ms0:/PSP/GAME/SF64PROFILE` output directory, with `ef0:` and `host0:`
fallbacks.

Settled split-screen quadrants can use retained mesh chains and the wider
retained clipping range when the active scissor stays inside the projected
quadrant. The GE receives the RSP viewport transform before the mesh draws.
At eight times the camera clip extent, each supported PSP display mode still
places the geometry inside the GE coordinate range. The split-screen opening
transition keeps its previous clipping. The post-world Versus HUD uses the
same per-task replay cache as campaign HUD drawing after the view settles.

For a hardware comparison, capture the same Corneria Point Match route on
the same PSP at 333 MHz, 480 × 272, GU Fast and 60 FPS presentation. Use the
previous coarse census build and the split-screen candidate. Compare
closed-menu frontend timings and missed presentation deadlines. Candidate
census rows with `kind=10` give newly emitted quadrant chain draws, standalone
retained draws and HUD sublist replays in columns `a`, `b` and `c`. Geometry
replayed through a recorded run is already in the GE list and does not add
to the emitted draw counters. Check the match opening, quadrant borders,
ground at the edges of a turn, HUD, pause and results in 16:9 and 4:3.

The 27 December Corneria Point Match captures in
`SF64PROFILE/ADHOC-27DEC2026/fastpaths` confirmed that both mesh paths ran
on every presented gameplay frame. In the 333 MHz run, the frontend
averaged 7.71 ms over 949 presentations, down from 14.31 ms in the earlier
1,095-presentation baseline. The runs used different gameplay windows. A
13-second comparison from each capture's first gameplay presentation measured
13.98 and 7.73 ms respectively. The 222 MHz run averaged 12.90 ms over 826
presentations, delivered 59.80 FPS and missed two presentation deadlines.
Its 95th percentile graphics time was 16.11 ms and its 95th percentile
presentation completion interval was 20.22 ms. Both candidate runs maintained
the 30 Hz simulation cadence without a missed simulation deadline.

The original HUD counter checked the active scissor at replay time, after
Versus had restored the full-screen scissor. Its zero counts do not measure
HUD cache use. The counter now remembers whether the task visited a clipped
quadrant. The mesh counts and timings from the original captures remain
usable.

The follow-up `fastpaths/hud-census-222mhz.csv` confirmed HUD sublist replay on
339 of 340 render-only presentations during the closed-menu window. The
346 presentations paired with a simulation update averaged 15.46 ms of
frontend work and reached 18.13 ms at the 95th percentile. Render-only
presentations averaged 11.49 ms. The full window delivered 58.66 FPS and
missed 16 presentation deadlines, with no simulation deadline misses.
It also recorded about 93 newly emitted chain draws per presentation against
79 in the earlier 222 MHz capture. The two captures sampled different
workloads, so the timings do not isolate the cost of the HUD replay.

The two-PSP test on 27 December confirmed that the spectator's single camera
worked visually. The owner observed about 3 ms in that view and 8 ms in split
screen. Both `SF64PROFILE/ADHOC-27DEC2026/twopsp` captures were at 222 MHz and
marked the overlay open throughout. They delivered 58.84 and 55.61 completed
presentations per second, with 12 and 70 missed presentation deadlines and
no missed simulation deadlines. They do not label roles or camera selections.
Solo Versus now has a Leave Versus action in the PSP overlay. It applies the
match exit at the graphics boundary so a new solo run can start in the same
launch.

The 29 December 222 MHz host capture with one spectator is in
`build/experiments/versus-leave/census-000.csv`. Over a 13.19-second
closed-menu window, it delivered 56.43 presentations per second with 46
missed presentation deadlines and no missed simulation deadlines. Over an
equally long solo window from `fastpaths/census-001.csv`, the corresponding
values were 59.79, two and zero. Mean frontend time was 12.88 ms in both
windows, while measured game update time rose from 4.16 to 6.66 ms. The two
windows sampled different play, and game update timing includes more than
snapshot capture. A hosted run with zero watchers and the same route can
help locate the extra work.

Split screen costs more than a campaign view for four reasons:

- The world is visited four times in draw generation and four times in each
  frontend pass. This is inherent to the view and is the largest share.
- The viewport remap built a new projection with a new serial for every
  quadrant draw. The GU backend compares the serial, so it uploaded the matrix
  again and left its consecutive mesh path every time.
- Each quadrant drew its HUD inside the world region, so the replay frame built
  all four again. HUD matrices also ended the replay runs in each quadrant.
- Skinned on-foot models, the dynamic floor and the Titania path still skip
  subviewports.

The remap now keeps one projected and one screen space matrix, keyed on the
source matrix contents, viewport and HUD fit. An unchanged key keeps its
serial. The result is identical, so Accurate and Fast both use it. The timing
gain has not been measured on hardware.

Versus now draws one full screen view by default. Graphics > Versus View
restores split screen and is saved as `versus_view`. The HUD of a full view is
drawn after the world inside the cached HUD sublist, which also places the
marker that ends the replay runs.

A settled split screen now does the same with its four HUDs. Each is drawn with
its own viewport and scissor, followed by the border lines and the glare fills,
so the layering is unchanged. View 1 is last because the world also ends on it:
a sublist must leave the viewport and scissor as it found them. The opening
transition still draws its HUDs with the world. The gain is unmeasured. The
split baseline is about 14.5 ms Fresh and 11.5 ms Replay at 222 MHz; judge
Replay first, and do not use a full view capture to judge split-screen work.

Drawing a view has gameplay effects. It updates that player's camera angles and
drops the locks on targets that left the view. `Display_UpdateHiddenView` does
this for an active player whose view is not drawn. Skipping a view without it
leaves stale aim and locks that never expire.

The `kind=10` counters sat in the context span that a replay run restores, so
a replay could overwrite them. They now sit outside it. Do not use the draw
counts of older captures to judge how much a replay reused. Rows with `kind=11`
describe each Versus simulation: role (solo, host or guest), full view slot or
minus one, remote seat mask, own slot, snapshot capture time in microseconds,
wire bytes, guest input lead in ticks and guest prediction time in
microseconds.

Snapshot packing walked every record twice with a `memcpy` call per word,
because the build uses `-fno-builtin`. It now packs in one pass of word loads,
and the world checksum hashes words. How much of the 2.5 ms host difference
this removes is unmeasured. Compare `kind=11` capture times before changing it
further.

A guest can now hold a seat in the match. The host simulates every ship. The
guest sends its pad once per tick with the previous three samples, so a lost
packet drops no press, and draws the host's snapshots. Seats are fixed when a
match starts.

A hosted full view at 222 MHz with one guest seated averaged 59.93 FPS over
10.7 seconds with no gap above 25 ms. Fresh was 6.29 ms, Replay 6.21 ms and
simulation 2.89 ms, of which snapshot capture was 0.72 ms.

The guest predicts its own ship. The host consumes one input sample per tick
from a small queue and returns the last sequence it used with each snapshot.
The guest starts from that snapshot and runs its unanswered samples through
`Player_Predict`, which calls the game's own movement and camera functions.
Using the same code matters more than the number of samples: a fixture flies
4,000 ticks and matches the host four ticks ahead to 0.00003 units. That
fixture covers the Arwing and Landmaster, not on foot.

- The host decides collisions, damage and hits. A difference it causes fades
  by a fifth each tick, and one above 600 units is treated as a cut.
- Prediction stops after 12 unanswered ticks so a stalled link holds the ship.
- Hover motion reads `gGameFrameCount`, so each predicted step sets it.
- The host queue drops a standing backlog and merges its presses. Reading the
  newest sample instead would skip ticks that the guest had already flown.

A guest now draws an interpolated frame between ticks like any other game, so
it can present 60 frames instead of 30. Object slots are reused between
snapshots, so a slot whose object changed or jumped forgets its interpolation
identity. The original fullscreen prediction capture measured about 59.9
completed presentations per second on each PSP. Median graphics time was
6.50 ms on the 222 MHz host and 4.35 ms on the 333 MHz guest.

Short graphics times can still accompany uneven motion if the guest advances
its pose on packet arrival. The guest now keeps three snapshots and advances
the playback tick at simulation cadence while buffered snapshots are available.
Census event 12 records the newest host tick, playback tick and selected
snapshot tick in fields A through C. Compare those with the match and ship
states in fields D and E and the presentation gaps in the same capture. The
playback change still needs a two-PSP check through a down and the results.

A guest capture on 31 December held 59.95 FPS with no gap above 25 ms over
16.2 seconds with the menu closed. Prediction took 0.22 ms per tick. Input lead
averaged 2.8 ticks and playback one more, so a shot drawn only from snapshots
came out about 126 ms after the button.

The guest now fires its own lasers, cannon and gun in `Player_Predict` and
`PlayerShot_Predict` moves them. Each snapshot restarts them from the shots of
the host, so a wrong guess lasts until the next answer. The late copies of the
same shots are hidden. A shot is hidden early when it meets an opponent moved
ahead to the same tick, but the hit mark and damage wait for the host. Buildings
are not tested because they already cover a shot that has gone inside. The
fixture fires 439 shots over 8,000 ticks and every one matches the host four
ticks ahead, bombs and charged shots included.

Charged shots share their steering with the host and follow targets moved ahead
to the same tick. Pressing the bomb button again is the guest's own input, so it
draws the blast at once. Without that the bomb would fly on until the answer and
then jump back about 700 units. A homing shot or bomb that touches a player
stops there on that tick and waits for the host to confirm. Testing for contact
one tick later let it slip past a moving target. The guest also ends the flight
sound of a bomb that the host refused.

A guest never runs the simulation that starts sounds, so the host sends them.
Each snapshot repeats the sounds started and stopped in the last ten ticks, at
most 32 of 20 bytes each before packing. A lost snapshot therefore drops none,
and the guest plays each one on the tick it shows. Sounds made while drawing are
left out because the guest draws them itself. A sound the guest already made by
prediction cancels the host's copy for 20 ticks. If a longer gap loses a stop,
the guest stops all effects so that none can loop for good.

The guest compares the host's current sequence with its own every tick, so its
music recovers without events. It does not match the position within a track.
`Audio_FadeOutAll` must not run on a guest. Only an audio spec change raises
those volumes again, and on PSP every `*_ROM_START` shares one address, so
`Load_SceneFiles` reports no scene change and Versus never makes that change.

The host's match setup screen travels in one byte of the progress packet. A guest
with a seat sends its input samples there too, although the host ignores them,
because each one brings back the current setup without waiting for the slow
status interval.

Shots had no interpolation identity and matched by draw order, so a shot that
ended could pair the next one with the wrong previous pose. Each slot now has an
identity that is dropped when the slot is reused. This applies to every mode.
The cost and feel of predicted shots are unmeasured on hardware.

The Bolse reference measured about 1.24 ms/task of retained vertex preparation
with about 15 admissions per task. Even eliminating all measured preparation
would miss the 2 ms architecture gate, so this evidence did not justify a
persistent retained vertex pilot. Aquas bubble draw omission removed about
0.57 ms/task of frontend work, but changed mean Present completion by only
0.019 ms and worsened p95 by 0.20 ms. Local producer or renderer savings do not
guarantee better delivered frame timing; keep end-to-end intervals as the
decision metric.

## Attribute retained meshes by asset and view — 3 November 2026

A retained asset is not automatically admissible from every camera position. In
Bolse, `aBoBaseDL` fell back on bounds for all 276 center visits, while 250 of
299 middle visits were admitted. The opaque body consumed 1.581 ms of center
frontend time, including 0.645 ms of CPU vertex preparation. The complete body
span is the upper bound for that class; do not add the nested vertex timer or
attribute the enclosing boss span to it. Keep conservative clipping fallback
until a hardware path is verified against the original output.

Put profiling markers around the measured asset and its neighboring effects,
and record retained rejection reasons by position. Capture requested and active
runtime graphics and audio modes in the profile itself. A HostFS-launched PRX
needs its settings file beside it; absent settings can change the rendering
policy and invalidate the intended comparison.

## Use whole-frame timing for decorative draw ceilings — 3 November 2026

In Bolse Fast mode, omitting the entire dynamic-ground draw while preserving
each tile's RNG call removed 0.832 ms of ground-source frontend work and
improved the matched completed presentation interval by 0.807 ms. It still
averaged 18.954 ms and visibly removed most of the ground. Treat this as an
upper bound, not a rendering policy. The smaller half-density ground policy
did not improve the A/B/B/A mean. Keep these changes test-only unless a smaller
visually acceptable policy demonstrates an end-to-end benefit on hardware.
See `docs/codex/hardware_performance_phase1.md` for profiles and screenshots.

## Consolidated PSP performance assessment — 4 November 2026

[PSP performance: architecture, evidence and remaining limits](psp-performance-state.md)
consolidates the historical `SF64PROFILE` captures, accepted optimisations and
the November hardware accounting. It distinguishes renderer regions from
recoverable work, GE replay from normal occupancy, and software Present
completion from physical display timing. Use its evidence boundaries before
reopening a concluded experiment.

The Bolse alternating-beam experiment is rejected: those beams are collision
hazards, and its compile override also suppressed them in Accurate. Preserving
simulation while hiding a damaging object's visual warning is incorrect. The
measured saving is not an accepted optimisation. Stable per-object identities
are also required for repeated interpolated draws: changing the visible members
without changing their count can pair different ground tiles by emission order.
The isolated correctness repair still needs moving PSP visual acceptance before
a corrected performance baseline is collected.

## Reserve PSP system memory with the heap threshold — 5 November 2026

The installed PSPSDK treats any negative `PSP_HEAP_SIZE_KB` as automatic sizing;
the negative magnitude is ignored. Its `_sbrk` subtracts
`PSP_HEAP_THRESHOLD_SIZE_KB`, defaulting to 512 KiB when that symbol is absent.
Changing `-1024` to `-2048` therefore left the same 48-KiB free block at failed
Ad-Hoc network initialisation. Use an explicit threshold to reserve memory for
firmware modules, threads and networking, and verify its value in the linked ELF.
The corrected two-MiB threshold reduces the libc heap by 1.5 MiB against the
effective old default; it does not demonstrate a speedup or successful radio
operation. Recheck game allocations on PSP-1000. The installed runtime
disassembly and [SDK source](https://github.com/pspdev/pspsdk/blob/master/src/libcglue/glue.c)
agree on this behaviour. See [the multiplayer review](psp-adhoc-multiplayer.md).

## VFPU memcpy needs a VFPU thread — 7 November 2026

The libultra `memcpy` replacement switches to 64-byte `lv.q`/`sv.q` blocks at
128 bytes, and the N64PSP `n64psp_memcpy` does the same. VFPU is coprocessor 2:
calling that path from a thread without `PSP_THREAD_ATTR_VFPU` traps with
`Coprocessor unusable` (Cause CE=2), usually reported at the first `lv.q`.
The main and N64 worker threads already opt in. The Ad-Hoc worker did not, so
recent world-snapshot copies of a few KiB crashed it. Any new worker that can
reach `memcpy`, `n64psp_memcpy` or VFPU code must request the attribute at
creation, otherwise keep its copies below the VFPU threshold or use a scalar
copy. The host Ad-Hoc fixture now asserts the worker attribute.

## Retained GE and matrix interpolation trials — 24 November 2026

The unified EBOOT reads the following optional keys in `sf64-settings.cfg`
beside the executable. The three GE keys apply to Fast GU graphics. The
table gives the current defaults after hardware and visual acceptance.

| Key | Values | Default |
| --- | --- | --- |
| `ge_lighting` | `off`, `diffuse`, `powered` | `powered` |
| `ge_side_clip` | `off`, `on` | `off` |
| `ge_persistent_vertices` | `off`, `on` with GE lighting | `on` |
| `matrix_lerp` | `scalar`, `vfpu` | `scalar` |

For GE lighting, use the existing one- and two-direction groups. Apply the
CPU colour transfer to ambient and fit each diffuse channel at half cosine.
A compensated colour above 255 splits across two channels pointing in the same
direction. Powered diffuse uses an exponent of 0.5, applied per dot product.
Premultiplied spans, source meshes with zero normals and unsupported light
counts use CPU lighting. Live outgoing N64 slots still use the CPU vertex
loader. [PSP GE lighting measurements](https://www.ppsspp.org/docs/psp-hardware/gpu/lighting/)

Side admission permits X/Y up to four times W for the full world viewport
when the framebuffer or scissor covers its clipping boundary. It preserves the
positive-W test, near and far margins and inherited vertex slots. The GE
discards triangles whose vertices exceed its screen guard band, so a viewport
and scissor alone cannot make arbitrary side intersections safe.
[PSP GE vertex and clipping measurements](https://www.ppsspp.org/docs/psp-hardware/gpu/ge-vertex-pipeline/)

The persistent path builds immutable UV, normal, alpha and position streams
once from the retained packets. It stays inside the existing 3 MiB retained
cache with a further 512 KiB stream limit. Writeback happens once before GE
access. Indices remain span-local, the model stays per instance, and GU texture
scale and offset are restored after each indexed draw. Incompatible alpha and
premultiplication cases keep the transient stream.

VFPU interpolation keeps the existing subtract, multiply and add order.
It uses aligned history and aligned output directly, and keeps the scalar
fallback for unaligned callers. The wrapped-coordinate adjustment, matrix
matching and history selection run before the kernel as before.

Hardware comparisons use one instrumented unified PRX per controlled series,
60 Hz presentation requested, 333 MHz CPU and audio off. The harness fixes the
game RNG seed for repeat runs. Timing runs from one successful
`sceGuSwapBuffers` return to the next, and the graphics-task timing includes
frontend and submission. Submission includes the wait for GE completion.
The matched-frame screenshot and the following timing interval are excluded
from the seeded comparison. The harness and raw captures are under
`build/experiments/final-optimisation/`.

| Moving workload | Variant | Delivered FPS | Mean GFX task ms | Present p95 / p99 ms |
| --- | --- | ---: | ---: | ---: |
| Bolse | CPU control | 45.11 | 17.369 | 30.050 / 31.343 |
| Bolse | CPU control repeat | 45.20 | 17.355 | 30.078 / 31.381 |
| Bolse | GE diffuse | 45.83 | 17.069 | 29.532 / 31.303 |
| Bolse | GE powered diffuse | 45.84 | 17.061 | 29.487 / 30.923 |
| Bolse | Side admission | 45.25 | 17.232 | 30.447 / 33.215 |
| Bolse | Powered diffuse and side admission | 46.35 | 16.779 | 29.578 / 32.561 |
| Bolse | Powered diffuse, side admission, persistent vertices | 47.16 | 16.425 | 29.197 / 32.081 |
| Corneria | CPU control | 59.91 | 8.265 | 19.612 / 20.113 |
| Corneria | Powered diffuse and side admission | 59.92 | 8.191 | 19.585 / 20.080 |
| Corneria | Powered diffuse, side admission, persistent vertices | 59.92 | 8.064 | 19.653 / 20.240 |

Keep both lighting fits as Fast options. The matched Bolse captures retained
midtone brightness and geometry detail with modest local shading changes.
Side clipping admitted about three additional Bolse meshes per task and four
additional Corneria meshes per task in the combined run. Its longest Bolse
intervals increased, so leave it selectable. The persistent stream improved
mean task time over the corresponding transient draw in both workloads. The
matched frame was byte-identical in each. Keep it selectable for further visual
coverage and PSP-1000 memory testing. Use the seeded controls for the decision.
The first unseeded Bolse control moved through a measurably different load.

### Venom 2 diagnostic

The 24 November capture contains 241 first-phase Andross presentations and
231 comparable brain-phase presentations after excluding the HostFS checkpoint
write at simulation frame 401. Delivered FPS fell from 60.04 to 33.50 and
Present p95 rose from 19.53 to 35.88 ms. Mean frontend time rose from 12.81
to 21.50 ms and display-list generation from 1.07 to 7.20 ms. Mean submit and
sync time changed from 0.07 to 0.11 ms. Simulation update time fell from 1.12
to 0.56 ms. These wall-clock measurements point to the frontend and draw
generation. The brain draw emits up to 300 tentacle segments, but the capture
does not attribute the added time to an individual display list or kernel.

An earlier diagnostic froze near brain entry. The revised brain capture
continued through the measured window. The direct reunion run left a module
launch log and no frame data, so its cost and the earlier harness freeze
remain unresolved. Keep the retail Venom paths as they are.

### Consolidation — 26 November 2026

Powering the existing retained lights and enabling persistence with relaxed
clipping disabled gave 46.42 FPS, 16.817 ms mean graphics task and 29.301 /
31.094 ms Present p95/p99 in Bolse. The powered transient path gave 45.84 FPS
and 17.061 ms, and the matched framebuffers were byte-identical. Keep powered
diffuse with persistence as the preferred Fast trial. Ordinary diffuse remains
selectable. Leave relaxed clipping off by default because its isolated tails
worsened. Both GU lighting and clipping are gated on the active Fast GU
settings. Persistent buffers are allocated on the first use of the Fast
configuration, including after a quality change. Ordinary draws restore GU
lighting and model state and persistent draws restore UV scale and offset
immediately. The size cap bounds retained allocation on PSP-1000, with
physical memory-pressure coverage still pending.

The corrected VFPU kernel obtains alpha through the Allegrex hard-float ABI.
Same-binary scalar/VFPU runs matched the captured framebuffer byte-for-byte
in Bolse and Corneria. Both ran at 44.80 FPS in Bolse and 59.91 in Corneria.
Mean graphics-task time was 17.483 / 17.493 ms and 8.287 / 8.291 ms respectively.
Keep scalar as the default and keep the corrected VFPU implementation under
`matrix_lerp=vfpu` for either quality setting. Discard the pre-fix comparison.

Titania's existing wheel pass now hoists the Y terms of the existing Z
rotation once per row and uses only the two texture coordinates. It preserves
the October single-pass change, matrix stack and both track scrolls. In the
seeded comparison the full game update and draw-generation mean fell from
2.359 to 2.053 ms per simulation frame, and each of the three successive
100-frame blocks improved. Delivered FPS rose from 46.22 to 46.74, and
Present p95/p99 improved from 25.422 / 25.995 to 25.081 / 25.766 ms. The
4,204-case host comparison matched the wheel output and matrix stack exactly.
The two gameplay screenshots show small motion-phase differences.

The PSP arithmetic check passed all 4,204 wheel texture and stack comparisons
with the PSP trig implementation, plus aligned VFPU lerp and input aliasing.
The final unified build booted in Accurate GU and Fast PSPGL with all GE
settings present. Runtime inspection confirmed the requested backend and
quality and showed zero persistent stream preparation in both modes.
Unified, GU-only and PSPGL-only builds passed together with the n64psp tests
and retained asset generator tests.
Fast GU also booted with powered diffuse and persistence and prepared its
persistent streams on the same PSP.

## Native GE scenery trial — 26 November 2026

The scenery trial was rejected and its selector and extra retained leaves
were removed. Its control used `ge_lighting=powered`, persistent vertices,
`ge_side_clip=off` and `matrix_lerp=scalar`.

The trial used the existing retained cache and draw machinery for the Bolse
building and pole and Corneria buildings 1–8. The persistent format
safeguards remain in the shared path. Potential premultiplication rules out
the immutable stream before dispatch, and streams with packed normals
always select the normal attribute at submission.

The fixed-seed PSPLink runs requested 60 Hz at 333 MHz with audio off and
measured from active simulation frame 25 through 330. The Corneria window
started at path progress 43,000 in the city approach. Each A/B used one
binary and changed only `ge_scenery`.

The first Bolse implementation required dead slots. It was 0.071 ms slower
per graphics task in both test orders, with about 630 native calls from
1,639 candidates. That version had zero Corneria hits. Of 1,437 candidates,
538 failed the dead-slot proof after passing the format check. The one
revision reused exact slot restoration to admit calls that still eliminate
some CPU vertex loads.

| Scene | Scenery | Delivered FPS | Mean GFX task (ms) | Present p95 / p99 (ms) | Native calls / candidates | CPU vertex loads skipped |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Bolse | Off | 45.348 | 17.034 | 29.983 / 32.323 | 0 / 1,653 | 0 |
| Bolse | On | 45.248 | 17.074 | 30.139 / 31.964 | 864 / 1,649 | 18,534 |
| Corneria city | Off | 53.399 | 15.232 | 23.275 / 24.668 | 0 / 1,443 | 0 |
| Corneria city | On | 53.436 | 15.225 | 23.209 / 24.810 | 545 / 1,448 | 16,885 |

The revised path admitted 52.4% and 37.6% of candidate calls, respectively.
Corneria still rejected 738 calls at the persistent format check. The
matched frame-190 images show local colour and edge differences, with 224
changed gameplay pixels in Bolse and 290 in Corneria outside the performance
overlay. Both frames retain the visible scenery. The work removed did not
produce a repeatable frame-delivery improvement. This concludes the
scenery expansion.

Unified, GU-only and PSPGL-only builds passed, as did all 19 retained
generator tests and the n64psp host tests and smoke test. The trial’s unified
binary booted in Accurate GU, Fast PSPGL and Fast GU. Only Fast GU
prepared the scenery streams with the experiment enabled. The linked n64psp
pin is `b65916a7f7ce`. On hardware, its standalone smoke PRX passed the
native mesh and math stages and reported a failure in the memory stage.
The captures, matched images and exact commands are under
`build/experiments/ge-scenery/`.

## n64psp memory smoke follow-up

The standalone PSPLink smoke failed at destination offset 1, source offset
0 and length 128 on both `b65916a7f7ce` and its parent `7dadd1c`. The
failure was in the existing unaligned VFPU copy path. Its quad loads
ignore the bottom two address bits. After aligning the destination, the
replacement uses batched aligned word loads for word-aligned sources or
paired unaligned word loads for byte-misaligned sources. The aligned VFPU
path and byte tails remain. The full standalone hardware smoke passed with
expanded alignment coverage.
[VFPU load documentation](https://pspdev.github.io/vfpu-docs/)

At 333 MHz, the final copy passed all 120 correctness samples across
128 B, 512 B, 4 KiB and 16 KiB and six alignment pairs. For 4 KiB, the
word-misaligned case went from 502 MB/s on the old implementation to
281 MB/s on the final implementation, compared with 130 MB/s on the
initial single-word fix. At 16 KiB, the same case went from 106 to 98
MB/s. Byte-misaligned outputs that failed the old correctness check have
no valid legacy throughput baseline. The final copy delivered 213–218
MB/s for those 4 KiB cases. At 4 KiB, aligned and equally misaligned cases
remained within about 3% of legacy. These are repeated-buffer throughput
measurements. The 4 KiB word-misaligned penalty remains a tradeoff for the
independent library change.
[Raw hardware throughput](../build/experiments/me-consolidation/captures/final-throughput.csv) · [Full hardware smoke](../build/experiments/me-consolidation/captures/memory-final.txt)

## Media Engine suspend tests

The [default MIST build](media-engine-mist.md) checks ME availability after
wake and rebuilds VME scratch state for each audio job. It compares the first
active envelope group against scalar replay after each mixer handover. The
older scalar MIST EBOOT can serve as a hardware comparison for the VME path.
Keep logging disabled for frame-time qualification.

A seeded PSP Go Corneria comparison used GU Fast at 222 MHz and 480 × 272,
with neutral controls, full shields and 60 Hz presentation. Both builds
reached the boss arena after the capture window of game ticks 520–6199.
VME produced output on 5,742 batches in each build. Both runs reported
zero audio starvation and output errors.

| Measure | Pre-MIST `3f10af7a` | MIST+VME `121454a9` |
| --- | ---: | ---: |
| Presentations/s | 51.55 | 47.16 |
| GFX task p95 | 23.69 ms | 26.51 ms |
| GFX task max | 30.73 ms | 35.20 ms |
| Presentation gaps above 34 ms | 74 | 372 |
| Audio submission to collection, median | 8.94 ms | 16.81 ms |
| Audio submission to collection, p95 | 12.34 ms | 24.75 ms |
| Audio commands | 4,038,830 | 4,367,736 |

The 8.5% drop in presentation rate was present across the measured rail
window. MIST also completed 8.1% more audio commands. The comparison
includes the changes to VME setup and release, PCM pool limits and
completion signalling. The ME cycle counter returned zero deltas on
this PSP, so the recorded audio latency covers the combined path from
submission to collection.
[Fixture and reproduction steps](../experiments/frame-pacing/corneria-me.md) · [Raw captures and full summary](../build/experiments/psplink-mist/corneria-me/report.md)

### MIST clock investigation on PSP Go

The persistent worker's `meLibOnPreProcess` sets three ratios to 511/511.
The firmware task reported `0x00010002`, `0x01ff01ff` and `0x01ff01ff`
starting at `0xbc200000`. The first register gave a 1:2 CPU ratio. A
120,000-iteration integer loop on the ME took twice as long in that state.
Setting only the first word to 511/511 for the job and restoring the saved
value before publishing completion recovered the legacy loop time.
[Register layout](https://www.psdevwiki.com/psp/Hardware_Registers#0xBC200000:_CPU/bus_frequency)

The early Corneria test used game ticks 520–1999 and capped both builds at
the 1 MiB predecoded PCM tier seen in the original profiler. The CPU observed
one job in sixteen via uncached markers. The loop ran after the measured
mixer work on those jobs. Ordinary turnaround excludes every probe job.

| 222/111 MHz | Legacy | MIST | MIST with task-local 1:1 |
| --- | ---: | ---: | ---: |
| Sampled jobs | 94 | 94 | 93 |
| Fixed loop median | 2.716 ms | 5.432 ms | 2.717 ms |
| Mixer mean | 7.131 ms | 12.322 ms | 7.283 ms |
| Ordinary jobs | 1,403 | 1,403 | 1,403 |
| Mean commands per ordinary job | 577.0 | 577.8 | 578.2 |
| Mean submission to collection | 7.593 ms | 13.263 ms | 7.963 ms |

In a separate MIST image alternating VME eligibility every eight jobs,
658 ordinary batches publishing DSP groups averaged 13.26 ms, against
19.75 ms for 744 batches without DSP output. Their average command
counts were 574 and 580 respectively. Keep the VME envelope path enabled.

The longer lightweight run used the same 1 MiB tier and 520–6199 tick
window as the previous MIST capture. Audio command count went from
4,367,736 to 4,367,021. Both runs completed 5,743 batches without
starvation, ME errors or output errors. The frame rate rose in all six
measured sections. These are single passes on one PSP Go.

| Measure | MIST | MIST with task-local 1:1 | Legacy |
| --- | ---: | ---: | ---: |
| Presentations/s | 47.16 | 51.03 | 51.55 |
| Ticks 2500–3499 presentations/s | 42.54 | 48.40 | 49.36 |
| GFX task p95 | 26.51 ms | 24.01 ms | 23.69 ms |
| Gaps above 34 ms | 372 | 108 | 74 |
| Audio turnaround median | 16.81 ms | 10.04 ms | 8.94 ms |

The task-local divider recovered 88% of the lost presentation rate.
The full-rate candidate still had 4,264 of 9,670 renderer calls above
16.683 ms. Split fresh and interpolated frames, render work and waits
before assigning the remainder to graphics or audio.

The candidate is experimental. The divider readback and loop measurements
cover active mixing on this Go. Check wake, live clock changes and other
models before considering a default change.
[Reproduction](../experiments/frame-pacing/corneria-me.md#psp-go-clock-investigation) · [Hardware comparison](../build/experiments/psplink-mist/corneria-me/clock-report.md)

### MIST completion polling on PSP Go

The original profiler reserved 390 KiB in static arrays before PCM setup.
MIST needs the entire PCM pool below `0x0a000000`. Allocating those arrays
after predecode let the 2 MiB tier fit on this Go. Record the base address,
byte count and tier mask with every capture. The 1 MiB clock experiment
still compares like budgets, but its results should stay separate from
the uncapped runs.

The MIST audio thread checks a shared completion flag before querying
firmware status. While the ME is mixing, short timed sleeps can repeatedly
wake the audio thread. Change only the delay for pending audio work.
Keep the final firmware check, timeout, suspend handling and boot and
resume probes intact. A delay count measures calls to `sceKernelDelayThread`.
It does not measure CPU time or count calls into MIST.

On the Go at 222/111 MHz, each pair used the same unified PRX and a
startup marker to select the delay. The 480 × 272 GU Fast run used
neutral controls, full shields, Async audio and ticks 520–6199. Each
row represents one flight. The MIST pool held 2,096,160 bytes. Legacy
held 5,673,376 bytes, so it serves as a whole-game reference.

| ME policy | Wait | Presentations/s | Gaps >34 ms | GFX p95 | Audio median | Delays/batch |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Legacy | interrupt | 51.43 | 85 | 23.70 ms | 8.92 ms | — |
| Firmware | 100 µs | 51.98 | 71 | 23.45 ms | 9.28 ms | 35.24 |
| Firmware | 1 ms | 54.98 | 3 | 20.92 ms | 9.75 ms | 9.02 |
| Zero readback | 100 µs | 51.69 | 73 | 23.72 ms | 9.26 ms | 35.32 |
| Zero readback | 1 ms | 54.86 | 5 | 21.08 ms | 9.76 ms | 9.04 |
| Conditional 1:1 | 100 µs | 51.91 | 72 | 23.56 ms | 9.27 ms | 35.20 |
| Conditional 1:1 | 1 ms | 55.00 | 5 | 20.84 ms | 9.74 ms | 9.03 |

With the divider left alone, the longer wait cut delay calls from
202,395 to 51,808. Presentation rate improved in all six sections.
During ticks 2500–3499 it rose from 49.51 to 54.41. Median submission
to collection increased by 0.47 ms. The firmware and conditional 1:1
pairs produced similar results. Neither pair recorded the actual divider.

The final pair reversed the order and attempted a 1:2 control. The ME
reported zero at `0xbc200000` in both runs. The shared mailbox also
contained zero after the second capture. The guard left this value
untouched. These runs repeat the polling comparison at an unknown ME
clock. They cannot establish the effect of polling at half rate.

All seven runs completed with no ME errors, starvation or output errors.
The best supported change is a 1 ms sleep in the MIST completion loop.
Test a clean EBOOT across sleep, wake and live clock changes before
promotion. The earlier divider result needs a separate cold boot check.

[Reproduction](../experiments/frame-pacing/corneria-me.md#mist-completion-polling) · [Hardware comparison](../build/experiments/psplink-mist/corneria-me/poll-report.md)

### First completion check by command count

On the previous 222 MHz flight, batches of 900–999 commands took at
least 10.7 ms from submission to collection. After checking for completion
once, the trial sleeps until 10 µs per command have elapsed since
submission, capped at 10 ms. The minimum sleep and subsequent checks
use 1 ms. The estimate only schedules a check. Firmware still confirms
completion before the game reuses memory.

One pair of Corneria runs on the same PSP Go used the same PRX, GU Fast
at 480 × 272 and 222/111 MHz, Async MIST with VME, a 2 MiB PCM tier
and no clock override. Both covered ticks 520–6199.

| Measure | Fixed 1 ms | Adaptive first check |
| --- | ---: | ---: |
| Presentations/s | 54.996 | 55.692 |
| GFX p95 | 20.973 ms | 20.495 ms |
| Presentation gap p99 | 29.807 ms | 29.047 ms |
| Gaps above 34 ms | 5 | 1 |
| Delay calls per batch | 9.02 | 3.28 |
| Audio turnaround median | 9.740 ms | 9.775 ms |
| Audio turnaround p95 | 14.053 ms | 13.667 ms |

All six sections improved. Neither flight reported starvation, output
errors or ME errors. Faster clocks or different command mixes may finish
before the estimate. Check latency at 333 MHz, other stages and repeated
sleep and wake before adopting the change.
[Reproduction](../experiments/frame-pacing/corneria-me.md#first-completion-check-by-command-count) · [Hardware comparison](../build/experiments/psplink-mist/corneria-me/first-report.md)

### Corneria graphics trials

The three independent trials used the adaptive audio flight above as
their reference. All ran on the same PSP Go at 222/111 MHz, GU Fast,
480 × 272 widescreen, with 60 Hz presentation and the 2 MiB PCM tier.
All four builds verified 205 pinned functions and used eight scratchpad
routines. Each flight covered ticks 520–6199 and completed 5,743 ME
batches without starvation, ME errors or output errors.

| Trial | Presentations/s | GFX p95 | Gap p99 | Gaps >34 ms |
| --- | ---: | ---: | ---: | ---: |
| Adaptive audio reference | 55.692 | 20.495 ms | 29.047 ms | 1 |
| Local GU draw cursor | 55.703 | 20.408 ms | 28.979 ms | 1 |
| VFPU row rotation | 55.555 | 20.549 ms | 28.970 ms | 1 |
| Texture source index | 55.845 | 20.307 ms | 28.582 ms | 0 |

Writing the GU cursor once per draw reduced the compiled routine from
380 to 324 bytes but yielded only four additional presentations.
Keeping sine and cosine in VFPU registers and skipping identity turns
lost 26 presentations. Both changes were set aside.

The texture trial groups slots by source address, retains the complete
key comparison and skips frame-start release scans when none are due.
It gained 30 presentations in 189.5 seconds and improved all six
sections by 0.096–0.220 presentations/s. These are single passes from
different binaries. The small gain warrants repeat testing and visual
checks of mutable textures, palette variants and cache churn before
promotion. The host index test covered insertion and removal only.
[Trial patches and instructions](../experiments/frame-pacing/corneria-gu/README.md) · [Hardware results](../build/experiments/psplink-mist/corneria-me/gu-report.md)

## Media Engine trials — 26 November 2026

The idle backoff trial added a bounded 128-iteration delay between idle
mailbox reads and preserved audio work and completion signalling. Bolse
with asynchronous audio completed 917 ME audio jobs in each arm with no
new output errors, underruns or silent blocks. Delivered FPS was 44.907 /
44.908, mean GFX was 15.727 / 15.760 ms and Present p95/p99 went from
36.423/41.616 to 36.442/41.282 ms. Total audio completion waiting was
7.066 / 7.072 seconds over the sample. The backoff and its selector were removed.
[OOT-PSP's idle polling and asynchronous texture change](https://github.com/z2442/oot-PSP/commit/b6c4ce289290447c9de12c133f5414d979e1afd6)

The Aquas producer trial offloaded one contiguous orb batch per GU
presentation. The existing native batch made an early input snapshot
possible. Historical all-format texture decoding averaged about 0.34 ms in
Zoness and Macbeth and offered less room for this trial. The renderer copies
resolved matrices and colour into a private input and continues interpreting.
The ME writes a separate output in chunks of at most four particles and
checks audio work between chunks. Both arrays own whole cache lines and use
range writeback, invalidation and barriers at handover. Allegrex copies a
completed result into the current GU reservation. A late result stays
private until the worker releases it while the CPU draws with its own output.
There is no graphics job wait or GE dependency on ME-owned memory. The
kernel uses scalar floating point.
[mcidclan's concurrent GE sample](https://github.com/mcidclan/me-feed-graphics-engine)

The opening Aquas capture preceded the particle emitter. The measured
window starts at path 32,300 after reconstructing the level at 28,400 and
passing the normal emitter trigger at 29,875. The first implementation
consumed every completed batch without waiting in both audio configurations.
It matched the audio-off FPS and changed mean GFX by +0.003 ms with audio
off and −0.011 ms with asynchronous audio. The one refinement copies the
nine matrix values used by the shared kernel, which reduces the two buffers
from 6,784 to 5,888 bytes and avoids writing the seven unused values per
particle.

| Aquas audio mode | Producer | FPS | Mean GFX (ms) | Present p95 / p99 (ms) | ME batches completed / consumed |
| --- | --- | ---: | ---: | ---: | ---: |
| Off | Off | 48.977 | 17.197 | 27.476 / 28.139 | 0 / 0 |
| Off | On | 48.977 | 17.186 | 27.459 / 28.057 | 1,099 / 1,099 |
| Async | Off | 42.298 | 19.760 | 31.479 / 32.903 | 0 / 0 |
| Async | On | 42.148 | 19.809 | 31.663 / 33.005 | 960 / 960 |

No measured batch was late or busy. The Async pair completed 1,380 audio
jobs each, with 6.447 / 6.450 seconds spent waiting for audio completion
on Allegrex. Both recorded zero new underruns, output errors, silent blocks
and overruns. The producer demonstrated overlap and failed the frame-delivery
comparison. The producer and its selector were removed. The existing
Allegrex Aquas batching and asynchronous audio paths remain.

A separate check compared 917 ME-produced batches byte for byte against
Allegrex, with zero mismatches. Both arms switched through Async, Sync,
Off and back to Async with no audio output errors. Each counted two
starvations around the deliberate Off interval. Physical suspend and
resume were outside these runs. Captures and exact commands are under
build/experiments/me-phase/.

### Interpreting the Aquas audio wait

The 6.45 seconds over 1,380 jobs is about 4.67 ms of elapsed wait-path time
per job. The timer started only when the previous ME job was still running
and ended after completion handling, including cache invalidation. It ran in
the N64 audio synthesis thread through `AudioThread_CreateTask()`. The
thread sleeps on the completion semaphore, or delays between polls when the
semaphore is unavailable. The number therefore includes time when Allegrex
could run other threads and can include wake-to-resume latency.
[Capture timer](../build/experiments/me-phase/harness/audio_me.c) · [Audio thread](../src/audio/audio_thread.c)

PSP audio bypasses the RSP task queue. The graphics scheduler waits on its
own task completion, while the main event thread renders the GFX task.
Steady-state graphics submission has no dependency on the ME audio
completion semaphore. The graphics thread does call `Audio_Update()` for
game-side commands, with a blocking acknowledgement reserved for specific
audio resets. Within the audio pipeline, the previous mix must be collected
and committed before the next task is prepared. That orders audio buffers.
Higher-priority runnable audio work and shared memory traffic may still
affect frame times. The captures do not separate those costs or establish
a frame-delivery benefit from rescheduling audio. VME remains deferred.
[Task scheduling](../src/sys/sys_main.c) · [Audio reset](../src/audio/audio_general.c)

The consolidated unified, GU-only and PSPGL-only builds passed. The
unified PRX booted on PSP in Accurate GU, Fast GU and Fast PSPGL. A
Fast GU functional check submitted 126 audio blocks in Async with ME
mixer ownership and 126 in Sync with Allegrex ownership. Off submitted
zero blocks. The audio output error count stayed unchanged.
[Consolidation captures and commands](../build/experiments/me-consolidation/)

## Andross brain and repeated segment lists — 26 November 2026

A fixed-seed PSP run at 60 Hz with Async audio measured 59.57 FPS in the
first phase and 32.15 FPS in the brain phase. Mean frontend time rose from
13.80 to 21.14 ms and list generation from 1.27 to 8.58 ms. Simulation
update fell from 1.24 to 0.61 ms and mean GU submission stayed below
0.13 ms. The brain emits 30 runs of ten camera-facing quads.

The tentacle loop took 7.60 ms. Ten sampled wave evaluations on the first
tentacle took 221 µs, compared with 30 µs for the two rotations, 30 µs for
the push and translation, and 29 µs for the matrix and list emission.
The original sine reduces its input and evaluates a polynomial using
software double arithmetic on Allegrex. The matrix commands use the
existing float copy and history record followed by a direct modelview
load in the frontend. A diagnostic substituted no-ops for only the 300 segment
lists and left their matrix loads, stack work and interpolation in place.
Mean frontend time fell to 11.22 ms with 359 matrix commands in both captures.
That ablation isolated the cost of material setup, vertex processing and
triangle dispatch together.

The GU draw path now reuses the texture-block setup within each run of
identical immutable segments. The first segment establishes the material.
A bounded check of the texture prefix and geometry suffix qualifies the
later calls. The renderer keeps the original list identity for retained
admission and skips repeated material setup in both the retained and
generic paths. A change of material,
including the end of each tentacle, uses the full list again. This removes
1,680 repeated RDP commands per brain draw while keeping vertex loads,
slot writes, clipping, order, depth, alpha and per-segment interpolation.
The Zoness crane, magnet and spike-ball chain loops use the same check
and retain their existing mesh admission. The tentacle's primitive
modulation falls back to generic vertex and triangle dispatch.

Fast GU also reduces the original floating-point wave angle with split
constants and uses the existing VFPU sine. The original comparison used
the legacy sine in Accurate GU and PSPGL. The physical PSP sweep measured a maximum observed
sine error of 0.000061 across 36,001 integer-degree phases and 262,145
samples across the reduction range. Sampled out-of-range calls matched
the original sine, which handles those inputs directly. The approximation
only affects the draw pose.

Both changes are on by default where supported. Use
`repeat_texture_block=off` to control texture reuse in either GU quality
and `visual_sine=off` to control the Fast GU wave. Fast GU now defaults
to powered lighting and persistent vertices. Existing settings can
override both defaults. Relaxed side clipping stays off.

In the independent moving Zoness crane window, Accurate GU retained the
same mesh admission and clipping counts. Reuse removed 40 commands per
affected presentation across 296 of 420 frames. Over that affected
subset the mean GFX saving was 0.046 ms. Across the full window, delivery
held at 59.87 FPS and mean GFX was 13.27 ms on control and 13.25 ms with
reuse. The matched end frame differed only in the performance overlay.

The timing runs used one PRX, fixed seeds and normal Async audio. Both
brain arms covered the same 210-tick moving window after the harness
advanced the fight. Fast used powered lighting, persistent vertices,
scalar matrix lerp and conservative clipping in both arms.

| Scene and setting | Delivered FPS | Frontend ms | GFX ms | List generation ms | Present p95 / p99 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Andross first phase, 60 Hz control | 59.33 | 13.93 | 14.01 | 1.29 | 20.45 / 20.88 |
| Andross first phase, 60 Hz enabled | 59.33 | 13.93 | 14.01 | 1.30 | 20.38 / 20.94 |
| Andross brain, 60 Hz control | 31.88 | 21.37 | 21.49 | 8.52 | 38.67 / 51.60 |
| Andross brain, 60 Hz texture reuse only | 37.03 | 18.13 | 18.24 | 8.56 | 34.51 / 38.21 |
| Andross brain, 60 Hz enabled | 46.15 | 18.26 | 18.37 | 2.31 | 28.24 / 32.68 |
| Andross brain, 30 Hz control | 29.42 | 21.53 | 21.64 | 7.97 | 38.58 / 47.25 |
| Andross brain, 30 Hz enabled | 30.08 | 17.98 | 18.08 | 2.15 | 33.68 / 34.56 |
| Zoness, Accurate 60 Hz control | 59.87 | 13.15 | 13.27 | 0.81 | 20.74 / 22.28 |
| Zoness, Accurate 60 Hz reuse | 59.87 | 13.13 | 13.25 | 0.80 | 20.70 / 22.19 |

The texture-only arm confirms that material reuse accounts for about
3.2 ms of frontend savings with the original game-side wave. The wave
accounts for the separate list-generation gain. The remaining generic
quad work puts mean GFX above one refresh period in the brain fight
at 60 Hz.

The active ME mixer submitted audio in each run. Both main arms at 30
and 60 Hz recorded zero audio output errors and five cumulative
starvations since boot. The baseline first phase matched the delivered
rate and mean GFX time with both changes enabled.

The unified, GU-only and PSPGL-only builds passed, along with the
retained generator and n64psp host tests. The unified release PRX booted
in Accurate GU, Fast GU and Fast PSPGL. The Fast GU boot confirmed
powered lighting and persistent vertices with side clipping off.

The separate 30 Hz visual run compared 18 matched poses. Sixteen pairs
differed by at most ten pixels outside the FPS overlay. The other two
included larger differences in the introductory effects and radio
window. The captured tentacle motion, silhouettes and colour matched
visually. Framebuffer export ran separately from the timing tests.

For a manual PSP check, enter the Venom 2 brain encounter in Fast GU with
audio enabled and switch between 30 and 60 Hz in the PSP menu. Watch the
tentacles during the reveal and camera turn. In Accurate GU, the same
fight uses texture reuse with the original wave calculation.

[Raw captures](../build/experiments/andross-brain/captures/) ·
[Matched PSP frames](../build/experiments/andross-brain/captures-visual/compare-144.png) ·
[Commands](../build/experiments/andross-brain/commands.txt)

### Follow-up on repeated draw work

Checking the linked PSP call sites confirmed that `SIN_DEG` and `COS_DEG`
enter software-double implementations even though the game passes floats.
The Andross wave is the strongest confirmed render-side instance at 300
calls per draw. The Zoness spike-ball chain has up to 50 sine/cosine pairs
per draw, and the Katina enemy wobble calls sine on its conditional draw
path. The starfield computes one pair outside its star loop. The linked
build also confirmed implicit promotion in title-card drawing and in
water-spray velocity setup. Those sites, simulation and weapon maths
keep their original arithmetic.

Accurate GU now evaluates the original Andross wave polynomial with
single-precision Allegrex operations. Split-constant range reduction
covers radians in ±8,192 and the original routine handles other inputs.
Fast GU keeps its accepted VFPU implementation and PSPGL uses the
original sine. `visual_sine=off` selects the original routine in either
GU quality. The host sweep compared 1,085,889 values including both
in-game bend rates and observed a maximum absolute difference of
1.20e-7.

Meteo's crusher beam uses the existing qualified-leaf path for subsequent
rings while preserving each ring's colour, matrix, geometry and order.
`repeat_texture_block=off` selects the full list. The Area 6 Gorgon
limb has another load inside its geometry, and the silver ring and
checkpoint leaves manage palettes. Those cases need different state
proofs and keep their full lists.

The PSP sweep reproduced the host error bound and found zero differences
on the sampled out-of-range calls. Disassembly shows single-precision
instructions throughout the in-range path. The same-binary timing runs
used 60 Hz and Async audio.

| Workload | Delivered FPS | Mean GFX ms | List generation ms | Present p95 / p99 ms |
| --- | ---: | ---: | ---: | ---: |
| Accurate Andross brain, legacy → single precision | 34.49 → 42.30 | 20.59 → 20.53 | 7.76 → 2.35 | 34.34 / 38.57 → 30.36 / 32.82 |
| Accurate Meteo ring phase, original → reuse | 59.49 → 59.72 | 13.10 → 12.84 | 1.26 → 1.28 | 20.26 / 20.69 → 20.32 / 20.72 |

The matched Andross end frame differed only in the FPS overlay and radio
portrait. The first-phase mean frontend stayed within 0.06 ms. The Meteo
harness advanced the initialized boss to its ring phase and let it run.
At the busiest matched frames, reuse removed 152 commands. The Meteo
end framebuffer differed only in the FPS overlay. Both workloads had
active ME audio with zero output errors.

The Bolse ground trial skipped identical loads between consecutive
visible tiles. It saved about 28 commands per presentation, but both
run orders gave slower whole graphics tasks. The original and reverse
controls measured 25.44 and 25.54 ms. Reuse measured 25.76 and 25.84 ms.
The trial was removed. In Meteo, affected matched frames across three
parts of the existing capture saved 0.36, 0.48 and 0.06 ms of mean GFX
time, respectively. The full-window mean improved by 0.26 ms at the
refresh cap, so ring reuse stays enabled.

### Removing software doubles

This supersedes the scoped trials below. The diagnostics that follow kept the
legacy arithmetic in simulation, which left a cost in every `SIN_DEG` and
`COS_DEG`.

- `__sinf` and `__cosf` use single precision through ±1,048,576 radians. The
  error is about 1.2e-7 through ±8,192 and stays within one step of the input
  beyond that. `gGameFrameCount * 20` degrees passes 8,192 radians after 13
  minutes at 30 ticks per second, so a shorter range would slow down long
  sessions. Double arithmetic remains for larger angles only.
- The PSP copy of libultra's polynomial had mistyped coefficients and was wrong
  by up to 6e-5, so `cos(0)` returned 1.00006. The comparisons below agree to
  1.2e-7 because both sides shared them. `src/psp/tests/test_trig.py` checks
  against the host's sine and cosine.
- `src/engine`, `src/overlays`, `src/sys` and `src/audio` build with
  `-fsingle-precision-constant`. The affected thresholds are random chances and
  velocity limits that do not rely on the extra digits. libultra is excluded
  because the flag would round the constants of the large angle reduction.

The warning flags cannot see doubles declared inside a function. The linked
binary shows them:

```
psp-objdump -d build/psp/unified/starfox64.psp.elf | awk '/^[0-9a-f]+ <.*>:$/{f=$2} /<__(adddf3|subdf3|muldf3|divdf3|extendsfdf2|truncdfsf2)>/{n[f]++} END{for(i in n)print n[i],i}'
```

Only the large angle fallback, the fault screen, libc and unused PSPGL entry
points should appear.

GU Fast at 222 MHz with skinned actors, single runs of one binary:

| Workload | Simulation ms | Simulation to Fresh ready ms | Repeats | Distinct frames/s |
| --- | ---: | ---: | ---: | ---: |
| Aquas, legacy trig | 12.87 | 29.45 | 90 of 451 | 47.98 |
| Aquas, single precision trig | 7.35 | 23.85 | 37 of 449 | 55.00 |
| Aquas, with [hidden objects skipped](skinned-actors.md) | 6.62 | 21.60 | 8 of 451 | 58.88 |
| Macbeth, legacy trig | 4.49 | 17.44 | 11 of 1118 | 59.35 |
| Macbeth, both changes | 4.13 | 17.10 | 8 of 1118 | 59.51 |

The literal flag was on in every row. The Macbeth change in repeats is within
the variation between runs.

### PSP floating-point diagnostics

The PSP build enables `-Wdouble-promotion` and `-Wfloat-conversion`
as warnings. The pre-experiment build emitted 77 and 1,600 respectively.
Of the latter, 1,050 came from asset initializers. Many other conversions
are deliberate integer packing, quantization or game thresholds. For
example, matrix conversion truncates to the N64 fixed-point format, and
the fault screen correctly promotes float registers for printf. The
legacy sine and cosine do most of their work in explicit double locals.
Their cost is visible in disassembly even without a promotion warning.

The water-spray effect now multiplies its particle Z velocity by
`0.6f`, matching the precision of the X component. It uses this
velocity for the sprite's motion and fade, with no collision, damage or
player movement dependency. The PSP sweep over velocities within ±204.8
measured a maximum difference of 7.63e-6. The Area 6 backdrop uses the exact
single-precision literal `0.75f` on both axes. GCC had already
lowered that dyadic multiplication without double helpers.

An opt-in `-fsingle-precision-constant` object comparison covered
20 translation units selected from the warning and linked-call
inventories. Static software-double helper relocations fell from 218
to 58, including six across water-spray setup and its inlined caller,
30 in the Katina opening, ten in Arwing shot setup and six in the
legacy perspective builder. The flag also changes gameplay threshold
comparisons and audio calculations. Neither legacy trig routine
lost a double helper. The flag rounds their unsuffixed constants before
double argument reduction, so these routines require explicit protection
in any translation-unit experiment. The PSP and host both measured
maximum sine and cosine differences of about 0.000311 through ±8,192
radians and 1.898 at inputs near 100 million radians.
[GCC optimisation options](https://gcc.gnu.org/onlinedocs/gcc/Optimize-Options.html#index-fsingle-precision-constant)

The hardware opt-in trial scoped the flag to `fox_bg.c` and
`fox_effect.c`, preserving the legacy trig and projection routines.
The fixed-seed low-altitude Zoness comparison measured 50.77 FPS and
16.53 ms mean GFX in both arms, with Async audio. Direct linked helper
calls and tail calls fell from 468 to 460. The end framebuffer matched
outside the performance overlay and both arms recorded zero audio output
errors. The release uses the explicit literal corrections and the
diagnostic warnings.

The cosine prototype shares the float sine polynomial and reduces to the
nearest half-integer multiple of pi. The legacy cosine handles arguments
outside the same ±8,192-radian interval. This avoids adding pi/2 to a large
input before reduction. The PSP sweep measured a maximum absolute legacy
error of 1.2e-7 and zero sampled fallback mismatches for the protected
sine and cosine. The existing n64psp VFPU kernel converts radians
to quarter-turn units with 2/pi, so one full turn is 4. The Fast Andross
path reduces the input before that conversion. Its observed error suits
the Fast bend, while the scalar versions meet the tighter Accurate bound.
The Zoness spike-ball chain is a candidate for a shared visual sine/cosine
pair. Andross's backdrop samples only 32 discrete phases, and its integer
texture offsets are suited to an exact table rather than an approximation.
The release adds no new cosine caller or n64psp API.

[Captures and comparison commands](../build/experiments/render-repetition/) ·
[Warning inventory](../build/experiments/render-repetition/fp-probe/warnings-original.txt) ·
[Assembly comparison](../build/experiments/render-repetition/fp-probe/relocation-summary.txt) ·
[PSP numerical results](../build/experiments/render-repetition/fp-probe/numeric-psp.txt)

## Graphics task ownership for concurrent rendering — 26 November 2026

The [pinned OOT-PSP revision](https://github.com/z2442/oot-PSP/commit/afc762c4d1a30a4f71411720be486c035af3de35)
moves the entire display-list interpreter to the Media Engine. Its render
driver captures segment bases and interpolation sample indices at submission.
A task can run several paced passes while Allegrex works on the next tick.
The ME runs scalar transforms and writes an uncached GU list. Allegrex
advances its stall address and handles list rollover and texture fences. The
worker services audio every 256 commands and during service calls. The
reported improvement comes from overlap. The interpreter takes longer on
the ME, and the change uses scalar math. See the
[architecture notes at that revision](https://github.com/z2442/oot-PSP/blob/afc762c4d1a30a4f71411720be486c035af3de35/docs/psp-me-render.md)
and [mcidclan's shared GU-list sample](https://github.com/mcidclan/psp-media-engine-custom-core/tree/main/samples/gu-shared-list).
The commit attributes its handoff and fault handling to mupen-psp. The cited
mupen-psp source was unavailable in the public repositories checked.

### Storage and lifetime

The optional third `GfxPool` gives the producer space for a complete tick
while the submitted presentation retains its task and predecessor. Each
pool already owns the task header, display lists, viewports, lights and
matrices. A history-only allocation would leave the task storage conflict
or require a copy of the predecessor's matrices. Each sample records the
actual predecessor slot and validates its generation, reset epoch, scene
and VI interval. Preparation binds the selected pair to the task. A
matrix invalidation for an actor or terrain row goes into the new sample's
bitset. A reset changes the recording epoch. Older submitted samples and
their starfield snapshots remain valid through consumption.

Aquas boss muscle vertices follow the graphics pool index. Starfield and
spectate pose storage follow the same pool count. Mutable data outside the
pools still has a producer fence. Examples include Macbeth and Zoness
terrain and its nested lists, scrolling texture pixels, the generated
texture buffer and map replay state. GU releases these inputs after
traversal and overlay preparation. Its GE list uses converted GU vertices,
decoded texture storage and retained renderer-owned geometry. PSPGL
releases the fence at the end of presentation. Pool ownership lasts until
the existing task completion message. The scheduler still admits one
presentation and replaces its pending sample with the latest completed
simulation tick. The VI policy, N64 task completion and display buffer setup
follow the existing paths.

| Additional static storage | Bytes |
| --- | ---: |
| Graphics task pool | 175,440 |
| Interpolation history and invalidation bits | 18,612 |
| Starfield snapshot | 9,008 |
| Aquas muscle vertices | 896 |
| Spectator pose tag | 16 |
| Total symbols | 203,972 |

The release ELF adds 203,968 bytes of BSS after alignment and 204,160 bytes
to the end of its load image, about 199.4 KiB of main RAM. Census builds add
the same pool storage and their separate instrumentation. The PSP Go
reported 1,880,064 free system bytes and a 1,835,008-byte largest block
during these captures in both arms. The SDK reserves system memory outside
its libc heap, so those values do not measure the heap capacity lost to
the extra pool. The PSP-1000 runtime heap check remains open. Keep two
pools as the default. Four enlarged interpolation routines now use
ordinary text placement and the pinned matrix resolver kept its address.
The Aquas retained-source fingerprints were refreshed after reviewing the
vertex storage change. One pre-existing stale-source warning remains for
the `aActorSuppliesDL` leaf in `fox_enmy.c`.

### PSP Go validation

Use the commands in
[commands.txt](../build/experiments/gfx-task-pools/commands.txt) and the
[raw captures](../build/experiments/gfx-task-pools/captures/). Both pool
counts pass the host cadence, fallback, wrap and topology tests. The
three-pool test records an actor-slot reuse and a reset while the old pair
is bound, then resolves the old matrices and exercises the next sample's
fallback.

Census kind 0 includes the pool count and total `GfxPool` bytes in
columns `g,h`. Kind 4 reports game-update duration, an outstanding task
at simulation admission, the new pool and the simulation VI deadline in
`a,b,c,d`. Kind 9 reports completion-wait time in microseconds and a
bitmask in `a,b`. Mask bits 1, 2 and 4 indicate current-pool conflict,
previous-pool conflict and the shared-input fence. Bits 8, 16 and 32
indicate the presentation, settings and exit boundaries. The scheduler
consumes already-posted completions before classifying simulation waits.
The sample scripts capture 240 simulation ticks and 195 in the Andross
brain phase. The timing summary omits the first second.

| Accurate GU on PSP Go | Target | FPS 2 / 3 pools | p95 interval (ms) 2 / 3 | p99 interval (ms) 2 / 3 |
| --- | ---: | ---: | ---: | ---: |
| Corneria, Async | 60 Hz | 59.980 / 59.979 | 20.292 / 20.368 | 20.902 / 21.029 |
| Bolse, Async | 60 Hz | 29.763 / 30.045 | 42.273 / 41.067 | 48.657 / 46.118 |
| Aquas, Async | 60 Hz | 39.964 / 40.693 | 32.437 / 31.892 | 35.304 / 34.043 |
| Aquas, Off | 60 Hz | 46.683 / 47.273 | 28.313 / 27.862 | 28.777 / 28.219 |
| Aquas, Async | 30 Hz | 29.973 / 29.974 | 41.175 / 40.917 | 42.217 / 41.735 |
| Andross brain, Async | 60 Hz | 44.048 / 45.116 | 26.348 / 25.736 | 28.176 / 27.664 |

The Bolse control waited three times on the preceding sample, for 1.860 ms
in total. The three-pool arm had zero pool waits. It admitted 13 simulation
ticks while the preceding task was outstanding, compared with 11 in the
control. The overlap between game update and the GU submit interval was
805 μs across the whole three-pool measurement, compared with 488 μs.
Corneria, Aquas and Andross admitted zero such ticks and recorded zero
pool waits. Their end-to-end differences therefore have no observed
pool-wait mechanism. The two arms processed an average of about 30
simulation ticks per second in Corneria, Bolse and Andross and 20 in Aquas. Late Bolse wakes missed 10 simulation deadlines in
both arms and used the existing catch-up path. The 60 Hz Aquas captures
missed presentation slots while retaining simulation cadence.

Matched gameplay captures in all four scenes had pixel
differences only in the performance overlay's top seven rows. The steady
capture windows recorded zero missing-history fallbacks. Topology mismatches
continued to select per-matrix fallback without dropping a presentation.
A separate Aquas run reset the history at tick 316. Two midpoint attempts
retained the previously displayed image, and interpolation recovered at
the next valid sample pair.
Per-arm render-only counts, deadlines, waits and image comparisons are in
[summary.csv](../build/experiments/gfx-task-pools/summary.csv) and
[images.txt](../build/experiments/gfx-task-pools/images.txt).

The packaged release PRXs booted in two-pool GU Accurate, three-pool GU
Fast and three-pool PSPGL Accurate. PSPLink memory reads confirmed the
active backend and quality in each boot. The archive includes the
[boot screenshots](../build/experiments/gfx-task-pools/captures/smoke-preview.png).
Visual acceptance of the three-pool path is complete. Two pools are the
production default and the third remains available for future concurrency
work. PSP-1000 heap headroom and physical suspend and resume are deferred.
Further buffering changes require evidence of a significant scheduling
bottleneck.

### ME feasibility

The current main event thread calls the renderer synchronously and also
forwards the VI wake to the graphics scheduling thread. VBlank interrupts
can advance the clock during interpretation, but game scheduling generally
sees the wake after that interpretation returns. An ME driver would have
to release the main event thread while a presentation is in flight. The
existing shared-input fence would still block simulation until the worker
finished reading the mutable sources. The next tick needs owned copies or
per-source fences for those inputs and an explicit drain for scene
transitions and renderer facade calls. The frontend already resolves its
local segment table from the task's display-list commands. That table and
its backing regions must survive any handoff.

The linked GU path still reaches VFPU kernels through packed T&L, directional
lighting, matrix multiply and libc copy. The retained-source cold path
allocates and performs cache maintenance. GU device start and finish,
GE enqueue, stall updates and fences require Allegrex services. Texture
uploads currently write backend-owned RAM and EDRAM arenas. The shared
producer would need cache-line-isolated arenas and writable state, GE-visible
command publication and Allegrex-mediated EDRAM writes. The pool stride is
16-byte aligned in this patch and can share ME cache lines across owners.
The present code is an Allegrex-only ownership boundary.

A shared worker would need to service pending audio by measured time to the
next mixer deadline and preserve the existing mixer completion ordering.
Off, Sync and Async need explicit ownership transitions. Separate worker
failure, producer cancellation and GE drain acknowledgements are required
before reusing memory after timeout or suspend. The OOT-PSP timeout branch
disables future ME submissions and returns without a worker-stop
acknowledgement. SF64 needs separate acknowledgement before returning
ownership to Allegrex.

### Scalar feasibility on the PSP Go

A single diagnostic binary switched four frontend call sites between their
ordinary VFPU path and the existing scalar matrix multiply, directional
lighting and packed transform and projection kernels. It kept the GE
paths, the game-side VFPU code and the VFPU-capable copy path. Audio was
Off for both arms. This measures the geometry math penalty on Allegrex.

| Scene | Mean frontend (ms) VFPU / scalar | FPS VFPU / scalar | p95 interval (ms) VFPU / scalar |
| --- | ---: | ---: | ---: |
| Aquas | 17.700 / 20.544 | 47.500 / 41.252 | 27.806 / 31.131 |
| Bolse | 21.328 / 24.089 | 38.242 / 34.000 | 31.298 / 34.421 |

On the measured scalar costs, even complete overlap of the next game tick
would leave about 0.44 ms in Aquas and 1.97 ms in Bolse to match the existing
audio-off frame period after the measured GU submit tail. These are
optimistic budgets that exclude cache handoffs, services and ME audio
work. Both scalar frontend costs alone exceed the 16.68 ms 60 Hz period.
The exact ME timings remain unknown. Together with the shared-input fence
and the limited observed overlap, this leaves insufficient evidence to
build out an ME render worker in this pass. The validated milestone is
three-pool task ownership with Allegrex GU and PSPGL. Revisit moving the
interpreter when a representative renderer can sustain a lower scalar
cost with the accepted GE paths and when mutable inputs can be published
within the resulting frame budget.

The existing n64psp scalar matrix, packed T&L and lighting implementations
are the first reuse candidates. Add explicit scalar entry points, portable
cache-range publication and shared GE list support once a working caller
proves the interface. Keep presentation cadence, task ownership and scene
barriers in SF64. Price any VME work against measured ME scalar bottlenecks
after concurrent rendering exists.


The ME renderer remains deferred. The scalar control ran on Allegrex.
Mutable-input ownership and synchronous VI delivery still need to be
resolved for a concurrent worker. OOT-PSP is investigating VME acceleration
for its ME renderer. Revisit the cost once that work provides new evidence.

## Post-Andross reunion black fog

The Venom 2 diagnostic reuses the escape transition and seeds its random
state before entry. It records the tunnel exit and reunion as separate
cutscene states. The original PSP Go capture (native GU, Accurate, 60 Hz,
Async) put about 114 ms per presentation in the frontend when the team
formation appeared at state 4 tick 220. Game update and display-list
generation took 2.7 ms combined and the GU finish/sync tail took 0.23 ms.
Meteo's opening averaged 12.1 ms in the frontend.

Texture-cache work including uploads and the GE stall-address calls took
about 1.2 ms combined in this window. No texture invalidations were
observed there. Skipping the Great Fox hull saved approximately 5 ms.
The escape transition frees all 200 all-range scenery slots at tick 150
and turns off the previous backdrop. Timing individual lists identified
repeated millisecond-scale work inside the newly spawned formation's
Arwing sublists, including small parts such as flaps and guns.

The renderer's black-fog curve fit uses 23 samples and up to 25 minimax
feasibility passes. The old one-entry cache retained accepted fits only.
The Arwing draws inherited black fog from the cutscene and requested a fit
which the solver rejected. The old-cache control spent a mean 97.17 ms
per frame making 37.82 rejected fits at state 4 ticks 220–339. Later in
state 5, it still spent 73.25 ms per frame in rejected fits at ticks
340–529. Repeated fog resolution explains the bulk of the frontend time.

The shared frontend now uses a four-entry round-robin cache keyed by the
four projection terms used for fog and the N64 fog multiplier and offset.
Entries retain either the fitted endpoints or the rejection status. Failed
fits still go through the existing fallback, and accepted fits still use
the existing endpoints. The PSP ELF uses 148 bytes of static storage
for the cache and replacement index, up from 32 bytes. Both quality
settings use the same solver and cache.

### PSP Go comparison with Async audio

The same diagnostic PRX selects the original cache or the four-entry
cache at runtime. The table reports presented frames over elapsed time,
nearest-rank p95 and p99 present intervals, and mean frontend and fog-fit
time. Each reunion window matches cutscene ticks. The scheduler presents
more samples per tick once stalls are removed. The simulation and
presentation settings are identical within each pair.

| Scene and tick window (Accurate, 60 Hz) | FPS old / new | p95 ms old / new | p99 ms old / new | Frontend ms old / new | Fog-fit ms old / new |
| --- | ---: | ---: | ---: | ---: | ---: |
| Formation, state 4 ticks 220–339 | 8.26 / 53.05 | 126.58 / 21.69 | 133.45 / 24.59 | 114.51 / 16.34 | 97.17 / 0 |
| Reunion, state 5 ticks 340–529 | 10.62 / 54.81 | 123.22 / 22.00 | 128.03 / 23.53 | 89.15 / 15.59 | 73.25 / 0 |
| Reunion, state 5 ticks 530–1389 | 18.59 / 58.01 | 119.65 / 20.20 | 122.37 / 21.94 | 50.46 / 13.09 | 37.50 / 0 |
| Meteo opening | 57.28 / 57.32 | 21.56 / 21.53 | 24.01 / 23.84 | 12.35 / 12.32 | 0 / 0 |

In the formation window, mean update/list generation remained 0.84/1.83 ms
and the GU finish/sync tail remained 0.21 ms with the new cache. One
rejected fit filled the cache during the preceding escape. The next two
states reused it through tick 1389. The old-cache capture had 225
intervals above 100 ms in states 4 and 5. The new-cache capture had none.
Meteo issued no fits during its measured opening and provides a
low-pressure control.

| Formation with the new cache and Async | FPS | p95 ms | p99 ms | Mean frontend ms |
| --- | ---: | ---: | ---: | ---: |
| Accurate, 60 Hz | 53.05 | 21.69 | 24.59 | 16.34 |
| Fast, 60 Hz | 59.38 | 20.84 | 25.09 | 13.22 |
| Accurate, 30 Hz | 29.89 | 34.77 | 42.63 | 16.06 |
| Fast, 30 Hz | 29.90 | 34.97 | 42.22 | 12.93 |

At reunion tick 450 the original Accurate 60 Hz framebuffer and the
corrected Accurate 30 Hz framebuffer match across all scene pixels.
The 259 different pixels fall in the FPS overlay at rows 0–6. The two
60 Hz images at that tick capture different interpolation samples and
provide a side-by-side visual check.
[Tick 450 frame comparison](../build/experiments/reunion/captures/reunion-tick450-old-new.png)

Sector Z independently confirmed that multiple cache entries matter.
With Accurate, GU, 60 Hz and Async, the first 420 simulation ticks of
the level alternated an accepted and a rejected fit on every measured
presentation. The old cache spent 2.39 ms per frame on fitting. The new
cache warmed with three fits across 838 presentations. Mean frontend
time fell from 8.83 to 6.51 ms at an already capped 59.97 to 59.98 FPS.
The p95/p99 intervals were 18.34/18.88 ms before and 18.38/18.89 ms after.

[Reproduction commands and fixture notes](../build/experiments/reunion/commands.txt)
include the same-binary, quality and cadence controls. The
[raw capture archive](../build/experiments/reunion/reunion-captures.tar.gz) includes timing CSVs,
RGB565 framebuffers and PSPLink logs. A hardware spot check is to watch
the formation and radio exchange through the transition into the
credits in Accurate and Fast, with Async audio and both presentation
rates.

`make -j12 psp` rebuilt the unified package. PSPLink booted the exact
executable payload from the EBOOT on the PSP Go with both GU and PSPGL.
The smoke check read back each active backend and captured the prologue.
[Unified EBOOT](../build/psp/unified/EBOOT.PBP)
[GU and PSPGL boot captures](../build/experiments/reunion/captures/release-gu-pspgl.png)

## Bolse center-facing frontend work

The current two-pool build was measured on PSP Go with GU, 60 Hz
presentation and Async audio. The seeded Bolse opening measured 35.51 FPS
in Accurate and 37.70 FPS in Fast over simulation ticks 25–210. Mean
frontend times were 22.14 and 20.83 ms. A longer 25–480 tick capture
averaged 47.05 and 47.98 FPS because it includes the later edge views.

The spatial follow-up records camera direction, horizontal distance to
the tower and actual display-list visits. The center group aims within
30 degrees of a point 400 units above the base, stays within 6000 units
horizontally and calls the shield list. The edge group aims more than
45 degrees away, is at least 6000 units away and has zero shield-list
calls. The remaining frames form the transition group.

In the Accurate source capture, center and edge frontend times were
23.14 and 8.75 ms. Their p99 presentation intervals were 40.65 and
23.81 ms. The base, arcs and shield themselves cost 1.98, 1.62 and
1.08 ms from the center. At the edge the body and shield lists are
absent and the same six arc calls cost 0.50 ms combined. These lists
explain about 4.18 ms of the 14.39 ms frontend difference. The final GU
finish/sync tail averaged 0.11 ms in the center and 0.09 ms at the edge.

Using the tagged tick ranges in the separate sampled profile, generic
triangle emission rose from 1.68 ms at the edge to 5.74 ms in the center,
including state, texture and clipping work. Clipping rose from 17 to 89
calls per presentation and from 0.53 to 2.53 ms inclusive. Vertex loads
rose from 0.87 to 3.60 ms and texture preparation from 0.65 to 2.22 ms.
Matrix handling and retained continuation scans reached 0.70 and 0.29 ms
in the center. No fog-cache misses were measured. These overlapping
timings show a broad increase in frontend traversal work. The same-binary
A/B timings use the light capture build.

The clipping change confines projected polygon bounds and W-ratio
statistics to logging and renderer diagnostics. The release path still
counts generated vertices. Face culling divides each fan vertex's X and
Y by W once and reuses the results for adjacent triangles. It skips
these divisions when face culling is disabled. Polygon construction,
winding, clipping planes, texture coordinates and emitted vertices use
the original arithmetic.

### Same-binary PSP Go comparison with Async audio

| GU view at 60 Hz | FPS old / new | p95 ms old / new | p99 ms old / new | Mean frontend ms old / new |
| --- | ---: | ---: | ---: | ---: |
| Bolse center, Accurate | 34.08 / 34.94 | 36.24 / 35.23 | 41.06 / 39.26 | 23.13 / 22.53 |
| Bolse center, Fast | 35.61 / 36.79 | 35.66 / 34.17 | 42.05 / 37.77 | 22.13 / 21.32 |
| Bolse edge, Accurate | 59.83 / 59.82 | 23.06 / 23.11 | 23.69 / 24.16 | 8.73 / 8.65 |
| Bolse edge, Fast | 59.85 / 59.81 | 23.29 / 23.30 | 23.84 / 24.04 | 8.25 / 8.16 |
| Aquas, Accurate | 39.84 / 40.90 | 32.96 / 32.32 | 34.74 / 33.52 | 21.09 / 20.53 |

The center runs use ticks 105–243 and the edge runs use ticks 405–480.
Equal weighting of the simulation ticks common to both center runs gives
frontend savings of 0.56 ms in Accurate and 0.90 ms in Fast. Edge views
remain capped at 60 Hz. In both quality settings the Bolse tick-250 framebuffers match
pixel-for-pixel below the FPS overlay.

Aquas kept normal interpolation for timing. A separate visual run
captured the completed GU draw buffer at the exact tick-250 simulation
sample in both arms. It matched pixel-for-pixel below the FPS overlay.
PSP Go boot checks read back the active GU and PSPGL backends from the
unified EBOOT's executable payload. The production build uses
`make -j12 psp`.

[Raw captures and fixture](../build/experiments/bolse-amplification/bolse-captures.tar.gz)
include view tags, per-presentation timings, framebuffers and PSPLink
logs. [Reproduction commands](../build/experiments/bolse-amplification/commands.txt)
include the normal timing and exact-sample visual runs. On hardware,
check the force field and electric arcs while approaching the center
and through the turn to the edge in both quality modes.
[Unified EBOOT](../build/psp/unified/EBOOT.PBP)

## Bolse structural ceiling for render-only reuse

The pilot tests whether a presentation can reuse renderer work from
the preceding submission of its simulation task. The existing AOT leaves
already remove interpreter dispatch for qualified immutable list bodies.
Retained meshes also compile material spans and indexed geometry.
Fallback still handles viewport bounds and outgoing N64 vertex slots,
and the retained backend still requires per-instance state and current
texture ownership. The GU replay cache is used for the HUD. It copies
packet vertices and state, checks texture generations and rejects indexed
retained-mesh capture. These mechanisms still resolve view-space vertices
for each interpolation sample.

The seeded centre and edge windows were tested at 60 Hz with Fast GU
and normal Async audio on the PSP Go. The scheduler tags each submission
from a newly built task or the reusable task. Mode C renders normally.
The omission arm skips the complete display-list frontend only on
render-only submissions. It preserves task, scheduler and audio handling
and can swap a buffer with no scene prepared for that presentation.
Its rate therefore measures synthetic swaps.

The centre control delivered 37.26 FPS and spent 21.16 ms in the frontend.
It issued 138 new-task and 35 render-only presentations. A repeat averaged
19.37 ms in the frontend, representing 3.92 ms per presentation at the
control mix. The original new-task rows averaged 21.62 ms. In the omission
arm the new-task frontend still averaged 21.33 ms. The arm finished 139
ordinary and 122 synthetic swaps at 56.28 swaps/s. Its p95/p99 were
34.83/37.84 ms, compared with 33.52/39.50 ms for the control.
The slower intervals occur on the new-task path. A high swap rate can
coexist with those intervals because synthetic repeats finish in pairs
with the slower presentations.

The matrix audit matches CPU vertex loads against the preceding
new-task traversal by call ordinal, source address, slot and count.
It then compares the resolved modelview and projection byte-for-byte.
At the Bolse centre, 42,721 of 44,126 render-only loaded vertices had
matching calls (96.8%). Only 2,391 also passed both matrix comparisons
(5.4%). The edge figure was 3,895 of 31,697 (12.3%). Matching the
matrix pair is an eligibility check for exact reuse of transformed
vertices. Lighting, vertex contents and texture generation would still
need validation. Native indexed draws are outside this CPU-load audit.

New-task presentations frequently used the halfway sample, while all
observed Bolse render-only presentations used the current sample. The
repeat shares command structure, but a cache of resolved view-space
geometry would miss most of those loads. Predecoding the repeated
command stream would still leave per-sample transforms, clipping and
draw preparation. In the centre, a repeat-only cache would have to
recover over three quarters of all repeat frontend time to save 3 ms
per presentation at the control mix. Even total omission moved the
p99 by 1.66 ms. These results close the repeat-only replay pilot for
Bolse. A throughput improvement of the requested size needs to reduce
work on new-task presentations as well.

At the Bolse edge the control sustained 59.80 FPS. Omission reached
59.65 swaps/s and shifted the p99 from 24.65 to 31.06 ms. In Aquas,
the 1100-row omission buffer ended at tick 393, so the timing
comparison uses ticks 25–393 for both arms. The control delivered 42.08
FPS at p95/p99 of 31.19/32.64 ms. Omitting 731 repeats reached 59.60
synthetic and ordinary swaps/s combined, with p95/p99 of 46.36/47.26 ms.
New-task frontend remained 20.47/20.33 ms. In the common window 5,253
of 701,749 repeat loaded vertices passed the audit's matrix and call
checks (0.7%). Async ME audio stayed active and the captures had zero
output errors.

The rendered control and matrix-audit framebuffers match below the
FPS overlay at tick 250 in both scenes. The audit adds matrix copying
and comparison, so control timing comes from the arm with that work
disabled. The unified production package rebuilt with `make -j12 psp`
and matched the SHA-256 of the accepted clipping release previously
booted on hardware in GU and PSPGL.

[Raw captures and diagnostic fixture](../build/experiments/bolse-structural/structural-captures.tar.gz)
include the exact scheduler flags, interpolation counts, framebuffers
and hardware logs. [Reproduction commands](../build/experiments/bolse-structural/commands.txt)
describe all three modes.
[Bolse comparison](../build/experiments/bolse-structural/captures/bolse-fast-control-and-audit.png)
and [Aquas comparison](../build/experiments/bolse-structural/captures/aquas-fast-control-and-audit.png)
show the two rendered arms side by side.

## Bolse central structure and enemy isolation

The Fast GU fixture runs at 60 Hz with normal Async audio on PSP Go.
It compares centre-facing simulation ticks 105–243 and edge ticks
405–480. The runtime comparison arms live in the same diagnostic PRX.
An unpartitioned rendering control retains the ordinary batching
boundaries and measures the overhead of the isolation fixture.

The game issues its usual draw requests. The renderer opens a scope
around the base body, each electric arc list, the shield list or an
enemy model. Both timing arms drain open batches at identical scope
boundaries. An omission keeps Fast3D and AOT traversal, texture work,
material resolution, CPU vertex loads and the retained final-slot
policy. It skips generic triangle clipping and vertex emission after
effective state resolution. For retained meshes it suppresses the
final draw after material and stream preparation. The resulting
timing differences price the output portion of each object. The
complete timed control scope estimates the larger amount available
if a future path can also replace its setup and vertex work.
The enemy arm covers all-range enemy fighters, shield reactors and
laser cannons. Their shadow draws remain present.

### Centre-facing PSP timings

| Diagnostic arm | Delivered FPS | p95 ms | p99 ms | Mean frontend ms | Frontend saved per matched tick |
| --- | ---: | ---: | ---: | ---: | ---: |
| Normal | 36.60 | 35.02 | 40.25 | 21.45 | — |
| Base omitted | 37.69 | 33.59 | 37.78 | 20.80 | 0.70 ms |
| Force field omitted | 37.33 | 33.81 | 43.23 | 21.00 | 0.45 ms |
| Electric arcs omitted | 38.08 | 34.02 | 39.06 | 20.60 | 0.78 ms |
| Base, arcs and field omitted | 40.82 | 30.92 | 33.85 | 19.13 | 2.42 ms |

With all three omitted, the camera and shield-state tags match at all
138 shared ticks. Unselected draws were 86.0 in both arms and unselected
texture preparations were 135.7 and 135.6 per presentation. Unselected
loaded vertices were 888.8 and 888.6. These matched counters limit the
impact of downstream batching and texture differences in the comparison.
The force-field-only p99 worsened despite a lower mean frontend time.
Each of the central omissions sustained about 59.8 FPS at the edge.

The normal centre capture measures the body at 1.67 ms, the arcs at
1.80 ms and the shield at 1.11 ms for 4.57 ms total. The body entered
retained rendering on 49.4% of visits. The shield has retained coverage
and recorded no admission in this window. Its scrolling texture and
material processing remain live. Each arc uses the same 32 authored
single-triangle commands with a changing vertex source. Six arcs load
252 vertices in every frame, including the edge where their triangles
produce zero draws. The edge arc scopes take 0.44 ms combined. Eliminating
only arc processing at the edge therefore has a small ceiling.

### Enemy actors and the remaining workload

Suppressing the selected enemies yielded 38.08 FPS and p95/p99 of
34.06/37.20 ms in the centre. Mean frontend time was 20.54 ms, a
0.95 ms saving with equal weight per common tick. It held 59.82 FPS
at the edge. The full timed enemy scopes totalled 2.36 ms in the
centre control. The fighter, reactor and cannon class totals were
1.03, 0.50 and 0.83 ms. The normal scopes visited six fighter slots,
six reactors and twelve cannons per presentation, including off-screen
actors. The selected fighter model `aBoFighterDL` was called about
2.82 times per presentation and entered retained drawing about
2.12 times. This is a smaller concentration of repeated work than
the thirty-instance Venom stress capture.

The original fighter commit `22d973d0` reports about 0.5 ms less
GFX time in a heavy Venom 1 scene. The later paused thirty-fighter
retained trial measured 20.0 ms for the already compiled control
and 18.6 ms for the retained arm. The prior ordinary Bolse fighter
AOT A/B/B/A showed a mean presentation interval of 19.638 versus
19.572 ms and a small GFX regression.
[Historical fighter notes](codex/asset_aot.md#venom-result-and-paired-control)

The centre control spent 14.52 ms of its 21.45 ms frontend outside
the six target scopes. The unselected work included about 865 CPU
loaded vertices, 50 clipping-path triangles, 85 draw submissions
and 134 texture preparation attempts per presentation. The equivalent
edge figures were 171, 17, 53 and 76. The remaining workload includes
scene geometry and its material and texture processing across many
lists. A related optimisation would need a wider recoverable workload
than any one of the central objects or enemy classes measured here.

A separate 166-presentation leaf audit counted models that issued vertex
or triangle work, with zero attribution-table overflow.

| Enemy class | Models issued per presentation | CPU vertices per presentation in timing control | Triangles reaching emission or retained draw |
| --- | ---: | ---: | ---: |
| Fighter | 2.83 | 52 | 48 |
| Shield reactor | 0.69 | 76 | 18 |
| Laser cannon | 2.19 | 105 | 18 |

`aBoFighterDL` accounted for 0.67 ms per audited presentation and
352 of its 470 calls drew retained geometry. All 118 rejections were
bounds failures. Its accompanying `aOrbDL` used conventional AOT
for all 470 calls and took 0.16 ms. The cannon's two generic leaf lists,
`ast_bolse_seg6_gfx_B580` and `ast_bolse_seg6_gfx_7C50`, together
took 0.62 ms per presentation. The three reactor lists
`ast_bolse_seg6_gfx_5450`, `ast_bolse_seg6_gfx_A5C0` and
`ast_bolse_seg6_gfx_8200` took 0.39 ms combined. The leaf audit
reports inclusive time and runs separately from the omission A/B.

The unpartitioned control ran at 36.48 FPS, with 21.60 ms frontend
and 39.76 ms p99 in the centre. This puts the comparison's batching
perturbation near 0.15 ms in frontend time. The scope sizes and actual
omissions leave insufficient evidence for a several-millisecond
production change to a single central object or enemy class. This
pass keeps the accepted renderer. The unified EBOOT built with
`make -j12 psp` has the same SHA-256 as the clipping release
previously booted in GU and PSPGL.

[Raw captures and fixture](../build/experiments/bolse-isolation/isolation-captures.tar.gz)
include the centre and edge intervals, object counters and attributed
display lists. [Commands](../build/experiments/bolse-isolation/commands.txt)
reproduce the captures. The tick-185 comparisons show normal rendering
on the left and the diagnostic omission on the right.
[Central geometry](../build/experiments/bolse-isolation/captures/bolse-centre-comparison.png)
and [enemy models](../build/experiments/bolse-isolation/captures/bolse-enemy-comparison.png).

## Bolse remaining frontend accounting

The Fast GU, 60 Hz, Async PSP Go fixture marks the original command-source
boundaries, actor shadows, and the six existing object scopes. During
recursion a child category pauses its parent timer and restores it on
return. Thus the clock assigns each interval to one scope. The ordinary
batching arm charges any delayed flush to its execution site. A separate
arm drains at category boundaries and measures how much that changes
the attribution. Centre and edge refer to simulation ticks 105–243 and
405–480. Player and teammate ships includes the player-detail pass.

| Frontend category, ordinary batching | Centre ms | Edge ms | Increase ms |
| --- | ---: | ---: | ---: |
| Player and teammate ships | 6.267 | 2.957 | 3.310 |
| Other scenery, boss geometry and items | 1.912 | 0.174 | 1.738 |
| Central base | 1.396 | 0.000 | 1.396 |
| Force field | 1.032 | 0.000 | 1.032 |
| Enemy fighters | 1.030 | 0.007 | 1.023 |
| Electric arcs | 1.407 | 0.443 | 0.964 |
| Background, starfield and HUD | 3.948 | 3.141 | 0.806 |
| Laser cannons | 0.722 | 0.010 | 0.712 |
| All-range scenery | 0.744 | 0.071 | 0.673 |
| Shield reactors | 0.475 | 0.005 | 0.469 |
| Dynamic ground | 1.435 | 0.973 | 0.463 |
| Effects and projectiles | 0.273 | 0.037 | 0.237 |
| Actor and boss shadows | 0.196 | 0.000 | 0.196 |
| Frontend spans outside tagged categories | 0.271 | 0.275 | −0.003 |
| Unattributed timing remainder | 0.199 | 0.166 | 0.033 |
| **Total** | **21.308** | **8.258** | **13.050** |

Ships and background/HUD had the largest absolute centre costs.
Ships and other scenery/boss geometry led the increase among the
previously unselected categories. The ships category accounted for
372 additional CPU vertices and 30 additional vertex-load commands.
Other scenery/boss geometry accounted for another 190 CPU vertices
and 18 loads. Together those two categories explain about four fifths
of the original increase in unselected CPU-loaded vertices. The
separate drain arm adds 0.27 ms of frontend time in the centre and
still ranks ships first among unselected categories by both absolute
time and increase. Its ship difference is 2.57 ms. The ordinary versus
drained difference illustrates where delayed flush work crosses source
boundaries.

### Ship leaves and the complete rendering ceiling

The separate leaf audit assigns 1.47 ms per centre presentation to
`aAwBodyDL` alone. It accounts for 39,710 of 72,650 CPU-loaded ship
vertices across 166 presentations. The right and left wings and the
second laser gun each take about 0.37–0.39 ms. `aAwBodyDL` admitted 70
retained draws out of 279 calls, with 199 bounds and ten state
rejections. Every remaining body call used conventional AOT.
`aSpaceArwingAllRangeDL` used retained rendering on all 190 calls.
The repeated setup list `gRcpSetupDLs[29]` took 0.70 ms inclusive.
It ran about 48 times per presentation in this category.

Of the ship CPU inputs, 40,716 vertices (56.0%) belonged to entire
load generations with zero surviving generic-triangle references.
The time measured inside those loads totalled 0.44 ms per presentation.
This includes restored outgoing slots that had no later triangle
reference in the fixture. Some loads belong to partially visible
leaves. The count gives an upper bound on unnecessary transforms
before a conservative early-rejection proof or slot-liveness proof.

The next-largest increase among the other categories came from the
Bolse core skeleton. Its two repeated panel lists at `9DB0` and
`9F20` ran eight times each per centre presentation and took 0.68 and
0.34 ms respectively. The core body list at `9FC0` took 0.28 ms. All
three use generic traversal in this capture. They account for the
190 CPU vertices in that category. Whole loads with no surviving
triangle references accounted for 0.13 ms of CPU vertex time.

The matched omission selects eleven qualified Arwing mesh leaves
within the ship category. Both arms and the control drain around
these leaves. The output arm keeps traversal, material preparation
and vertex loads. The broader arm bypasses the leaf traversal and
uses its compiled material program to restore the outgoing texture
state. It restores the original final vertex slots when the
existing continuation proof cannot discard them. Derived state
is resolved on demand for the next draw. It retains the caller's
lights, matrix commands, gameplay and interpolation.

| Centre facing, Fast GU with Async | FPS | p95 / p99 ms | Mean frontend ms | Saved per matched tick |
| --- | ---: | ---: | ---: | ---: |
| Ordinary selected-leaf control | 37.06 | 34.99 / 40.39 | 21.17 | — |
| Arwing output suppressed | 39.59 | 33.00 / 37.11 | 19.69 | 1.50 ms |
| Arwing leaf traversal bypassed with outgoing state restored | 44.18 | 30.01 / 33.29 | 17.59 | 3.60 ms |

All selected visits qualified for the state replay. In the centre,
the selected cohort went from about 420 CPU-loaded vertices and
43 texture preparations to 95 CPU-loaded vertices and zero
preparations. The remaining loads restore live final slots.
On the 138 shared centre ticks, unselected draws averaged
79.85 versus 79.84, texture attempts 124.71 versus 124.73 and
loaded vertices 1399.93 versus 1397.95. These counters are an
end-to-end check on workload preservation across the diagnostic
arms. The edge counters for unselected work match exactly,
while the edge remained near 60 FPS.

The separate visibility capture finds 568 ship leaf invocations whose
valid loaded vertices all share a clip-plane reject and whose triangles
never reach the emission path. Together those invocations took about
0.34 ms per presentation, before the cost of a new admission test and
outgoing-state preservation. This is an optimistic bound for early
whole-leaf rejection in the measured view. The body uses 15 texture
block commands over 13 distinct textures. Its visible spans do need
material changes. Repeated setup and texture cache lookups still have
a cost, and the diagnostic ceiling removes them along with visible
geometry. The 3.60 ms result gives a ceiling for a broader design
that must draw those surfaces by another route.

### Arwing GE admission control

The Arwing-specific test used the existing Fast GE guard band only on
the selected mesh leaves. The body bounds count provided a reason to
test this workload. The control and trial used one binary. Both kept
the original near-plane and depth checks, material eligibility and
outgoing-slot rules.

Retained admissions rose from 11.83 to 14.81 per centre presentation
and the cohort shrank from 4.14 to 3.68 ms. CPU-loaded vertices fell
from 422 to 175. Draws rose from 37.4 to 49.0 and texture preparations
from 43.5 to 49.4. The whole frontend rose from 21.58 to 21.99 ms,
delivery fell from 36.43 to 35.83 FPS and p99 rose from 40.05 to
43.67 ms. Edge delivery remained 59.8 FPS. The matched tick-185
capture differs on 222 pixels below the FPS overlay. The entire
frontend and presentation data close this targeted candidate. The
production EBOOT built with `make -j12 psp` has the accepted clipping
release SHA-256.

The central cost is spread across expensive Arwing geometry, the
Bolse core, background/HUD and the previously measured centre
objects. The ceiling shows what a substantially different ship
draw would need to recover. Whole-leaf early rejection and the
existing, more permissive GE admission cover only a small share
of it in this fixture.

[Raw captures and fixture](../build/experiments/bolse-accounting/accounting-captures.tar.gz)
include all category distributions, per-asset attribution and
the diagnostic visual pairs.
[Commands](../build/experiments/bolse-accounting/commands.txt)
and [visual bypass comparison](../build/experiments/bolse-accounting/captures/arwing-cohort-comparison.png).

## Bolse Arwing and screen-space material batching

The bounded comparison reused the deterministic Bolse centre (simulation
ticks 105–243) and edge (405–480) fixture. Corneria was the independent
Arwing and radio workload. All performance captures ran on PSP Go with
Fast GU, 60 Hz presentation, 30 Hz simulation and normal Async audio.
The capture rows contain the actual audio mode, ME audio status, frontend,
GE submit/wait timing and presentation intervals. Variants were selected
within each comparison binary. FPS and percentiles weight delivered
presentations. Reported matched frontend savings weight each common
simulation tick once.

### Arwing body material and storage audit

`aAwBodyDL` is one immutable body leaf. It issues 15 texture blocks over 13
distinct, opaque RGBA16 textures. Eleven textures are 32×32 and two are
64×32. Five distinct textures repeat, two mirror and repeat, and six
clamp in both axes. The asset uses signed S10.5 coordinates. One repeat
span reaches 103 texels on a 32-texel axis. Clamp spans also carry large
out-of-range coordinates, including nearly −260 on one axis. Clamping
only the vertex coordinates would change the interpolated texture
mapping inside the triangles.

The pilot packs the sampled coordinate region of each original span
into a single 512×512 texture. It copies wrapped, mirrored or clamped
source texels into those regions and reserves two additional texels
around the bounds. The host audit checks 134,275 four-texel sample
neighbourhoods. The renderer keeps the original filter selection and
triangle order. The F3D leaf changes texture state only. The caller's
combiner, blend, fog, depth and cull state still applies to the draw.
The pilot qualifies the opaque, normally scaled shade-modulate cases
and leaves other calls on the ordinary paths.

The GU path reuses the retained packet's object-space vertices and
indices. It remaps the UVs in persistent 28-byte lit vertices, rebases the
indices and submits a single mesh span. The existing GE clipping
admission, modelview, projection and lighting rules apply. The combined
variant also uses the atlas in the existing AOT emitters for calls that
still need CPU transformation and clipping. It keeps original final
slots when the continuation needs them and reapplies the body's
outgoing texture state. Body selection, wing and damage display lists,
matrix interpolation, animation and audio stay on their existing paths.

The pilot reserves 512 KiB of RGBA16 source pixels and 8 KiB of persistent
vertex/index capacity. It adds roughly 3 KiB of remapped AOT vertices.
One converted GU 5551 cache entry takes another 512 KiB, versus 42 KiB
for the 13 original textures including the two expanded mirror pairs.
The existing GU allocator prefers EDRAM and can use RAM on pressure.
A resident atlas occupies about 42% of the GU allocator's 1,261,568-byte
EDRAM texture budget. The experiment leaves the original textures
available for fallback and other users. Its costs are allocations and
cache occupancy derived from the asset and vertex formats.

| Scene and atlas variant | FPS control → atlas | Frontend control → atlas ms | p95 control → atlas ms | p99 control → atlas ms |
| --- | ---: | ---: | ---: | ---: |
| Bolse centre, GE span only | 36.74 → 36.90 | 21.17 → 21.23 | 35.79 → 34.75 | 40.38 → 41.92 |
| Bolse centre, GE span and AOT | 36.76 → 37.85 | 21.17 → 20.54 | 34.79 → 34.20 | 40.38 → 43.91 |
| Bolse edge, GE span and AOT | 59.81 → 59.80 | 8.20 → 7.90 | 23.11 → 23.74 | 24.12 → 24.55 |
| Corneria, GE span and AOT | 59.92 → 59.93 | 9.13 → 9.00 | 20.46 → 20.28 | 21.14 → 21.40 |

At the Bolse centre the GE-only variant reached about 0.42 of 1.68
body calls per presentation. The combined variant also batched about
1.20 CPU-clipped calls. Ship draws fell from 55.9 to 43.7 and texture
preparations from 47.1 to 30.3. CPU vertex loads stayed at about 435
because the fallback still transforms, lights and clips the original
triangles. Body time fell from 1.43 to 1.04 ms and the matched whole
frontend improved by 0.60 ms. The aggregate submission reduction is
real, with a small delivery gain and a higher centre p99 in this run.
The GE-only comparison had no centre frontend gain. The placement
and heap measurements below establish the memory tradeoff separately.

The tick-185 reference/atlas pair in Corneria differs by fourteen
pixels in the 162×66 player-ship crop. The Bolse pair shows different
shield visibility and effects phases around the ship, so its
full-frame difference cannot isolate texture error. These snapshots cover representative body rendering in the fixtures.
Damage states and close-range transitions are outside that sample.

[Bolse visual pair](../build/experiments/bolse-native-materials/captures/atlas-bolse-comparison.png)
and [Corneria visual pair](../build/experiments/bolse-native-materials/captures/atlas-corneria-comparison.png).

### Backdrop, starfield and HUD attribution

| Scope | Centre frontend ms | Edge frontend ms | Texture prepares centre / edge | Draws centre / edge |
| --- | ---: | ---: | ---: | ---: |
| Backdrop | 0.293 | 0.294 | 2 / 2 | 1 / 1 |
| Starfield | 0.260 | 0.249 | 0 / 0 | 1 / 1 |
| HUD and screen overlays | 3.533 | 2.562 | 50 / 35 | 33.8 / 19.9 |

A boundary-drained control gave 0.310, 0.265 and 3.375 ms at the
centre. A narrower HUD split measured 0.86 ms for radar marks, 0.19 ms
for the radar window, 0.27 ms for boost and bomb gauges, 0.77 ms for the
score, shield and lives, and 1.36 ms for the rest. The radar marks
already merge down to two draws. The starfield already goes directly to
GU on one draw. The GU replay path copies completed draw packets and
validates their texture generations for the pause/settings overlay.
Live radio glyphs still arrive as individual Fast3D texture rectangles.

The radio font packs four one-bit glyphs in each 16×13 CI4 image. The
palette selects one bit plane. The pilot builds a bordered 256×128 CI4
atlas from those same glyphs. It uses 16 KiB of packed RAM and 64 KiB
of resident converted GU 5551 texture per used blend representation.
Matching original font rectangles use the existing GU sprite batcher
with one texture lookup per task and premultiplication mode. It keeps
the original rectangle dimensions, filtering, layout, per-vertex
colour and tint. The logical N64 image, palette and tile state persist
for downstream drawing. Portraits, borders, radar and other HUD assets
take their existing paths.

Radio accounts for 0.82 ms, 15.1 preparations and 14.7 draws in the
Bolse centre control. On the 90 common ticks where the stock radio
made at least eight preparations, the atlas cut radio time from
1.58 to 1.05 ms, preparations from 30.1 to 13.7 and draws from 29.2
to 12.9. The matched whole frontend saved 0.60 ms on those ticks
and 0.37 ms across the whole centre window. The tick-185 Bolse
portrait and text crop matches all 10,422 RGB565 pixels.

| Scene and glyph window | FPS control → atlas | Frontend control → atlas ms | p95 control → atlas ms | p99 control → atlas ms |
| --- | ---: | ---: | ---: | ---: |
| Bolse centre | 37.33 → 37.95 | 21.04 → 20.69 | 33.66 → 32.20 | 37.75 → 38.62 |
| Bolse edge | 59.82 → 59.81 | 8.19 → 8.15 | 23.44 → 23.25 | 24.56 → 24.29 |
| Bolse radio active | 37.76 → 38.83 | 20.03 → 19.44 | 34.44 → 34.08 | 37.75 → 38.62 |
| Corneria ticks 45–360 | 59.92 → 59.92 | 9.27 → 9.26 | 20.34 → 20.37 | 21.07 → 21.10 |
| Corneria radio active | 53.13 → 54.52 | 16.19 → 15.75 | 21.97 → 20.91 | 23.22 → 22.82 |

Corneria's radio-active window uses the same eight-preparation
criterion on stock and contains 71 common ticks. Radio time fell
from 1.38 to 0.92 ms, draws from 26.1 to 12.7, and preparations
from 27.9 to 13.7. The matched frontend saving was 0.46 ms.
The quiet Corneria comparison had zero atlas glyphs and effectively
identical throughput. The radio glyph batch transfers between scenes,
with savings proportional to text activity. The edge and quiet
controls establish its small impact on overall rendering. Both pilots
remain diagnostic options.

The first glyph capture writer used a 3,800-byte buffer for a
4,065-byte CSV header. The saved numeric rows begin at the intended
byte offset and each has all 279 fields. The packaged captures
rebuild that header from its literal schema and retain every numeric
row. The revised diagnostic EBOOT uses a 4,600-byte buffer. A final
Bolse hardware run saved a complete CSV directly. On PSP Go
the measured windows have Async audio with the ME mixer active. The
output-starvation, error and overrun counters stay constant.

[Bolse radio visual pair](../build/experiments/bolse-native-materials/captures/glyph-bolse-comparison.png)
and [Corneria reference/pilot pair](../build/experiments/bolse-native-materials/captures/glyph-corneria-comparison.png).

[Reproduction commands](../build/experiments/bolse-native-materials/commands.txt),
[raw captures and fixture](../build/experiments/bolse-native-materials/native-materials-captures.tar.gz)
and [distribution report](../build/experiments/bolse-native-materials/report.txt).
The standard combined GU/PSPGL EBOOT was checked with `make -j12 psp`
and has SHA-256 `4559ef73ff2a50908cbdc84ee0027abec170d16362c572db29e1f2f6d845fb72`.

For PSPLink verification, run the stock and pilot variants from the
same PRX with Fast GU, Async and 60 Hz. Check the centre and edge
windows, the radio crop and the host log for a full capture through
tick 480. The release EBOOT uses the ordinary menu and gameplay path.

### PSP Go heap and atlas placement follow-up

The PSP Survival Guide recommends swizzled textures in main RAM and
leaving placement to a measured cache policy. The stock GU allocator
already supports both EDRAM and RAM with the same swizzled texture layout.
The follow-up uses that path, with a diagnostic selector that sends
only the Arwing atlas to the existing RAM cache. [PSP Survival Guide texture section](https://github.com/themriron2/psp-survival-guide/blob/main/optimisation.md#textures)

The PSP Go fixture sampled kernel free memory, live newlib allocations
and cache residency every 30 simulation ticks. After the final
presentation timing sample, it made a separate largest-allocation
test. The test finds a successful contiguous malloc in 256 KiB steps,
writes a byte on each 4 KiB page and frees the block. The kernel
reported 1,880,064 free bytes outside the SDK heap. The heap itself
accepted a substantially larger block. Every arm uses the same loaded
image, including the atlas source pixels, the geometry arrays and the
capture buffers. The stock rendering arm therefore already pays the
pilot's static memory cost.

| Placement | Largest touched newlib block | Sampled GU EDRAM texture peak | Atlas cache bytes in EDRAM / RAM |
| --- | ---: | ---: | ---: |
| Stock rendering | 28.50 MiB | 442,240 B | 0 / 0 |
| Default atlas placement | 28.50 MiB | 944,000 B | 524,288 / 0 |
| Atlas forced to main RAM | 28.00 MiB | 419,712 B | 0 / 524,288 |

Both atlas modes uploaded once and reported zero atlas allocation
failures. The total EDRAM cache budget was 1,261,568 bytes. The
default atlas reached about 75% of that budget and finished with
47 texture releases versus 62 for the stock run. These samples give
no evidence of EDRAM exhaustion or atlas reuploads. The 28 MiB
allocation with the atlas already in RAM establishes ample headroom
on the tested PSP Go in this workload. It is a contiguous lower bound
measured in the HostFS fixture at the end of the run. PSP-1000
and other scene-specific peak allocations remain unmeasured.

| Placement, 134 common centre ticks | FPS | Frontend ms | p95 ms | p99 ms |
| --- | ---: | ---: | ---: | ---: |
| Stock rendering | 36.21 | 21.67 | 34.51 | 38.91 |
| Default atlas placement | 37.34 | 20.95 | 33.91 | 42.17 |
| Atlas forced to main RAM | 36.59 | 21.35 | 34.23 | 42.39 |

Delivery at the edge was 59.85, 59.80 and 59.81 FPS respectively.
The main-RAM atlas worked and retained some centre savings. Default
EDRAM placement delivered the larger gain in this comparison, and
both atlas arms had higher observed centre p99. Memory capacity is
therefore a poor reason to drop the option on PSP Go. The measured
benefit applies to eligible body calls and varies with the scene.
A low-memory opt-out that actually saves RAM needs lazy allocation
or loading of the atlas source and geometry. The current diagnostic
selector switches only the draw path of an already-loaded image.
A production default would also need broader visual and frame-time
validation.

[Memory samples](../build/experiments/bolse-native-materials/memory-report.txt),
[placement timing](../build/experiments/bolse-native-materials/placement-report.txt)
and [EDRAM/RAM visual pair](../build/experiments/bolse-native-materials/captures/memory-bolse-placement-comparison.png).

### Production disposition

GU now batches the original CI4 radio and message glyphs by default in
Accurate and Fast. The texture rectangle handler qualifies the original
asset and palette, tile origin, dimensions and unit sampling step. It
substitutes atlas UVs and an atlas handle at submission and retains the
logical N64 texture and tile state for subsequent commands. The existing
sprite path keeps the original colour, layout, filtering, alpha test and
blend state. CI4 uses the same straight-alpha GU 5551 decode in both
quality modes. The shared rectangle path continues to handle PSPGL.

The atlas source is allocated lazily on the first matching GU glyph. It
uses 16 KiB of main RAM for the immutable source and at most one 64 KiB
converted cache entry. The source lives for the process. The frontend
reacquires the generation-tagged texture once per task, using the
ordinary GU cache and retirement policy. An allocation or upload failure
uses individual glyph textures for that task. RGBA16 invalidation targets
other assets. The atlas has no user-facing setting.

A host test compiled the production builder and checked all 25,920
interior and clamped-border texels across 96 glyphs against the original
four palettes. Matching texel colours and alpha preserve the samples
available to nearest and bilinear filtering. Primitive tint is applied
by the same vertex colour path for normal and coloured message text.

The Arwing atlas remains a frozen experiment. Its generator, runtime
implementation, timing, memory captures and reproduction commands use
renderer base `c8697968827280fece914b52fa0c0b6abf85c819`. The unified
production ELF has the radio atlas and carries no Arwing atlas payload,
buffers or selectors. The native Fast investigation can choose whether
to reuse the material batching method.

[Arwing archive manifest](../build/experiments/bolse-native-materials/ARWING-ARCHIVE.md),
[radio acceptance commands](../build/experiments/radio-atlas-acceptance/commands.txt)
and [native Fast renderer handover](native-fast-renderer-handover.md).

On PSP Go the release PRX extracted for the unified package booted and
drew the title screen. The production-path A/B used both GU quality
modes at 60 Hz with Async audio. The Accurate and Fast runs drew 2,067
and 2,085 atlas glyphs respectively. The five snapshots in each mode
cover growing text, a multi-line message and the cleared radio panel.
Eight of ten full crops were identical. The other two show different
scene pixels behind the translucent panel and identical bright text
masks. On matched ticks with at least eight atlas glyphs, observed
whole-frontend means were 23.06 → 21.91 ms in Accurate and
22.52 → 21.64 ms in Fast. Those means include other scene work.

[Accurate visual comparison](../build/experiments/radio-atlas-acceptance/captures/accurate-radio-comparison.png)
and [Fast visual comparison](../build/experiments/radio-atlas-acceptance/captures/fast-radio-comparison.png).

The PSPGL control completed the Bolse fixture through tick 480, with
zero atlas glyphs. PSPLink verified the active backend and a null
radio atlas source pointer. The hardware sample uses one PSP Go and
the standard radio presentation. PSP-1000 and forced allocation
failure or cache exhaustion remain outside the hardware sample.

[Acceptance captures and fixture](../build/experiments/radio-atlas-acceptance/radio-acceptance.tar.gz).

### Native Bolse world pass on PSP Go

Replacing the world between backdrop and HUD with task-owned instances and
persistent GE meshes brought Bolse centre ticks 105–243 from 38.59 to
59.94 FPS at 333 MHz with interpolation and Async audio. Whole-frame frontend
time fell from 20.29 to 8.55 ms while submissions rose from 106 to 171
draws. Moving per-presentation geometry and material translation off the CPU
was worth more here than reducing draw count. The edge held 59.8 FPS with
either renderer. Centre p99 was still 24.73 ms. The prototype warrants a
second scene before promotion. [Measurements, visual comparisons and reproduction](native-bolse-results.md)

### Corneria display-list admission

Corneria orders mirrored player, scenery, shot and effect draws around the
scrolling ground surface. The manual GU experiment admits immutable display
lists at their original call sites using the retained-mesh compiler and the
interpreter's current matrices and material state. The continuation check
still restores vertex slots when a later command may consume them. The existing
GU guard band extends side coverage when the viewport permits it, while
near-plane and far-plane crossings keep compatibility clipping.

Geometry can remain persistent when texture pixels or tile offsets are live.
The retained path binds the current texture through the existing cache. The
large on-rails ground tiles and translucent water still need separate
admission work if they prove costly on hardware. The Corneria build has no
hardware measurements yet.

### Corneria hardware log and next comparison

The first manual run recorded 229 distinct fallback signatures. Those
signatures establish which paths were reached. Draw frequency, time spent
and the fraction of the scene using persistent meshes require separate
measurements.

The retained path still traverses top-level Fast3D commands at presentation
rate, resolves interpolated matrices and lights, looks up each child,
checks bounds, and walks caller continuations for vertex-slot liveness.
It drains pending batches and resolves fog, texture handles, tile UVs and
GU draw state per leaf or span. Live final slots still go through the
compatibility vertex loader. These are the same classes of cost left by the
November GE scenery trial, where Corneria city mean task time went from
15.232 to 15.225 ms. Bolse's packet bypass saved 11.74 ms of frontend time
in its heavy centre window under a different workload.

The old clip label covered 48 distinct meshes. The renderer tests all eight
corners of an inflated object-space box against positive W and the near,
far and side limits. The wider side guard requires an eligible viewport
and scissor or full framebuffer. A source-object audit found identical
drawn and outgoing-slot bounds for all 48 meshes. An 8,000 by 12,000 unit
on-rails ground mesh and a 1,808 unit highway piece can span those limits
while visible. Close Arwing parts can also leave the conservative volume.
The old log had no transformed bounds or rejected plane. The new labels
indicate whether the guard band was available, with the tests preserved.

Setups 27 and 34 use shade times primitive tint and primitive tint alone
respectively. Their ordinary Arwing geometry trips the retained combiner
allowlist. Bolse's setup 34 uses the live primitive colour. Its setup 27
uses white in the direct path and does not reproduce the damage tint.
The two setups stay on Corneria's compatibility path in this comparison.

All 26 streamed entries under the logged setups 29 and 57 have nonzero
normals and source vertex alpha zero. Those combiners supply alpha through
the texture and the compatibility renderer supplies vertex alpha 255.
The experimental alternate stream bakes that same vertex alpha under a
64 KiB limit inside the existing retained cache. Raw-alpha streams remain
available. The two setup 60 entries and the two setup 40 hit marks use
the transient decal stream by design.

### Corneria opaque scenery packets

The packet experiment covers the positive-culling on-rails scenery loop
between setup 29 and the boss pass. The game still emits the original
commands and records the same matrices. Once per simulation task, it
qualifies simple draws and records their handles in the originating
graphics pool. Original draws remain available for each compatibility
island. Water, reflections, specialised scenery callbacks, secondary
light changes and later passes keep their original rendering.

The consumer checks the current opaque setup 29, full world viewport,
projection and supported inherited lights at the run boundary. For
consecutive admitted objects it uses the live fog and exact presentation
matrices, persistent baked material spans and direct GE calls. The
interpolated bounds check remains per object so a clipping failure can
return to the original commands without interrupting the rest of the
scenery pass. Near-plane subdivision remains a follow-up if long
highways dominate clip fallbacks. Subdivision alone would still need
per-section clipping or a safe fallback.

At exit, the packet restores the final modelview and texture image,
render tile and size. It reproduces only the last writer of each vertex
slot with the original loader. Untouched slots and logical projection,
lighting, fog, depth and culling remain live across the boundary. The
GU cache is invalidated so the next Fast3D draw rebinds device state.

Compare **Off (Fast GU)** and **On** under **Graphics & Display →
Corneria packets**. Both use the stock retained dispatch for compatibility
draws. **On + log** adds fallback signatures and **Retained only** selects
the earlier experiment. The log files are truncated on startup.

The per-presentation overlay reports packet runs and native objects
against packet candidates, plus clipping fallbacks. The 60-presentation
row reports frontend, packing, mean interval and p95 in microseconds.
Packing is averaged over distinct simulation ticks observed in the
window. Native objects and candidates on that row are totals. Wait for
a fresh window after changing mode. The earlier P, S, C and V counters
still report retained and compatibility visits and restored slots.

One PSPLink A/B reused the existing seeded Corneria start and collected
the city window at 333 MHz with 60 Hz interpolation and active Async ME
audio. Both modes ran the same diagnostic PRX. The table uses the common
simulation ticks 2722–2856. The manually playable EBOOT uses the same
renderer and normal game startup.

| Mode | Presents | Frontend mean | Packing per simulation task | Present mean / p95 | Delivered FPS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Stock Fast GU | 233 | 14.829 ms | — | 19.336 / 26.180 ms | 51.72 |
| Opaque packets | 240 | 13.883 ms | 0.018 ms | 18.692 / 25.015 ms | 53.50 |

The packet path used 434 runs to draw 1,182 of 1,727 candidates.
All 545 other candidates used compatibility clipping. The measured
packing work was about 0.010 ms per presentation at the observed task
rate. One paired run establishes a 0.946 ms frontend reduction in this
window. Further hardware visual acceptance is pending.
[Matching captures and report](../build/experiments/native-bolse/corneria-psplink/)

### Ordered native world runs in Corneria

The old ship packet hook covered the forward player callback and the two
forward actor callbacks. The on-screen numerator and denominator came
from the scenery and ground counters. Ship extraction, rejection and
successful draws could all leave that line at zero. The player actually
emits articulated limb lists from the skeleton traversal. Event actors
emit their models through the event table or custom draw callbacks, and
distant teammates use the planet Arwing asset. The scenery loop also
calls custom building draw functions. The reflected player and object
passes use separate calls and mirrored matrices or cull direction.

The producer now scans the ordered world commands between the sun and
HUD. It records runs of independent baked meshes and the state commands
between them in the task pool. The original commands and matrix handles
serve as the compatibility continuation and interpolation input. Draw
callbacks still decide visibility, pose, effects, RNG and order. Ground
remains at its original position in this stream.

Native runs reuse Bolse's object-space mesh and swizzled texture compiler,
texture binding, projection setup and indexed GU submission. The run
renderer handles opaque lit, tinted, decal and alpha-edge materials. It
uses the live fog, light, cull, filter and primitive colour state. Setup
27 applies primitive tint to both ambient and diffuse material colour.
GU state and texture bindings are reused across each contiguous run.
The final texture description is restored at the compatibility boundary.
The producer tracks which outgoing vertex slots can be overwritten
before another draw reads them. The renderer transforms only the slots
that may still be read.

The GE receives geometry inside the side guard band with positive W and
inside the depth planes. A mesh entirely outside an original clip plane
can be skipped. Intersections outside the safe GE volume keep the
original display list. Grass and rock retain the 16-strip clipping
correction including the six-vertex fallback. Water, the cockpit glass,
specialised materials and many dynamic effect and actor lists still use
compatibility paths. The capture counts unbaked calls separately from
recognised candidates that fall back or are culled.

Bolse retains its whole-world producer and support for animated arcs,
shield phases and specialised effects. Both producers use the shared
baked mesh and material tables and the same basic draw submission. The
ordered runs are the path to a common mixed world stream. The next port
of Bolse should express its specialised operations in that stream while
retaining its measured whole-world bypass. In Corneria, the remaining
priority is timing the compatibility draws in the city and converting
the expensive actor and effect callbacks selectively. Smaller clip
bounds for long scenery meshes could extend GE coverage near the camera.

#### PSP Go comparison

One diagnostic PRX ran both arms at 333 MHz with GU Fast, a 30 Hz
simulation, a 60 Hz interpolated presentation target and active Async
ME audio. The seeded route used ordinary gameplay and the report
matches simulation ticks. The frontend timer stops at device submission.
Intervals are measured between successful presentations. Packing is
averaged once per simulation task.

| Window | Stock → native FPS | Stock → native frontend | Stock → native mean / p95 interval | Native packing per task |
| --- | ---: | ---: | ---: | ---: |
| Water and reflections, 2280–2379 | 52.92 → 59.86 | 15.772 → 10.155 ms | 18.897 / 22.840 → 16.707 / 21.573 ms | 0.210 ms |
| Earlier city comparison window, 2722–2856 | 51.90 → 58.46 | 15.375 → 10.875 ms | 19.269 / 26.505 → 17.107 / 22.270 ms | 0.133 ms |
| Heavy city, 2840–2999 | 37.01 → 49.10 | 21.946 → 16.099 ms | 27.018 / 32.975 → 20.365 / 26.107 ms | 0.201 ms |
| Heaviest city, 2920–2959 | 32.46 → 42.57 | 24.135 → 18.097 ms | 30.807 / 33.952 → 23.488 / 28.377 ms | 0.210 ms |

The heavy city averaged 34.20 GE mesh instances and two ground tiles per
presentation. Of 39.45 baked mesh candidates, 3.27 were culled and 1.98
needed compatibility clipping. No candidates in this window fell back
for material state, lighting or list space. Interpreted and compiled
compatibility leaves averaged 86.82 → 55.24. That counter covers
compatibility work and includes other world operations. The capture
separately counts unbaked calls at the producer. Some unbaked calls are
engine glows, shadows and other specialised draws.

The nine forward player limbs used the GE throughout the measured
windows. The water window averaged 4.82 forward actor and 5.42 reflected
mesh draws per presentation. The latter includes mirrored player,
scenery and actor geometry. In the heavy city, the two grass or rock
tiles averaged 3.63 software-clipped strips in total per presentation.
The native path still averaged 49.10 FPS in this workload. The remaining
compatibility work and GE load leave room for a wider conversion.

The paired frames cover water, city entry, close scenery and the heavy
city. The largest sampled RGB difference was 12.81/255 at tick 2925,
where the foreground building and ground sampling visibly differ.
Frames match on simulation tick and can use different interpolation
fractions. Further play should check close structures, damage flashes
and reflections at more camera positions.

[Timing, coverage and raw captures](../build/experiments/native-bolse/captures/corneria-final/) ·
[Heavy city comparison](../build/experiments/native-bolse/captures/corneria-final/paired-2925.png)

Run these commands from the repository root with the shared PSPLink Type B
device attached, the existing HostFS root served and extracted US assets available.

```sh
make -j12 psp
NATIVE_CORNERIA_CAPTURE=1 bash experiments/native-bolse/build-manual.sh
bash experiments/native-bolse/run-corneria.sh corneria-final 0 1
python3 experiments/native-bolse/report.py --corneria build/experiments/native-bolse/captures/corneria-final
bash experiments/native-bolse/build-manual.sh
```

The final command restores normal startup and writes the playable
[EBOOT.PBP](../build/experiments/native-bolse/manual/EBOOT.PBP).
The in-game Graphics & Display menu can switch Corneria packets between
On and Off (Fast GU). For manual comparison, check close city structures
and the highway during banking, mirrored ships over water, grass and
rock at the horizon, and red damage flashes.

The playable PRX booted to the normal startup sequence over PSPLink.
The EBOOT payload was checked byte for byte against that PRX. Launch
from the Memory Stick remains a manual check.

### Heavy city Tripods and smoke

The accepted ordered renderer was profiled on PSP Go at the same Fast GU
settings. A separate build sampled the first presentation of every fourth
simulation tick in 2840–2999. It collected 40 samples, including 10 in
2920–2959. The profiler timed compatibility display-list dispatches,
subtracted nested call time, and grouped the costs by asset and incoming
material state. A dispatch can include a pending compatibility batch flush.
Profiles exclude most top-level state and inline geometry work, so the
totals describe the sampled dispatches. The performance build compiles
out the diagnostic hooks.

| Compatibility workload | Ticks 2840–2999, ms/sample | Ticks 2920–2959, ms/sample |
| --- | ---: | ---: |
| Tripod skeleton limbs 4F0, 58E0 and 8A90 | 2.178 | 2.525 |
| Smoke2 and planet fire smoke frame 10 | 1.868 | 2.171 |
| Three city door meshes | 0.400 | 0.742 |
| Spy Eye event actor | 0.279 | 0.438 |
| Setup lists 29 and 64 | 0.408 | 0.569 |
| Bump 4 compatibility clipping | 0.380 | 0.600 |
| Gold ring with CI8 palette and texture generation | 0.306 | 0.308 |
| All timed compatibility dispatches | 8.338 | 10.087 |

The Tripod limbs come from `EVID_TRIPOD` in `ActorEvent_Draw` and the
three lists in `aTripodSkel`. The existing skeleton traversal still
produces each interpolatable matrix. The mesh baker now resolves immutable
textures shared across asset groups. It uses that support for the Tripod,
Spy Eye and city door limbs. The same path also covers the pole and ruins.

Smoke2 and the planet fire smoke animation now run as ordered coverage
draws under the existing primitive-modulate cloud setups 64 and 66.
The generator bakes the compatibility premultiplied RGBA and softened
IA16 alpha representations. The renderer supplies the original live
primitive colour, fog, depth test and view-space depth bias, with depth
writes disabled. The world stream preserves effect order and restores
the original texture state at compatibility boundaries. The existing
GE clip tests and ground path still apply. The Bolse producer excludes
the added Corneria packets and retains its accepted texture payload.

[Sampled compatibility profile](../build/experiments/native-bolse/captures/city-compat-profile/report.txt)

#### Same-executable PSP Go results

Both arms used Fast GU at 333 MHz with 60 Hz interpolation and active
Async ME audio. The baseline ran the accepted ordered packet set.
Frontend time ends at device submission and packing is averaged once
per sampled simulation task.

| Window | Baseline → expanded FPS | Baseline → expanded frontend | Baseline → expanded p95 interval | Compatibility leaves/presentation |
| --- | ---: | ---: | ---: | ---: |
| Heavy city, 2840–2999 | 47.93 → 59.54 | 16.509 → 11.232 ms | 27.009 → 22.636 ms | 55.22 → 13.50 |
| Heaviest stretch, 2920–2959 | 41.35 → 58.31 | 18.569 → 12.577 ms | 28.777 → 22.427 ms | 61.44 → 17.41 |

The heaviest stretch averaged 20.13 new conventional mesh draws and
22.14 coverage draws per presentation. It averaged 0.213 ms of packing
per native simulation task. The two ground tiles used the existing
strip implementation. The paired water and city screenshots have a
mean absolute RGB difference of at most 0.02/255 below the overlay.
These comparisons cover sampled camera positions and effect phases.

[Comparison report and captures](../build/experiments/native-bolse/captures/city-expanded-verified/report.txt) ·
[Heavy-city visual pair](../build/experiments/native-bolse/captures/city-expanded-verified/paired-2925.png)

#### Remaining compatibility work

The separate follow-up profile sampled the same 40 and 10 presentations
by tick. In the heaviest window, timed compatibility dispatches totalled
3.536 ms per sample. The largest individual leaf was the gold ring at
0.432 ms, followed by clipping for Building 1 and Bump 4 at 0.384 and
0.373 ms. Setup 64 averaged 0.341 ms across the remaining particle and
effect draws, including any batch flush charged to it. The bomb item,
red laser shot and star effect used about 0.22–0.23 ms each. These
costs are spread across several materials. Water, cockpit glass,
specialised glows and clip-crossing geometry retain compatibility.

[Follow-up compatibility profile](../build/experiments/native-bolse/captures/city-compat-after/report.txt)

#### Reproduction

With the shared PSPLink Type B device attached and the existing HostFS
root served, build the capture executable and compare the two ordered
modes. Mode `b` retains the accepted packet set. Mode `1` enables
the added packets. Both modes use the same PRX.

```sh
NATIVE_CORNERIA_CAPTURE=1 bash experiments/native-bolse/build-manual.sh
bash experiments/native-bolse/run-corneria.sh city-expanded-verified b 1
python3 experiments/native-bolse/report.py --corneria build/experiments/native-bolse/captures/city-expanded-verified
```

The separate compatibility-profiling build uses the following commands.
Choose a fresh output label for each new run and preserve the symbols
from its ELF before rebuilding.

```sh
NATIVE_CORNERIA_CAPTURE=1 NATIVE_CORNERIA_PROFILE=1 bash experiments/native-bolse/build-manual.sh
psp-nm -n build/experiments/native-bolse/manual/starfox64.psp.elf > /tmp/sf64-city-residual.nm
bash experiments/native-bolse/run-corneria.sh city-compat-after 1
python3 experiments/native-bolse/report.py --compat build/experiments/native-bolse/captures/city-compat-after/1/corneria-compat.csv /tmp/sf64-city-residual.nm
```

Build the standard-startup Fast GU executable and the GU-only Bolse check.

```sh
bash experiments/native-bolse/build-manual.sh
python3 experiments/native-bolse/assets.py
python3 experiments/native-bolse/prepare.py
make -f Makefile -f experiments/native-bolse/native.mk -j12 PSP_GFX_BACKEND=gu BUILD_DIR=build/experiments/native-bolse/bench psp
bash experiments/native-bolse/run.sh city-bolse-check n
```

The playable build is [EBOOT.PBP](../build/experiments/native-bolse/manual/EBOOT.PBP).
For a manual pass, check the Tripod limbs in motion, the smokestacks and
fires as their opacity changes, and smoke occlusion behind city geometry.

The GU-only Bolse check averaged 59.94 FPS in the centre and 59.81 FPS
at the edge. Both windows used one native pass per presentation with
matching gameplay signatures against the accepted Bolse capture.
[Bolse regression data](../build/experiments/native-bolse/captures/city-bolse-check/frames.csv)

### Native asset inventory and mission census

Build the playable GU Fast diagnostic with the extracted US assets and
PSP toolchain already set up.

```sh
NATIVE_WORLD_CENSUS=1 bash experiments/native-bolse/build-manual.sh
```

The build writes `EBOOT.PBP`, `native-census-inventory.json` and
`native-census-symbols.nm` to `build/experiments/native-bolse/manual/`.
Keep the inventory and symbol map from the same build as the executable.
The diagnostic currently records Corneria. The US inventory also covers
shared and level assets that Corneria never visits.

1. Start the EBOOT through the PSP menu. Play Corneria in Fast GU at
   333 MHz with interpolation, Async ME audio and Corneria `Native` mode.
   Include the city, the route to Granga and the all-range battle. An
   enabled performance overlay shows `REC` and the saved window count.
2. Early in the mission, press SELECT. The footer on every settings page
   shows the capture filename and saved window count or a recorder error.
   Confirm at least one window has saved, then close settings to resume.
   After the last scene, open settings again and wait for `Census paused`
   and a saved count. Copy the new `native-census-NNN.bin` beside the EBOOT.
   The file number advances on each launch. Send the capture with its
   matching inventory and map if the build has changed.
3. Generate a ranked backlog and a detailed CSV. To focus on Granga, add
   `--phase boss`. Add `--advancing-only` to exclude windows containing
   a single simulation tick, such as idle or paused views.

```sh
build=build/experiments/native-bolse/manual
python3 experiments/native-bolse/census_report.py native-census-000.bin \
    --symbols "$build/native-census-symbols.nm" \
    --inventory "$build/native-census-inventory.json" \
    --details census-details.csv --selection native-selection.json \
    --threshold-ms 0.2 > native-backlog.md
```

The census counts visits every rendered frame and samples exclusive
compatibility dispatch costs every seventh frame. Nested dispatches
are charged separately, and a draw that flushes an existing batch may
include that flush. Windows contain up to 120 renders and split at phase
or boss transitions. The report shows rendered and presented frame counts,
frontend peaks and ticks, ordered candidates, native draws, culls and
compatibility visits. The CSV retains draw source, incoming RDP and geometry
state, outcome and timing. The game uses three fixed buffers for the rolling
windows and a background writer that closes the file after each saved
window. The first frame is saved as its own window. Overflow and dropped
frames appear in the report when recorded. Use a separate uninstrumented
build for FPS comparisons.

The backlog ranks by the larger of sampled mean cost and worst adequately
sampled local window. Each row is assigned to automatic conversion,
reusable renderer or material work, specialised or dynamic handling, or
compatibility retention. The default local minimum is three samples. The
JSON selection contains qualified above-threshold assets with an incoming
material the ordered renderer already accepts. Compilation rechecks its
entries against the current sources.

```sh
# Inventory the extracted US assets without changing the baked package
python3 experiments/native-bolse/assets.py --inventory-only --inventory us-inventory.json

# Add qualified variants from the backlog to the existing Corneria selections
NATIVE_WORLD_CENSUS=1 bash experiments/native-bolse/build-manual.sh \
    --selection native-selection.json --budget-kib 192
```

The compiler records unsupported commands, missing local vertex or texture
state, mutable storage, unverified aliases and unsupported material semantics.
Automatic entries share textures across asset groups and reuse the ordered
renderer’s opaque and coverage paths. The diagnostic build starts with the
checked-in cumulative selection. Further `--selection` arguments append
variants in priority order. The inventory lists each resident variant and
any variant excluded by the package budget.
The default 192 KiB allowance covers additional baked data and estimated
registry overhead. Existing reviewed entries keep their slots. Separate
build profiles can choose different groups and selections. Runtime loading
and eviction of per-level packages are future work for PSP-1000 residency.

Current coverage excludes dynamic texture rewrites, inherited vertices,
nested lists and texture or material combinations the existing baker and GE
path cannot reproduce. Review alias rejections with source evidence before
qualifying new variants. The compiler and runtime both keep their checks.
The census leaves the accepted strip ground, reflections, smoke, Tripod and
Bolse rendering paths in place.

#### PSP validation

The inventory found 1,450 extracted display lists and qualified 666 in at
least one variant. The diagnostic package added 30 meshes and 107,958
bytes including estimated metadata. The on-rails census produced a JSON
selection that rebuilt three shared assets from `ast_enmy_planet`,
`ast_arwing` and `ast_bg_planet`. A zero-budget build produced the original
Corneria geometry payload byte for byte.

The neutral run covered the intro, city and a clear sequence. For the
arena check, the seeded build set `PLAYERSTATE_START_360` once after the
on-rails intro so the game ran its existing all-range transition. That
hook was local to the generated validation source. Granga was recorded as
boss ID 292. Four new Granga meshes executed natively during the 480
renders in advancing boss windows. In those windows the highest sampled
local costs included all-range ground (1.009 ms), the mutable texture in
`ast_corneria_seg6_gfx_7610` (0.864 ms) and clipping for `aCoBump1AllRangeDL`
(0.612 ms). HUD and backdrop rectangles reached 1.972 ms in an earlier
transition window. Follow up with a full manual capture to establish which
of these persist during the fight. [Arena census report](../build/experiments/native-bolse/census-arena-validation/boss-advancing.md)

The normal-startup diagnostic PRX booted through PSPLink and created its
census header. A subsequent manual run returned only that 16-byte header.
The revised recorder reports status on all settings pages and appends each
window using PSP filesystem calls. For the write check, the seeded diagnostic
was copied to `ms0:/native-census-fix-check/` and launched from that path.
The census copied back through PSPLink contained 47 windows and 5,415
presentations. Opening settings saved the final partial 57-render window,
and the footer showed the same saved count as the report.
[Memory Stick report](../build/experiments/native-bolse/census-fix-validation/backlog.md)

The GU-only Bolse regression captured one native pass on
every tested presentation with matching gameplay signatures. It averaged
59.94 FPS in ticks 105–243 and 59.80 FPS in ticks 405–480.
[Bolse capture](../build/experiments/native-bolse/captures/census-bolse-check/frames.csv)

```sh
NATIVE_WORLD_CENSUS=1 NATIVE_CORNERIA_CAPTURE=1 bash experiments/native-bolse/build-manual.sh
python3 experiments/native-bolse/assets.py
python3 experiments/native-bolse/prepare.py
make -f Makefile -f experiments/native-bolse/native.mk -j12 PSP_GFX_BACKEND=gu BUILD_DIR=build/experiments/native-bolse/bench psp
bash experiments/native-bolse/run.sh census-bolse-check n
NATIVE_WORLD_CENSUS=1 bash experiments/native-bolse/build-manual.sh
pspsh -e './native-census-playable/starfox64.psp.prx'
```

The first command builds the neutral validation executable. For the arena
capture, the generated `manual-gen/fox_game.c` was temporarily given the
phase transition described above, then rebuilt with the same makefile and
`MANUAL=1 CAPTURE=1 CENSUS=1 PSP_GFX_BACKEND=gu`. The playable build command
regenerates that source without the hook.


#### First complete manual census follow-up

The first manual census covered 15,312 presentations in 134 windows. The
diagnostic build includes all ten above-threshold entries from that
capture. Three shadow assets gained coverage variants alongside their
existing opaque variants. The package contains 40 automatic variants
across 37 assets. All previous automatic entries retained their variants.
The geometry payload grew by 61,674 bytes and the budgeted total including
estimated metadata grew by 65,794 bytes to 173,752 bytes. The 192 KiB
limit excluded no assets.

The ordered renderer reuses Bolse's baked meshes for metal debris, gold
and silver rings, stars, orbs, electric arcs, red lasers, and Arwing and
Star Wolf shadows. CI4 and CI8 textures with audited local palettes use
static decoded textures. Rings reuse Bolse's normal-based texture
coordinate generation with the original draw-time texture scales.
IA8 cloud and shadow coverage uses softened alpha. Star and orb colours
blend in the GE with the current primitive and environment colours.
The alternate glow mode uses the legacy IA8 alpha ramp. The glow colour
interpolation moves from per-texel software preparation to the GE.
The orb audit checked the Great Fox's local read-only pointer and the
specific Aquas atlas and display-list reads. Other unresolved aliases
still require evidence, and known writes still reject conversion.

The console build and matching metadata are in
`build/experiments/native-bolse/manual/`. Build and regenerate the grouped
backlog using the symbol map and inventory saved with the original capture.

```sh
NATIVE_WORLD_CENSUS=1 bash experiments/native-bolse/build-manual.sh
python3 experiments/native-bolse/assets.py
out=build/experiments/native-bolse/census-manual-corneria
python3 experiments/native-bolse/census_report.py native-census-000.bin \
    --symbols "$out/native-census-symbols.nm" --inventory "$out/native-census-inventory.json" \
    --window-costs "$out/window-costs.csv" > "$out/grouped-backlog.md"
```

The report groups the same samples by rejection reason, material family
and required rendering capability, and retains the per-asset backlog.
The texture rectangle peak remains actionable at 3.071 ms in rails
window 30. The grouped columns offer different views of the same timing
totals. Compare each cost in its own window.

Validation checked the previous Corneria geometry payload byte for byte
against the prefix of the new package and regenerated the standalone
Bolse payload byte for byte. A host probe passed the dominant logged
material state for each of the eight new shared assets observed in the
manual census through the actual admission function. The next hardware
sweep should check ring surfaces, laser and glow tint and alpha, debris,
shadows, and the SELECT save footer. It will establish actual coverage
and timing. The largest remaining work includes the mutable Granga
texture, all-range ground, clip-crossing terrain and texture rectangles.

#### Persistent geometry with scrolling and cached textures

The compiler reports immutable geometry separately from its texture
dependencies. It keeps the existing vertex and display-list checks.
The five scrolling textures below qualified because all writes are
direct calls to the cyclic scroll routine with the same dimensions.
A write or unresolved alias outside those calls blocks this path.

| Draw | Texture source |
| --- | --- |
| `aEffectBossExplosionDL` | `aEffectBossExplosionTex` rotates one row upward per update |
| `ast_corneria_seg6_gfx_7610` | `aCoGoodLuckTex` rotates one column left in the all-range update |
| `aCoWaterfallDL` | `aCoWaterfallTex2` rotates one row downward |
| `aAwCockpitGlassCsDL` | `aAwCockpitGlassClouldReflextionTex` rotates on both axes during the intro camera motion |
| `ast_corneria_seg6_gfx_31ED0` | `aCoGarudaTracksTex` rotates downward during the actor update |
| `ast_corneria_seg6_gfx_23420` | The 32×32 load spans the 16×16 `aCoGenericTex15` and the start of `aCoGenericTex16` in the US ROM |

The GE samples a single immutable image at each captured scroll offset.
The simulation stores offsets in the corresponding graphics task pool.
Interpolated presentations use that task's snapshot. Compatibility
draws keep the original CPU scroll and invalidation commands. Native
draws never send the mutable source arrays to the GE.

The Skibot texture extent is checked against the adjacent ROM offsets and
extracted lengths. The actual PSP executable lays the two source arrays
out in reverse order, so the 32×32 request uses a reconstructed, immutable
2 KiB source for both native and compatibility draws. The ordinary 16×16
request still uses the original texture. Ordered meshes can mix baked
spans with cache-backed spans. Each cache-backed binding is resolved
before submission and retained by the existing GU cache for the frame.
A cache failure sends the whole draw through compatibility.

For a display list that only supplies geometry, the compiler can qualify
a variant that inherits an already resident RGBA16 texture. The renderer
uses the current tile origin and cache binding, and falls back when that
binding or material state is unavailable. The previous Corneria capture
contained no draws from the lists that qualify for this variant. Other
mutation mechanisms and inherited states remain compatibility paths.

The package includes the `ast_corneria_seg6_gfx_33DB0` coverage variant
and retains the earlier automatic variants. Lit translucent cockpit
glass uses its original primitive alpha. The opaque texture of
`aCoShadow1DL` can now draw with the straight-alpha fog shadow blend
observed as `otherModeL=0xc81049d8`.

The static package is 800,720 baked bytes, down 7,792 bytes from the previous
build. Including estimated added metadata and the reconstructed source,
the package uses 170,300 bytes against the same 192 KiB allowance above
the original reviewed base, down 3,452 bytes. Identical baked byte ranges
share storage, including geometry used by multiple material variants.
None of the requested assets were excluded. The three cache-backed
textures can occupy up to 12 KiB in the existing GU cache. The five
scrolling textures each have one resident image and no phase copies.

Build with `NATIVE_WORLD_CENSUS=1 bash experiments/native-bolse/build-manual.sh`.
The bounded validation also built the existing seeded Corneria entry with
`NATIVE_WORLD_CENSUS=1 NATIVE_CORNERIA_CAPTURE=1 bash experiments/native-bolse/build-manual.sh`
and regenerated the Bolse payload with
`python3 experiments/native-bolse/assets.py`. The Bolse payload matched
byte for byte. A host probe matched all four scroll directions to the
original pixel rotations and replayed the dominant sampled material states
through native admission. The PSP intro smoke test recorded 2,521 native
cockpit glass draws and 840 culls over 841 presentations. HostFS was stopped
and the USB device detached at the end of the test.
[Intro census](../build/experiments/native-bolse/census-live-smoke/backlog.md)

For the manual sweep, check moving cockpit
reflections, the waterfall, Garuda tracks, the Granga surfaces and boss
explosion, then seal the census with SELECT.

#### Ordered clipping and Corneria all-range ground

The ordered renderer shares one object-to-clip transform per mesh. The
coarse bounds test separates the positive-W, near, far and side guard
checks. Ordinary side crossings still go to the GE under the existing
viewport and scissor conditions. A near-only triangle can also go to the
GE once its vertices satisfy the other guard checks. The GE has a near
clipper. Its side cull and finite screen-coordinate range still require
the guard checks, and its depth clamp is insufficient for a far crossing.
[PSP GE vertex pipeline measurements](https://www.ppsspp.org/docs/psp-hardware/gpu/ge-vertex-pipeline/)

Selected high-cost immutable spans are baked into consecutive groups of
up to 12 triangles, each with compact bounds. The compiler keeps the
original triangle and material order, and does not add subdivisions to
the persistent mesh. Only draws that fail the coarse test visit the
groups. Interior groups retain the original indices. For boundary
groups, the planner projects each referenced vertex once and clips
only triangles that still need it. It emits object-space positions, UVs
and interpolated packed normals for the GE. Lighting, texture binding
and drawing stay in the ordered renderer. Adjacent ranges batch
together. The existing live vertex-slot restoration remains in use.
Requests beyond 40 ranges, 288 generated vertices, or the GU list
reservation fall back as an entire draw.

`aCoGroundAllRangeDL` retains the game's shifting tile positions and
matrix interpolation. It uses the original 32-triangle tile whenever
the bounds pass. At a crossing, the planner clips up to four planar
regions from that tile. The baker verifies the constant normals and
affine UVs against the original geometry. The resulting coarser tile
can vary slightly in fog interpolation at crossings. The material
preserves the engine's fog and distinguishes setup 20, with depth tests
and writes off, from setup 29, with both on. The original Corneria
on-rails ground path still uses its accepted strip implementation.

Both remaining `aCoGoodLuckTex` meshes, `ast_corneria_seg6_gfx_168D0`
and `ast_corneria_seg6_gfx_BBD0`, use the existing live-scroll path.
The pilot-head and Garuga debris initializer audits checked the
specific tables and their display-list readers. The ending's Falco
and Peppy entries use the branch that treats the first field as a
display list and leaves the animation field null. The compiler still
checks the mesh, textures and other aliases after this narrow audit.

The package uses 196,400 bytes of the original 192 KiB allowance. This
includes a 3 KiB reserve for clip metadata. The baked blob is 822,060
bytes. The clipping planner needs about 7 KiB of scratch RAM and can
stage up to 6.75 KiB of generated vertices per draw in the existing GU
list. Fox, Slippy and Falco heads fit. Peppy and all ten Garuga debris
lists qualified but exceeded the package budget. The existing automatic
variants remain resident.

For the bounded arena comparison, the existing neutral input fixture
uses the game's all-range transition after the intro. Both arms use
the same GU Fast PRX at 333 MHz with 60 Hz interpolation and Async ME
audio. Mode `k` keeps the live-texture baseline. Mode `g` enables the
new paths. Stop HostFS and detach the PSP when the comparison finishes.

```sh
NATIVE_WORLD_CENSUS=1 NATIVE_CORNERIA_CAPTURE=1 bash experiments/native-bolse/build-manual.sh
bash experiments/native-bolse/run-corneria.sh arena-ground-ab k g
NATIVE_WORLD_CENSUS=1 bash experiments/native-bolse/build-manual.sh
python3 experiments/native-bolse/assets.py
```

Both physical PSP arms completed with 440 presentations, matching tick
counts and four framebuffer captures each. Across ticks 1700–1915
(431 presentations per arm), mean frontend time fell from 5.198 to
4.228 ms. The last 31 presentations (ticks 1900–1915) fell from 8.104
to 6.840 ms. Clip and terrain planning averaged 0.234 ms overall and
0.413 ms in the last window. The timed compatibility fallback bucket
for clipping and all-range ground went from 0.982 and 1.278 ms,
respectively, to zero. The new arm submitted 937 native ground tiles
over the 431 presentations. Mean GU draw submissions rose from 31.75
to 42.55 and native indices rose from 685 to 1,416 per presentation.
Mean presentation intervals remained near 16.7 ms across the window.
These submission counts describe GE workload. The fixture did not
isolate GE execution time or cover the entire Granga fight.

The standalone Bolse payload still compares byte for byte. The manual
EBOOT uses normal mission progression. In the next sweep, check the
arena floor as the camera turns and near the edge, clipping around
terrain and highways, and the large translucent boss explosion. The
census detail CSV now includes the clip planes responsible for a
compatibility rejection.

#### Native world asset residency

The manual GU Fast build now streams shared and mission-specific native
packages from EBOOT DATA.PSAR. See
[native world asset residency](native-world-residency.md) for package
ownership, GE lifetime, measured PSP memory and mission validation.

#### Native Fast GU 2D submission

The display-list frontend can batch adjacent rectangles as GU sprites
and combine runs of single-row IA8 uploads. See
[native 2D submission](native-world-2d.md) for the title-card workload,
shared radio atlas and the PSPLink comparison.

## Aquas producer work

The [draw-preparation capture](native-world-draw-preparation.md) reuses the
controlled Aquas fixture and the engine matrix census. Sample dynamic lighting,
limb callbacks and matrix pool recording separately from display-list stores.
Measure clean producer savings on fresh-task intervals. The per-call scopes
are expensive enough to change scheduling and stay out of clean builds.

The current n64psp VFPU multiply is faster on aligned operands, but it changes
the scalar engine result for most captured pairs. Staging or realigning the
matrix stacks addresses the load contract and leaves the arithmetic difference.

Precomputing the exact coefficients of the arctangent recurrence cut
0.155 ms from dense Sculpin draw generation in the paired run. It left
delivery at 53.687 FPS and expanded the routine from 196 to 836 bytes.
The playable build keeps the scalar loop.

## Direct secondary light direction

The [Aquas second-light comparison](native-world-second-light.md)
removed two angle conversions by rotating the already normalised light
direction into view space. Caching the camera rotation by effective
roll, pitch and yaw avoids repeated setup across lights in a view.
The paired PSP run saved 1.532 ms in producer draw generation and
delivered 56.042 FPS from 54.599. Four captured framebuffers matched.
One-unit packed-direction differences in the host probe limit the
change to GU Fast.

## Dynamic surface preparation

The Titania dynamic surface experiment recovered in the
[GE research log](../experiments/ge-optimisation/README.md)
pairs immutable indexed topology with the live row geometry. Resolve each
row's tagged matrix at presentation time, then classify bounds before
preparing its vertices. Stage admitted vertices in GU-list storage so the
GE can consume them after the renderer releases its task input lock.
Carry forward the original texture phase, software lighting and fog, and
keep the original clipping path for boundary rows. On Titania, row-wide
bounds rejected almost every row for native drawing. Splitting at triangle
boundaries admitted 8,674 of 9,360 rows but increased total frontend time
by 0.379 ms in the paired run. Admission alone gives little information
about packing and submission costs. Measure fresh and replay frontend
time before promoting a new path.

In the Zoness follow-up,
GE projection bypassed compatibility vertex transforms for admitted
groups. GE lighting removed the camera-dependent colour key and enabled
46.9% reuse from earlier presentations. The remaining compatibility work
and added preparation and submission still raised total frontend time
by 0.230 ms. Measure how much of a surface's workload leaves the CPU
before treating reuse or GE admission as a performance win.

## Media Engine audio and graphics scheduling

See [ME measurements and ownership](ME.md) and [VME datapath and previous
experiments](VME.md). The native GU campaign delivers 528 stereo frames at
32 kHz per block in the measured windows. The worker starts mixing almost
immediately before the producer asks for completion. Awaiting that result
can overlap rendering. Time the service on the worker, then price the
whole producer cycle with the output-space wait separated.

Baseline Aquas and Bolse used 36.2% and 49.7% of the ME for audio. Bolse
had 8.30 ms free on average per block but as little as 1.66 ms of estimated
margin after the producer and handoff costs. This argues for short
interruptible graphics chunks and priority audio service. Pin the memory
ownership of diagnostic state as carefully as production state. A trial
that passed mixer comparisons lost all PCM output when ME counters shared
a cache line with the CPU reservation fields. Verify consumption as well as
arithmetic before interpreting throughput.

Keep the low 32 bits of the ADPCM predictor in the integer accumulator
through the multiply-add chain. Preserve saturation and decoder history.
In rotating trials the predictor reduced average service by 12.8% in
Aquas and 13.8% in Bolse. The original stereo envelope loop remains.
The CPU now inspects each stereo sample for diagnostics only with logging
enabled. This removed about 50–54 µs per block in the measured scan.
These changes apply to both graphics qualities. See the [reproduction
guide](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-capacity/README.md) for what each build
measures and how to verify the quiet native campaign archive.

Repeated state pointers also cost Allegrex time during command publication.
A per-task exact address check saved 29 µs in Aquas and 42 µs in Bolse,
including table clearing and publication. Keep the range overflow fallback.
Synthesis still dominates CPU preparation. The larger ME saving is useful
for bounded concurrent work even where presentation throughput is unchanged.

A standalone PSPLink probe verified a guarded 32 KiB ME stack allocation on
the PSP Go with VME startup. At 222/111, overlapping shared DDR bursts added
153–156 µs to a fixed Allegrex uncached read versus ME-local bursts. Delaying
the bursts until after the read brought the paired difference close to zero.
This isolates a placement effect for the synthetic workload. The
[memory follow-up](memory-architecture.md#bounded-local-memory-follow-up)
records the tested address range and a copy-backed mixer trial for measuring
the effect with cached audio and real GE submission.

### Combined audio acceptance

The [combined assessment](ME.md#combined-capacity-and-acceptance) records
11.6% lower Aquas and 14.3% lower Bolse mean ME service. The Allegrex
phase sum fell by 100 and 112 µs. The intermediate Aquas slowdown did
not recur at its original magnitude. Final swaps/s were 59.042 versus
59.363, with seven versus five presentation misses. Keep measuring
presentation separately from audio service.

1. The [compact envelope implementation](VME.md#production-implementation-and-limits)
   resolves the gain sequence through cyclic reads and transposed samples.
2. The [full-mix FIR comparison](VME.md#corrected-fir-decision) closes
   fixed schedules. Preserve decoder and filter history.
3. For n64psp, extract the scalar predictor with its feedback vectors once
   a second consumer can validate it. Generalise cache coverage tests
   independently of SF64 command and worker ownership.
4. For the PSP Survival Guide, propose a worked example on keeping low-word
   sums in LO, protecting entire shared cache lines, validating audio at
   consumption and budgeting from the worst producer cycle. Include the
   negative control where matching mixer results hid a silent output queue.
   Keep the measured timings specific to this workload.

## Compact VME envelope investigation

The [corrected physical controls](ME.md#corrected-forced-entry-and-compact-envelope-validation)
show an inclusive reduction of about 1.26 ms per job on both levels.
Treat the earlier scalar fixtures as timing history. Forced scene entry
can leave a sequence player muted even with full channel volumes.
Validate music, effects and speech separately and check actual playback.

The [address proof](VME.md#compact-address-proof) shows a useful PSP
Survival Guide example. Permute PCM once per voice, cycle a short table
and keep accumulators in that order through compatible work. Gather once
per channel at the dependency boundary. This may also fit tiled texture
or component transforms. Concurrent ME arithmetic can overlap VME work.
Apparently idle rings were unsafe to modify. Keep bounded issue, guarded
local transfers and the descriptor comparison harness as candidates for
n64psp once another consumer confirms the contracts. Keep the SF64
classifier and scene-specific checks local. See the [toolkit audit](VME.md#vme2-tooling-audit)
before choosing a generated execution wrapper.

**Accepted for the tested physical profile.** The
[alternating integrated check](ME.md#integrated-acceptance) gives the
production decision. Aquas mean service fell 17.9% and Bolse 16.9%
with similar mean command counts. Both tails improved. The initial
qualification covered the T2 ME at 333/166 with firmware 06060110.
The [222 MHz follow-up](memory-architecture.md) supersedes this profile
restriction. The original compact worker prebuilt three register
images and defers publication until all four outputs are validated.
No graphics concurrency or resampling change. Prioritise longer
campaign transitions and suspend checks on each supported core.
The diagnostic-free compact reference is staged in
`build/psp/audio-compact`. Keep `build/psp/audio-optimisation` as the
scalar reference.

## From audio service to GE-first rendering

The [revised worker](ME.md#worker-retirement-and-ownership) uses one
boot and a worker-owned exit report. The [streaming result](VME.md#accepted-envelope-changes)
replaces wet scratch writes with direct PE routing and changes only
35 register words between acknowledged programs. The full-mix
[service comparison](ME.md#final-service-and-capacity) saved another
266/402 µs per Aquas/Bolse job including cache work. The separate
quiet pair is in build/psp/audio-lifecycle. Retain the scalar resampler,
MADD predictor and the current profile gate. The evidence supports
moving primary research to geometry. Uninterrupted audio service still
reached 7.337 ms and no renderer budget has been qualified.

For n64psp, separate image-difference tests, ring address descriptors
and guarded transfer helpers from SF64 voice admission. For PSPDEV,
propose explicit capability definitions independent of the shared
header version, bounded waits with distinct transfer and execution
status, and a descriptor conformance test with mcidclan's samples.
The Survival Guide could demonstrate staggered operand arrival,
the need to disable stale writers, the signed high-half counterexample
and timing work while busy. Include hardware profile and complete costs.
These are contribution proposals only.

### First investigation on the native campaign

Use the existing GU campaign, with corrected audio. The regions,
schedule and clip code is under experiments/native-bolse. Keep the
shared Fast3D semantics in src/psp/gfx/gfx_psp_dl.c and the public
boundary in renderer_bridge.c. Keep PSPGL and the compatibility path.

| Domain | Work today | Stage to remove or retain |
| --- | --- | --- |
| Ordered static meshes and instances | World_Build and the schedule preserve draw order. World_DrawMesh binds indexed spans, projection, modelview, tint, supported lights and fog. Bolse instances and ground have specialised paths. | Preserve persistent GE vertices. Amortise state for whole compatible runs. Avoid a second compatibility load where slot liveness proves it unnecessary. |
| Boundary geometry | World_ClassifyBounds can cull, admit, build a CPU clip plan or fall back. World_ClipSpan projects and emits new vertices. Corneria ground classifies rows. | Test conservative run bounds against the GE's validated projection and clip range. Keep near, w, fog and edge exceptions until measured coverage agrees. |
| Dynamic surfaces, particles and generated UVs | Task-local positions, lighting or texgen and ordered queues can still require packing and copying. | Give the producer the GE layout once per changed simulation sample. Index immutable topology and vary matrices, lights and texture phase per presentation. Preserve transparency ordering. |
| Compatibility leaves and live slots | psp_gfx_dl_load_vertices still calls n64psp packed transform/project/light or transform/project, resolves texgen, fog and clip codes. Per-triangle clipping, attribute interpolation and backend packing follow where needed. | Admit only when an entire load-to-last-consumer chain can go. Track ModifyVtx, mixed projection, screen-space, unsupported lighting, combiner, palette and texture inheritance. Restore live slots and logical state at exits. |
| UI, radio and ordered overlays | Screen-space order and coverage are observable. | Leave these out of the first 3D test. |

Start with Titania terrain as one producer-owned surface and use Zoness
water as the second test. Historical paired reports under
build/experiments/native-bolse/dynamic-surface-validation and
zoness-ge-validation show the following.

* Titania admitted 8674 of 9360 visits with 475 clip and 211 cull.
  Frontend went 17.904 → 18.283 ms. Fresh and replay both regressed.
  Avoid reinstating per-triangle classification plus software shading.
  Build contiguous row strips or indexed tiles with positions and
  normals once, preserve seams and winding, bind the interpolated row
  matrix and let the GE project and light whole interior tiles.
* Zoness removed camera dependence from the vertex colour key and
  reused 46.9%. Frontend went 14.185 → 14.415 ms. Even matching
  simulation signatures did not guarantee visual parity. Check water
  phase, specular response, fog and alpha at matched views. Reuse
  topology and simulation-owned streams throughout replay. Avoid
  repacking the visible subset every presentation.

**Proposed gate.** First measure exclusive per-domain cost and surviving
compatibility work. Extend World_ProfileBegin/End by sampled run, with
child time removed, fresh/replay split, counts for transform, projection,
light, clip, packed bytes, late slot reloads, state changes and GE
submissions. Record producer cost too. Rank by eliminable time. Compare
compatibility and the whole-surface producer in one build. Reject an
unsupported run before emission. Preflight list capacity, inherited
textures, projection, material and every later read. Use a generation
per surface and retain both vertices and indices to a GE fence.
No silent draw duplication. Record hardware images at ticks 540, 925
and 1070 plus camera crossings, resets and wrap. Validate silhouettes,
depth, fog, light direction and motion. Check fresh/replay frontend,
GE wait, frame tails, audio margin and traffic. Promote visually sound
wins to Accurate and Fast. Reduce clocks only after the 333/166 control
and a separate audio qualification at each clock. No live clock switch.

### Producer-owned Titania terrain trial

The [GE research log](../experiments/ge-optimisation/README.md) records
the current PSP Go controls and same-binary terrain runs. The 4:3
control spent 6.249 ms in the terrain frontend on fresh presentations
and 6.126 ms on replays at ticks 800–1079. The producer took 0.132 ms
per simulation across the same window. Terrain was the best measured
target for eliminating compatibility work. Zoness had about 5.2 ms
of historical water frontend time, while current neutral Corneria
and Bolse references had 4.1 and 5.8 ms in their full frontends.

Publishing only dirty terrain rows into the scheduler's task pools
cost 16–19 µs per simulation in the first two arms. Replays reused the
published vertices, and task acknowledgement fenced their storage.
Each draw kept the existing interpolated matrix, current GU fog and
material. The last row restored the outgoing Fast3D slots. Indexed
triangles and contiguous strips skipped about 248 of 832 compatibility
vertex loads. Strips sent 222 GE primitive inputs per presentation
against 555 for indices at the same admission. Both increased total
renderer time under that admission rule. The savings from fewer
vertex loads did not cover bounds checks, mixed submission and the
software geometry that survived around the boundaries.

Widening the side admission to four times the viewport with a GE
scissor made the strip path useful. Splitting the two very wide outer
cells from the 13-cell body removed more compatibility work without
classifying individual triangles. In the matched neutral run, the
terrain scope fell from 6.226 to 1.490 ms fresh and from 6.113 to
1.389 ms on replays. The candidate loaded 53 of the previous 832
compatibility vertices and drew 308 of 390 cells on the GE. Paired
renderer wall time fell by 4.84 ms fresh and 4.81 ms on replays.
Software swaps increased from 55.19 to 59.76 per second. Apply side
guard bands only where the viewport and scissor contain the resulting
primitives. Keep a compatibility path for near and far intersections,
unsupported materials, and the final row's outgoing vertex slots.

The steered same-binary unified run reproduced the result at
333/166 with Async ME audio. Paired renderer time fell by 4.78 ms
fresh and 4.54 ms replayed, and p99 swap interval decreased from
24.57 to 21.56 ms. The quiet native campaign preview exposes the
qualified GU Fast 4:3 path for manual acceptance. Complete mission
progression and Accurate qualification remain open.

### Titania in 16:9

Use 480 × 272 as the primary performance configuration. The accepted
4:3 preview withheld its native geometry in widescreen. The
[16:9 qualification](../experiments/ge-optimisation/widescreen.md)
uses the original widescreen core and both outer cells. It publishes
dirty strips to task-owned storage and uses the original interpolated
matrices. Each guard limit comes from the actual GU viewport center
and half extent, with a margin inside the GE's 0–4096 screen range.
The original pipeline handles near and far crossings, out-of-range
groups, and the final row's outgoing vertex slots.

On the PSP Go at 333/166 with Async audio, the neutral GU Fast
control reached a worst 30-swap window of 40.03 swaps/s. The native
path improved that to 56.39 and cut the selected window's missed
presentation deadlines from 101 to 5. Paired renderer time fell by
6.70 ms fresh and 6.55 ms on replay. The remaining tail is mostly
scenery and actors, averaging 7.83 ms of frontend time in the
slowest native window. Measure that workload before changing terrain
submission again.

The steering run reproduced the Fast improvement. Its worst 30-swap
window went from 40.25 to 56.03 swaps/s. The qualified Accurate
terrain path uses the GE lighting approximation only for this surface.
It saved 5.51 ms fresh and 5.65 ms on paired replays in the steered
run. Accurate p99 swap interval fell from 32.24 to 25.35 ms. The
standard unified build includes both paths, with the original
compatibility renderer for PSPGL and unsupported terrain draws.

A read-only snapshot of the silent preview found a retired ME worker
with a timed-out pending job. Old PCM contained nonzero samples and
the queue had drained. In the neutral comparison both arms played
1,133 blocks with no output errors or queue starvation. An Async
mode label alone cannot establish that the worker is still making
progress.

### Titania actors during Peppy's barrel-roll prompt

The [actor and scenery study](../experiments/actor-geometry/README.md)
profiles the standard unified renderer without the experimental ordered
campaign package. The fixture uses normal Titania audio initialization.
Check signal variation in successful PCM blocks as well as output and ME
status, since the earlier forced entry could produce a small DC offset.
The Go reproduced 41.38 swaps/s across radio message 20290 at ticks
2328–2451 with audible Async audio. Actors took 10.14 ms per presentation
over the prompt, rising to about 12 ms in the slowest windows. The final
GE wait remained small compared with the frontend.

Granga fighter 2 led the longer audit. The bomb body led the exact prompt
window and needs additional palette and combiner support. A same-binary
fighter pilot shares immutable geometry across instances, uses the interpolated modelview,
keeps five material spans in order and lets the GE project and light the
mesh. The proven continuation and exact fallback reduced compatibility
loads from 280 to 29 per presentation during the prompt. Paired frontend
time fell 0.70 ms fresh and 0.65 ms on replay. Swaps increased to 42.75/s.
The next recoverable classes include rigid bomber limbs and landmines.
The bomb body needs support for live palette and primitive-alpha state.
The prototype remains isolated pending broader visual and mission checks.

The [persistent actor follow-up](../experiments/actor-geometry/persistence.md)
uses the standard retained manifest and ordered span program for the fighter,
both bomber limbs and the landmine. The four leaves share immutable GE
geometry across instances and improved the prompt from 42.25 to 44.18
swaps/s in one same-binary PSP Go comparison. The bridge established a
local CI8 palette contract but cost more with retained dispatch. The
follow-up records the remaining material preparation and slot work and
the palette reference that still blocks the bomb body.

### Eventual concurrent renderer proposal

The pinned [OOT renderer design](https://github.com/z2442/oot-PSP/blob/afc762c4d1a30a4f71411720be486c035af3de35/docs/psp-me-render.md)
and [implementation](https://github.com/z2442/oot-PSP/commit/afc762c4d1a30a4f71411720be486c035af3de35)
overlap frame N interpretation with N+1 game work. The driver owns GU
start, GE stall publication and completion. A one-line mailbox handles
service requests. The linker isolates writable renderer and GU sections
at both ends. The scheduler binds captured segments and interpolation
indices from three histories. Audio bypasses the graphics queue and
is serviced at interpreter yields and during driver waits. The
[code review](ME.md#rendering-literature-and-requirements) covers the
poll interval, FCSR and cache transitions. Those are design precedents.
SF64 has no measured equivalent speedup.

1. Prove the GE path first. Then try a disposable visibility or material
   classification buffer outside the audio job. Feed immutable bounds
   and transforms with a sequence, epoch and deadline. Return only
   masks or ordered packet indices. Compare to the CPU before use.
   Late results are discarded. Keep VFPU-heavy work on Allegrex.
2. Start with one outstanding frame. Capture task pools, segment bases,
   native package generation, textures, animation sources, current and
   previous identity maps, starfield, wrap and presentation fraction.
   SF64 has two ordinary pools and global sPresentation and
   sPreviousMatrix. A third history or private copy must be pinned
   before allowing another simulation write. Reset invalidates future
   binding. It must not recycle a referenced generation.
3. Put driver and worker command, result and audio ownership on isolated
   64-byte lines. Verify linked addresses. Publish immutable ranges
   before RUN, acquire results by sequence. Save FCSR around service.
   Use bounded chunks with time checks inside long runs and cache
   misses. Service audio first, including during any main-core request.
   Measure worst request-to-service time against a no-graphics control.
   The observed six-plane tests establish only small local work.
4. Allegrex alone owns GU list allocation, textures, rollover, kernel
   calls, GE stall/fence updates and present. Resolve renderer services
   in order without waiting on oneself. Separate frontend input release
   from GE completion. GU currently unlocks task inputs before submit.
   Never let GE consume private ME stack data. Drain on scene teardown,
   mutable asset replacement, mode changes and suspend.
5. Reject the design if worker publication, lost VFPU throughput,
   cache traffic or bus contention consumes the overlap. Track actual
   audio queue health and graphics completion deadlines together.
   A timeout quarantines worker storage until acknowledged. Fall back
   on independent inputs only, before ordered effects are submitted.
   No production renderer migration in this experiment.

## Eliminate recurring audio work before scheduling more of it

[Prepared samples](audio-assets.md) share the same resampler, effects,
envelope and output paths in both graphics quality modes. The source bank
is already resident. Decode selected samples once into aligned immutable
storage before the worker boots. A runtime memory probe should hold the
real candidate allocation while checking headroom. A maximum allocation
after level load does not establish a safe peak through transitions.

Rank avoided work per byte over several scenes and validate one common
selection at every budget. The Aquas and Bolse density estimate at 512 KiB
was 88.985%. The eleven-scene shared estimate was 75.753% with just 25.993%
in Aquas. At 2 MiB the shared estimate reached 99.354%. Count actual
requests separately from the ticks they would have cost. Keep a plain
ADPCM control, isolate aligned loads and compare uninterrupted populations.
See [commands and measurement definitions](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-assets/README.md).

The hardened Go runs reduced matched ME service by 22.8% in Aquas
and 32.6% in Bolse. In Aquas the frontend got faster while the VBlank
proxy interval grew from 21.402 to 22.787 ms. The earlier series moved
the other way. Keep software swaps, presentation and audio measurements
separate. Manual Aquas acceptance covers gameplay and sound only.

### Charge the whole FIR operation

[Exact resampling](audio-resampling.md) uses the same scheduled scalar
loop on the ME and Allegrex. Four independently rounded products limit
accumulation options. Keep the next source read after the current store
for overlap. Filling multiply latency and simplifying history and address
updates cut per-call cost by about 11% and matched complete ME service by
about 5% in both active missions. Paired C reduced sampled FIR time but
lost complete service. Compare clean jobs and keep sampled costs separate.

The [single-execution VME2 graph](VME.md#single-execution-fir-with-vme2)
kept both pair sums in staging. Generic operand preparation and upload
alone cost over three scalar FIR operations. Reusing the envelope owner
cannot supply missing indirect addressing or turn linear BASE output into
the required transposed TOP input. Verify the memory path before
optimising issue count.

## Titania CPU actor bottleneck and Accurate retained rendering

Titania's Peppy prompt window (ticks 2328–2451, 16:9 480×272, Async audio,
333/166 MHz on PSP Go) started at **40.92 swaps/s** in GU Accurate
(21.297 ms Fresh / 21.257 ms Replay frontend, **10.313 ms** in `actor`,
**12.551 ms** in Worst-30 `actor`, 78 missed deadlines).

Hardware audits identified five compounding bottlenecks in the shared Fast3D
frontend and GU retained pipeline—all fixable without visual compromises so
Accurate, Fast and PSPGL all benefit:

1. **Spurious deferred slot materialisation**: A single-entry deferred record
   forced full `psp_gfx_dl_load_vertices` whenever a smaller retained mesh
   followed a larger one (e.g. `aTi1Bomb1DL` → `aTi1Bomb2DL`). Replacing it
   with a 16-entry `sDeferredPool` and per-slot owner array (`u8 sDeferredSlotOwner[64]`)
   eliminated all spurious materialisations (`vtx = 0.000 ms` across retained actors).
2. **Whole-mesh VFPU model-space CPU lighting (`n64psp`)**: For orthogonal
   uniform-scale modelview matrices, transforming the 1–2 light directions into
   model space once per mesh allows lighting pre-normalised 32-byte vertices in
   a pipelined, 2×-unrolled VFPU loop (`n64psp_modelspace_light_stream_opaque_vfpu`
   in `lib/n64psp`) that writes uncached GE vertices in strict ascending order
   and eliminates redundant per-span matrix setup.
3. **Batched GU mesh submission and per-span material caching**: Splitting
   `BeginMeshDraw` / `DrawMeshSpan`, caching viewport/fog/front-face/UV state,
   adding `PspGfxRetainedSpanCache` (plus an 8-slot env-blend cache for
   `ENV_TEX_PRIM_ALPHA_BLEND` glow meshes like `aOrbDL` with exact view-space
   `depthBias`), and O(1) `gRcpSetupDLs` fast-apply removed repeated per-span
   state and texture-hash overhead.
4. **Expanded Titania retained coverage**: Supporting CI4 local palettes and
   unresolved segmented palettes (`0x0700AAF8`, preserving `ctx->texturePalette`
   verbatim like `G_LOADTLUT`) admitted `aTi1BridgeDL`, `aTi1Bomb1DL`,
   `aTi1Bomb2DL`, `aTiCactusDL`, `aTi1Pillar1DL` and the three Tripod limbs
   (`ast_enmy_planet_seg4_gfx_{58E0,4F0,8A90}`), lifting the Fast-only gate on
   persistent actors.
5. **2-way 16 KiB I-cache discipline**: Splitting cold branches out of
   `psp_gfx_dl_retained_dispatch` and `psp_gfx_dl_retained_draw` and pinning the
   hot retained inner pipeline into unused slots (`960..7424`, `10560`, and
   `185408`) without expanding `pinned_end` into colliding 8 KiB sets recovered
   ~0.9 ms on Replay and kept `ground` / `effects+shots` / `backdrop+HUD` clean.

Physical PSP Go measurements over the Titania prompt window (ticks 2328–2451,
zero 3D/HUD pixel diff verified on matched `ge-view-{2268,2390,2510}.rgb565`
captures):

| Configuration | Swaps/s | Fresh / Replay (ms) | `actor` (ms) | Worst-30 `actor` (ms) | Missed |
| --- | --- | --- | --- | --- | --- |
| GU Accurate 16:9 baseline | 40.92 | 21.297 / 21.257 | 10.313 | 12.551 | 78 |
| GU Accurate 16:9 optimised | 56.64 | 15.503 / 14.488 | 5.154 | 6.132 | 14 |
| GU Fast 16:9 optimised | 59.02 | 13.629 / 14.438 | 4.530 | 5.206 | 4 |
| GU Accurate 4:3 regression | 55.72 | 15.687 / 14.486 | 5.593 | 7.603 | 18 |

The remaining ~1.0 ms gap between Accurate (`56.64 swaps/s`) and Fast
(`59.02–59.25 swaps/s`) is the intentional boundary between exact CPU
transfer-LUT lighting in Accurate (~1,800 streamed vertices/frame) and
approximated GE hardware lighting with persistent static vertices in Fast.

## Titania checkpoint Tier 1

The retained compiler now qualifies static leaves from `ast_7_ti_1`,
`ast_titania` and `ast_common` on each build. It checks the compiled
commands and local vertex, texture and palette sources. The source audit
rejects writes and unreviewed address aliases. The two Desert Rover
limbs have explicit overrides for their skeleton initializers. This adds
19 qualified leaves, including the checkpoint arrows and center, silver
ring, bomb, skull, ribs and second pillar. Runtime material and clipping
checks determine which visits can use retained rendering.

The GU dust path writes one compact record per puff. It batches
consecutive eligible puffs in their original blend order, using a padded
IA8 atlas and the existing colour transfer and texture conversion. The
Fast3D fallback handles clipped puffs and restores the last puff's vertex
slots and render state.

Titania terrain emits one packet with the existing interpolated row
matrices. GU state is shared across consecutive native rows, with
indexed strips joining the visible core and sides where the draw order
allows. Boundary cells retain software clipping and the final row
restores the outgoing Fast3D slots. Each row has its own model matrix.

On PSP Go at 333/166 MHz in GU Accurate, 16:9 at 480 × 272 with Async ME
audio and the seeded infinite-shield fixture, the checkpoint window
at ticks 3758–3779 measured as follows.

| Metric | Control | Tier 1 |
| --- | ---: | ---: |
| Swaps/s | 42.05 | 52.42 |
| Fresh / replay frontend, ms | 20.65 / 19.30 | 16.50 / 14.79 |
| Actor + scenery, ms | 9.41 | 5.71 |
| Ground, ms | 2.37 | 1.73 |
| Native terrain draws per presentation | 53.1 | 23.4 |
| Effects + shots, ms | 3.90 | 3.64 |
| Missed presentation deadlines | 13 | 6 |

Across ticks 3250–3799, throughput rose from 56.81 to 59.14 swaps/s.
All 549 paired fresh gameplay signatures matched. The slowest 30-swap
window in that range still reached 50.49 swaps/s. The three matched RGB565
captures show the same terrain silhouettes and geometry placement, with
most pixel differences around the Landmaster and nearby dust. The
instrumented run finished with Async ME audio and zero starvation or
output errors. The 4:3 GU Accurate regression completed the same interval
at 57.69 swaps/s with working audio and no visible overflow into the
pillarbox bars in the checkpoint capture.

The production unified PRX reached the opening sequence through PSPLink
with both GU and PSPGL selected. The checkpoint measurements used the
instrumented PRX.

```sh
make -j12 psp
python3 tests/psp/test_retained_generator.py
python3 tests/psp/test_native_audit.py
PACE_BUILD=build/experiments/titania-tier1/diagnostic bash experiments/actor-geometry/build.sh
PSPLINK_HOSTFS=build/experiments/titania-tier1/hostfs PACE_BUILD=build/experiments/actor-geometry/ge-accurate-s12 \
  PACE_FIRST=3250 PACE_LAST=3800 bash experiments/frame-pacing/run.sh titania-tier1-control-repeat D41488
PSPLINK_HOSTFS=build/experiments/titania-tier1/hostfs PACE_BUILD=build/experiments/titania-tier1/diagnostic \
  PACE_FIRST=3250 PACE_LAST=3800 bash experiments/frame-pacing/run.sh titania-tier1-candidate D41488 D41492
python3 experiments/actor-geometry/report.py \
  build/experiments/frame-pacing/captures/titania-tier1-control-repeat/D41488 \
  build/experiments/frame-pacing/captures/titania-tier1-candidate/D41488 \
  --ticks 3758 3780 --leaves 8 --compare
python3 experiments/actor-geometry/report.py \
  build/experiments/frame-pacing/captures/titania-tier1-candidate/D41492 \
  --ticks 3250 3800 --leaves 0
```

### Titania Tier 2 and retained lit-vertex replay

Building on Tier 1, four further GU Accurate improvements were implemented and
measured on the PSP Go at 333/166 MHz, 16:9 at 480 × 272 and Async ME audio:

1. **Single-matrix batched Titania terrain**: `Ground_PublishNativeTerrain`
   maintains a scroll-continuous world-relative Z offset per ring row and bakes
   it into `PspTitaniaPool::vertices` on row pack, allowing `Ground_DrawTerrainRows`
   to emit a single shared modelview matrix and `psp_titania_render` to submit
   all visible rows in one `sceGuDrawArray` call after a `fullRow` AABB check.
   This cuts `ground` from 1.60 ms (22.3 draws/frame) to 0.91 ms (1 draw/frame)
   while keeping producer copies at 0.13 rows/tick.
2. **`SETUPDL_64` static meshes and Titania dust fast path**:
   `psp_gfx_dl_retained_dispatch` now admits `unlitPrim && possiblePremul`
   leaves onto `posUvStatic` by packing premultiplied `meshColor` per span,
   unlocking persistent static draws for `aCheckpointCenterDL`,
   `aLandmasterTankTracksDL`, `aLandmasterShadowDL`, `aLandmasterThrusterDL`,
   `aPlCloudsDL` and `aPlFireSmokeFrame*DL`. `psp_titania_dust` caches its
   atlas handle, batches runs of 1 or more puffs and restores `SETUPDL_64`
   directly instead of replaying a software vertex load.
3. **Generic `Limb` auto-qualification and group expansion**:
   `native_asset_compile.py` automatically recognises `Limb` struct initialisers
   without per-leaf manual entries, denies 100%-rejected `G_TEXTURE_GEN` leaves
   (`aCheckpointArrowDL`, `aItemSilverRingDL`), and expands `automatic_groups`
   across Titania, Landmaster, Macbeth, Corneria, Aquas and Zoness (630 total
   qualified leaves, 641 KiB packet budget). On Macbeth (`ticks 540–1099`),
   this alone raised GU Accurate throughput from 45.67 to 54.74 swaps/s
   (−3.31 ms Fresh, −3.36 ms Replay).
4. **Model-space lit-vertex replay cache** (`gfx_psp_retained_replay.inc.c`):
   An earlier diagnostic trial (`experiments/retained-replay/`) regressed Fresh
   by +0.67 ms due to per-span metadata copies, dead GE vertex allocations, and
   a bit-exact `memcmp` on the modelview matrix that missed 99.5% of
   interpolated Replay frames. Replacing that with a minimal lit-vertex-only
   cache keyed by `(epoch, generation)` from
   `PspFrameInterpolation_GetPresentationStamp` and comparing unit model-space
   light directions (`dot >= 0.995`, where camera motion cancels out
   mathematically) achieves 100% vertex reuse on Titania (`1,021`–`1,452`
   vertices/Replay) and Macbeth (`1,137` vertices/Replay) with only +0.07–0.13 ms
   Fresh cost for −0.28 to −0.51 ms matched Replay savings (up to −0.83 ms in
   Titania's worst window). Across all matched Replay and forced-midpoint
   RGB565 captures on both Titania and Macbeth, zero pixels differed by more
   than one RGB565 LSB, qualifying the optimisation for production GU Accurate.

| Scene and configuration (PSP Go, 16:9, Async ME) | Overall swaps/s | Worst window swaps/s | Fresh / Replay frontend, ms | Missed deadlines |
| --- | ---: | ---: | ---: | ---: |
| Titania `3250–3800` Tier 1 (`c24da51e`, GU Accurate) | 59.12 | 52.18 (`3758–3778`) / 50.35 (worst 30) | 12.12 / 11.39 | 13 |
| Titania `3250–3800` Tier 2 without replay (GU Accurate) | 59.40 | 54.28 (`3758–3778`) / 52.70 (worst 30) | 11.33 / 10.71 | 8 |
| Titania `3250–3800` Tier 2 + lit-vertex replay (GU Accurate) | 59.46 | 55.11 (`3758–3778`) / 53.19 (worst 30) | 11.41 / 10.36 | 7 |
| Titania `3250–3800` Tier 2 (GU Fast) | 59.75 | 56.29 (worst 30) | 10.47 / 10.13 | 2 |
| Titania `3250–3800` Tier 2 (4:3 GU Accurate) | 57.47 | 44.17 (worst 30) | 13.51 / 12.68 | 44 |
| Macbeth `540–1099` before expansion (GU Accurate) | 45.67 | 37.35 (worst 30) | 19.01 / 18.18 | — |
| Macbeth `540–1099` Tier 2 without replay (GU Accurate) | 54.74 | 43.83 (worst 30) | 15.70 / 14.82 | 97 |
| Macbeth `540–1099` Tier 2 + lit-vertex replay (GU Accurate) | 54.92 | 43.61 (worst 30) | 15.85 / 14.47 | 94 |

### Phase 2A and 2B: Native batched effects, guard-band clipping, and retained expansion

Follow-up work addressed the remaining `effects+shots` wall on Titania and `objects` wall on Macbeth (measured on the same PSP Go at 333/166 MHz, 16:9 at 480 × 272 and Async ME audio):

1. **Native batched planet effects with affine GE guard-band clipping** (`gfx_psp_titania_dust.inc.c`, `fox_edisplay.c`, `fox_effect.c`, `fox_ti.c`):
   - `Effect_DrawAll` buckets active effects into five passes in one scan (Pass 0: `OBJ_EFFECT_TANK_TRACKS`, Pass 1: `OBJ_EFFECT_TI_DUST`, Pass 2: planet `OBJ_EFFECT_FIRE_SMOKE_1..3` + `OBJ_EFFECT_360/361/362/365` + `OBJ_EFFECT_SMOKE_1` + `OBJ_EFFECT_SMOKE_2`, Pass 3: `OBJ_EFFECT_CLOUDS`, Pass 4: all other effects in slot order) and skips redundant intermediate `Matrix_SetGfxMtx` calls so each batched effect records a single final matrix.
   - All 18 planet fire/smoke frames (`aPlFireSmokeFrame1..13Tex` RGBA32 + `14..18` IA16 expanded to RGBA32) are packed once into a 256×128 padded `PSP_GFX_TEXTURE_RGBA32` atlas with `request.premultiply = 1`, enabling `Effect_FireSmoke`, `Effect_Effect360_361_362`, `Effect_Effect365`, `Effect_Smoke1`, and `Effect_Smoke2` (`alpha != 0`) to submit in a single GU draw call alongside cached single-draw paths for tank tracks and clouds.
   - Replacing the strict `[-1, +1]` 8-corner `n64psp_aabb_inside_clip` test with `n64psp_aabb_inside_clip_affine_sides` bounded by `PspGfxBackendGu_TerrainGuardLimits` (when `PspGfxBackendGu_MeshSideClipSupported` confirms full-frame scissor protection) proved decisive: edge-touching tank tracks and explosions near the Landmaster no longer break batches into software Fast3D clipping. On Titania `3250–3800`, `effects+shots` fell from `2.35 ms` to `0.60 ms` (−74%; `3.55 → 0.84 ms` in the worst 30 intervals), while 4:3 pillarbox captures verified zero non-black pixels outside the viewport.
2. **Read-only table qualification and Macbeth/Titania retained expansion** (`native_asset_compile.py`, `native_assets.json`, `fox_bg.c`):
   - `automatic_retained` now collects `Limb` definitions across all `src/assets/*/*.c` sources (unlocking cross-segment Goras limbs), verifies zero writers on read-only lookup tables (`gObjectInfo`, `sEventActorInfo`, `gTi*DebrisDLs`), recognises `gDPLoadTextureBlock`/`gDPSetTextureImage` reads (removing the local `groundTex` alias in `fox_bg.c`), and falls back to `active_source` on `#if`-split files. Removing `"trial_only": true` from `aMaBoulderCarFullDL` promoted the remaining boulder-car mesh.
   - Total qualified retained leaves grew from 630 to 728 (722 KiB packet budget), unlocking all remaining immutable Macbeth buildings, walls, floors, carts, and boulders plus Titania Desert Crawler, Rasco, and Goras limbs. On Macbeth `540–1100`, `objects` fell from `10.32 ms` to `7.95 ms` (−2.37 ms).
3. **Sticky GU mesh state and Titania horizon row** (`gfx_psp_backend_gu.c`, `gfx_psp_titania.inc.c`, `aquas_layout.py`):
   - Outlining the cold path of `PspGfxBackendGu_BeginMeshDraw` shrank the hot entry from 740 to 504 bytes and fast-paths consecutive retained draws sharing viewport, projection, depth, fog, lighting mode, and cull state directly to `sceGuSetMatrix(GU_MODEL, modelview)`. Preserving reserved relocation gaps in `aquas_layout.py` and `probe_layout.py` kept `math_scalar.o` undisturbed at `0x1d0c`.
   - Folding the final horizon row (`i = 25`) into Titania's single native `DrawTerrainStrip` eliminated the unconditional 17-cell software Fast3D fallback pass, cutting Titania `ground` from `0.91 ms` to `0.67 ms` (−26%).

| Scene and configuration (PSP Go, 16:9 unless noted, Async ME) | Overall swaps/s | Worst 30 intervals swaps/s | Fresh / Replay frontend, ms | Missed deadlines |
| --- | ---: | ---: | ---: | ---: |
| Titania `3250–3800` Tier 2 baseline (GU Accurate) | 59.46 | 53.19 | 11.41 / 10.36 | 7 |
| Titania `3250–3800` Phase 2A+2B (GU Accurate) | **59.90** | **58.10** | **9.17 / 8.25** | **0** |
| Titania `3250–3800` Phase 2A+2B (GU Fast) | **59.90** | **57.91** | **8.29 / 8.00** | **0** |
| Titania `3250–3800` Phase 2A+2B (4:3 GU Accurate) | **58.15** | **46.68** | **13.51 / 12.46** | **31** |
| Macbeth `540–1100` Tier 2 baseline (GU Accurate) | 54.92 | 43.61 | 15.85 / 14.47 | 94 |
| Macbeth `540–1100` Phase 2A+2B (GU Accurate) | **59.18** | **50.96** | **13.81 / 11.68** | **14** |

### Phase 2C Pillar 1: Game-wide retained expansion and zero-tax static GE dispatch

To push every stage below 10 ms in GU Fast at 333 MHz (the foundation for 60 FPS at 222 MHz) while keeping non-compromising gains in GU Accurate, Pillar 1 replaced stage-by-stage manual qualification with game-wide automatic retained coverage and removed redundant per-draw bookkeeping:

1. **All 37 gameplay asset groups qualified automatically** (`native_asset_compile.py`, `native_assets.json`):
   - `automatic_readonly_table_sites` now scans all `src/engine/*.c` and `src/overlays/*/*.c` sources for read-only `Gfx* <name>[] = { ... }` lookup tables in addition to `gObjectInfo`, `sEventActorInfo`, and cross-file `Limb` initialisers, verifying zero writers or address-takers across engine, overlay, and PSP code.
   - Expanding `automatic_groups` from 13 to all 37 gameplay/3D asset groups (`ast_allies`, `ast_andross`, `ast_area_6`, `ast_arwing`, `ast_blue_marine`, `ast_bolse`, `ast_enmy_space`, `ast_fortuna`, `ast_great_fox`, `ast_katina`, `ast_meteo`, `ast_sector_x`, `ast_sector_y`, `ast_sector_z`, `ast_solar`, `ast_star_wolf`, `ast_training`, `ast_ve1_boss`, `ast_venom_1`, `ast_venom_2`, `ast_versus`, `ast_warp_zone`, and planetary backdrops) increased qualified retained leaves from 728 to **1,187**.
2. **Lazy static GE/color vertex pools and 256-entry lookup cache** (`gfx_psp_retained_sources.h`, `gfx_psp_retained_sources.c`, `gfx_psp_retained_mesh.inc.c`):
   - Removed the eager startup preparation loop and its hardcoded 512 KiB `geVertices` ceiling (which previously starved 166 of 728 leaves). `PspGfxRetainedSource_GetGeVertices(slot, opaqueAlpha)` and `PspGfxRetainedSource_GetColorVertices(slot)` now build static GE lit, opaque-alpha, and unlit vertex-colour streams on first draw per active stage, keeping PSP-1000 memory bounded to active-stage geometry.
   - Expanded `sRetainedFindCache` from 64 to 256 entries to prevent cache thrashing on 60-object scenes.
3. **Skip dead deferred vertex-slot capture on standalone draws** (`gfx_psp_retained_mesh.inc.c`):
   - Auditing all 49 `src/assets/*/*.c` files confirmed zero display lists emit triangles before their first `gsSPVertex`, and inline callers in `src/engine/` and `src/overlays/` always load vertices before emitting triangles.
   - `psp_gfx_dl_retained_skip_deferred(depth)` inspects the caller's continuation opcode and skips `psp_gfx_dl_deferred_record(ctx, slot)` unless the caller immediately follows with `G_TRI1`, `G_TRI2`, or `0xB5` (`G_LINE3D`/quad), removing 60+ per-frame matrix/light/mask copies and eliminating `sDeferredPool[16]` overflow software materialisations.

Measured on the PSP Go at 333/166 MHz, 16:9 at 480 × 272 and Async ME audio (all five GU Fast captures plus Titania GU Accurate regression check):

| Scene and mode (PSP Go, 16:9, Async ME) | Swaps/s (Before → After) | Worst 30 swaps/s (Before → After) | Fresh / Replay frontend, ms | Missed deadlines |
| --- | ---: | ---: | ---: | ---: |
| Titania `3250–3800` (GU Fast) | 59.90 → **59.90** | 57.91 → **58.02** | 8.29/8.00 → **7.86 / 7.61** | 0 → **0** |
| Titania `3250–3800` (GU Accurate) | 59.90 → **59.90** | 58.10 → **57.94** | 9.17/8.25 → **8.86 / 8.39** | 0 → **0** |
| Bolse `600–900` (GU Fast) | 58.38 → **59.31** | 44.21 → **53.42** | 8.32/7.53 → **7.91 / 7.45** | 14 → **5** |
| Macbeth `540–1100` (GU Fast) | 59.60 → **59.76** | 53.69 → **54.91** | 12.12/11.51 → **11.08 / 10.69** | 6 → **3** |
| Zoness `520–1080` (GU Fast) | 50.37 → **59.87** | 39.96 → **57.13** | 16.73/15.74 → **12.21 / 11.67** | 178 → **1** |
| Aquas `3740–3891` (GU Fast) | 38.12 → **54.17** | 29.98 → **44.80** | 21.83/19.40 → **13.99 / 12.65** | 165 → **44** |

Across the five-stage sweep, GE wait stayed at 0.05–0.09 ms while the remaining CPU hotspots above the 10 ms GU Fast ceiling isolated cleanly for the next pillars:
- **Pillar 2 (GE-first work removal)**: Native GE animated water/lava strip for Zoness (`ground` is 4.77 ms via three-tile software Fast3D rebatching in `Background_DrawWideZonessWater`) and Solar; HUD Replay Cache + single-draw `GU_SPRITES` radar (`backdrop+HUD` is 1.54–3.07 ms across all stages); and Macbeth/Aquas remaining actor sub-part and boss lighting audit (`objects` 6.51 ms / 7.63 ms).
- **Pillar 3 (Media Engine dual-core parallelism)**: ME audio occupies only ~5.5 ms per 33.3 ms tick (~83% idle). Two architectures fit the PSP without sacrificing Allegrex fallback: (a) overlapping `Sim(N+1)` on Allegrex with `Render(N)` on ME (OOT-PSP pattern, removing 3.1–8.7 ms simulation from the Fresh critical path once static GE vertices minimise VFPU usage) or (b) split-frame `sceGuCallList` where ME builds the retained-object GE sublist concurrently with Allegrex main-list work (accelerating both Fresh and Replay frames), optionally adopting MIST's DMACPLUS-injected ME lifecycle for sleep/XMB resilience.
- **Pillar 4 (VME streaming arithmetic pipelines)**: Per `docs/VME.md` timing (~10 µs program/restore + ~24–80 µs DMA vs ~1.4 µs compute), per-object lighting belongs on the GE (Fast) or scalar/VFPU, whereas contiguous 1,024–4,096 word streaming workloads (bulk texture conversion/swizzling or single-kick frame-wide wave/lighting streams prototyped with `vme2-next-level`) are viable VME targets.

### Phase 2C Pillar 2: Native GE dynamic floor and `GU_CALL` HUD sublist replay

Pillar 2 eliminated the remaining software Fast3D dynamic-floor bottleneck (Zoness ocean and Solar lava) and cut repeated post-world HUD traversal across every stage in both GU Fast and GU Accurate:

1. **Native GE dynamic floor for Zoness water and Solar lava** (`gfx_psp_dynafloor.h`, `gfx_psp_dynafloor.inc.c`, `gfx_psp_backend_gu.c`, `fox_bg.c`, `fox_play.c`):
   - All four animated floor meshes (`aZoWater1DL`, `aZoWater2DL`, `aSoLava1DL`, `aSoLava2DL`) share an exact 16×16 quad topology (`289` vertices, `512` triangles, `1,536` `u16` indices in `memalign(64)` storage) matching `D_ZO_602AC50` / `aSoDynaFloorIndexes`.
   - `Background_PublishDynaFloor` lazily allocates a 64-byte-aligned per-pool `PspDynaFloorPool` only when entering Zoness or Solar (zero static `.bss` growth), packs current wave heights/normals/UVs with hierarchical bounds (`fullTile → rows[16] → groups[16][4]`), and emits `PSP_DYNAFLOOR_BIND`. `psp_dynafloor_render` replays the 8-command texture load prefix (preserving `Lib_Texture_Scroll` dirty tracking), rejects/classifies groups against `PspGfxBackendGu_TerrainGuardLimits`, draws all native cells in one `PspGfxBackendGu_DrawTerrainTriangles` call (respecting `G_CULL_BACK` so Zoness 16:9 mirrored side tiles render cleanly), and software-clips only near-plane cells.
   - `PspDynaFloor_Enabled()` gates independently of Titania's `gGeTerrainMode` debug flag, running in both GU Fast and GU Accurate (`PspSettings_GetConfiguredGeLighting() == PSP_GE_LIGHTING_POWERED`).
   - `Play_UpdateDynaFloor` replaces 289× per-tick `Matrix_RotateZ` + `Matrix_MultVec3fNoTranslate` calls with direct `n64psp_sincosf`.
   - Updating `fox_bg.c` refreshed its 41 `source_sha256` entries in `native_assets.json`, preserving all 1,187 qualified retained leaves.
2. **Native GE `GU_CALL` HUD sublist replay cache** (`gfx_psp_gu_device.c`, `gfx_psp_gu_texture.c`, `gfx_psp_backend_gu.c`, `gfx_psp_dl.c`, `fox_game.c`):
   - `Game_Update` brackets the single-player post-world non-interpolated HUD tail (`gCamCount == 1`) with `PSP_HUD_SUBLIST_BEGIN` / `PSP_HUD_SUBLIST_END`. On Fresh ticks, `PspGfxGuDevice_BeginHudSublist` redirects `gu_list` into a lazily `memalign(64)`'d 96 KiB uncached `GU_CALL` buffer (`sHudSublist`), invalidates cached GU state so the sublist is self-contained, terminates with `0x0B000000` (`RET`), and invokes `sceGuCallList(sHudSublist)`. On Replay frames of the same `(epoch, generation, evictEpoch, widescreen, quality, startPc)`, the entire HUD display-list walk is skipped in favour of a single `sceGuCallList(sHudSublist)` call.
   - Three hardware lessons proved essential:
     - **Eviction vs scrolling invalidation**: `Sim(N+1)` can run `Lib_Texture_Scroll` (`PspGfxGuTexture_InvalidateRgba16`) before `Replay(N)` presents. Because `InvalidateRgba16` retires entries without freeing `entry->data`, keying on `PspGfxGuTexture_GetEvictEpoch()` (incremented only on actual entry release/init/shutdown) preserves Tick N's HUD textures on Replay(N) without false invalidation.
     - **I-cache and leaf-function discipline**: Inlining HUD sublist helpers into `psp_gfx_dl_run_internal` (+636 B) or `PspGfxGuDevice_Submit` (+108 B) caused a 6.3 swaps/s Aquas I-cache regression; marking them `__attribute__((noinline))` restored pinned hot-region starts. Similarly, guarding `sceGuGetMemory` turned a 92 B leaf function into a 144 B stack-frame function; moving overflow detection to the cold OOM path in `psp_gfx_gu_alloc_vertices` and `EndHudSublist` restored the 92 B leaf.
     - **Rejected Step 3 retained-dispatch trial**: Caching per-span texture handles across `InvalidateRgba16` broke scrolling Landmaster treads (`aLandmasterTrackChainTex`), while expanding retained-mesh guard bands to `TerrainGuardLimits` + `primRgb` GE lighting folding regressed `objects` by `+0.39 ms` on Zoness and Macbeth due to dispatch overhead. Both were reverted cleanly.

Measured on the PSP Go at 333/166 MHz, 16:9 at 480 × 272 and Async ME audio on the final unified Pillar 2 binary (`phase2c-p2final2-*` vs Pillar 1 `phase2c-p1-*`):

| Scene and mode (PSP Go, 16:9, Async ME) | Swaps/s (P1 → P2) | Worst 30 swaps/s | Fresh / Replay frontend, ms (P1 → P2) | `ground` / `backdrop+HUD`, ms | Missed deadlines |
| --- | ---: | ---: | ---: | ---: | ---: |
| Zoness `520–1080` (GU Fast) | 59.87 → **59.91** | 57.13 → **58.12** | 12.21/11.67 → **9.41 / 7.48** | **1.09** (−77%) / **1.18** | 1 → **0** |
| Zoness `520–1080` (GU Accurate) | — → **59.91** | — → **58.10** | — → **10.47 / 8.17** | **1.09** / **1.21** | **0** |
| Bolse `600–900` (GU Fast) | 59.31 → 59.13\* | 53.42 → 49.71\* | 7.91/7.45 → **7.71 / 5.24** (−0.19/−2.19 matched) | 1.28 / **1.63** (−1.00) | 5 → 7\* |
| Titania `3250–3800` (GU Fast) | 59.90 → **59.90** | 58.04 → **57.97** | 7.86/7.61 → **8.16 / 6.61** (+0.30/−1.00 matched) | 0.67 / **1.08** (−0.53) | 0 → **0** |
| Titania `3250–3800` (GU Accurate) | 59.90 → **59.90** | 57.94 → **57.98** | 8.86/8.39 → **9.00 / 7.24** (+0.14/−1.14 matched) | 0.66 / **1.10** (−0.53) | 0 → **0** |
| Macbeth `540–1100` (GU Fast) | 59.76 → **59.76** | 54.91 → **54.94** | 11.08/10.69 → **11.58 / 9.97** (+0.50/−0.72 matched) | 0.68 / **1.07** (−0.48) | 3 → **3** |

\*Bolse is unseeded; enemy formations vary between runs (the `p2v` capture on the same code scored 59.66 swaps/s, worst 30 55.50 swaps/s, 2 missed deadlines), while matched Fresh/Replay deltas confirm −0.19 ms Fresh and −2.19 ms Replay. RGB565 captures verified zero non-overlay pixel diffs >1 LSB on Titania Fast/Accurate (6/6) and zero exact non-overlay pixel diffs on Macbeth Fast (8/8), and Zoness Accurate screenshots (`ge-view-540`, `ge-view-1040`) confirmed clean 16:9 waves, mirrored side tiles, and live radio UI.

With Zoness now strictly under 10 ms in GU Fast (`9.41 / 7.48 ms`) and locked to 59.91 swaps/s (`0` missed deadlines) even in GU Accurate, **Pillar 3 (Media Engine dual-core parallelism)** is the highest-leverage next step for driving Macbeth Fresh (`11.58 ms`, `objects 6.78 ms`) and Aquas (`objects ~7.6 ms`) well below 10 ms toward 222 MHz 60 FPS.

### 222/111 MHz GU Fast campaign: HUD spill recovery, Bolse native paths, fast CI8 decode, and graceful Scratchpad revival

Following Pillar 2, the primary engineering objective was promoted to **60 FPS at 222/111 MHz in GU Fast** on the unified build (16:9 at 480 × 272, Async ME audio), with all visually faithful optimisations active in GU Accurate as well.

1. **Streaming spill-to-direct HUD sublist overflow recovery** (`gfx_psp_gu_device.h`, `gfx_psp_gu_device.c`, `gfx_psp_backend_gu.c`, `gfx_psp_dynafloor.inc.c`):
   - Replaced the rewind-based HUD sublist overflow fallback (which risked mutating Fast3D frontend state before rewinding) with streaming spill-to-direct: `PspGfxGuDevice_CheckHudCapacity` checks reserve capacity before every draw/scissor/vertex command (leaving the hot `sceGuGetMemory` leaf untouched in normal frames), and on overflow `PspGfxGuDevice_SpillHudSublist` closes the already-recorded prefix with `0x0B000000` (`RET`), invokes `sceGuCallList` on the prefix, restores `GU_DIRECT` on the main `sGuList`, and continues the remainder of the HUD directly with zero duplicate or dropped commands. Verified pixel-exact under a forced 2,048-word HUD buffer limit on Macbeth and Zoness Accurate.
2. **Native GE Bolse electric arcs, dynamic ground grid, and `aBoBuildingDL` re-qualification** (`fox_bo.c`, `gfx_psp_dynafloor.h`, `gfx_psp_dynafloor.inc.c`, `gfx_psp_dl.c`):
   - Replaced Bolse's per-arc Fast3D display-list walks (`aBoBaseElectricArcDL`) with a single native GE `DrawMeshSpan` (`PSP_BOLSE_ARC_BIND`) and replaced Bolse's 64-tile scrolling ground grid with a 2-pass batched native GE draw (`PSP_BOLSE_GROUND_DRAW`), dispatched from a cold `psp_bolse_noop_dispatch` helper in `G_NOOP` (zero overhead in `G_DL`). Passing `aBoGroundTex1`/`aBoGroundTex2` directly in `if/else` branches to `gDPLoadTileTexture` preserved `aBoBuildingDL` qualification (`1,195` retained leaves).
3. **Inline VFPU bounds classification, 8× guard-band + hardware far-plane admission, lighting serial, and unrolled `GU_MODEL` write** (`gfx_psp_retained_mesh.inc.c`, `gfx_psp_backend_gu.c`, `gfx_psp_dl.c`, `audio_me.c`):
   - Replaced the scalar bounds check in `psp_gfx_dl_retained_dispatch` with a 25-instruction inline VFPU `psp_gfx_dl_retained_classify_bounds`, admitted meshes inside the 8× side guard band and far-plane hardware `GU_CLIP_PLANES` (eliminating `clip-guard-band` fallbacks on `aBoBaseDL`, `aSpaceArwingAllRangeDL`, `aBoFighterDL`, and `aBoPoleDL`), aligned `ctx->modelview`/`projection` for zero-copy reads, added `PspGfxGuMeshLighting.serial` to skip 72-byte `memcmp` calls, inlined the 12-word unrolled `GU_MODEL` command write inside `PspGfxBackendGu_BeginMeshDraw`, and added a 64-iteration register idle backoff in `meLibOnProcess()` to trim 111 MHz DDR poll contention.
4. **Macbeth animated train wheels (`D_MA_60239D0`), `INVALIDATE_RGBA16` Replay dedup, fast CI8-5551 decode, and `CI8` `mutableRetired`** (`fox_ma.c`, `gfx_psp_gu_texture.c`, `gfx_psp_dynafloor.inc.c`, `native_asset_compile.py`, `native_assets.json`):
   - Qualified `D_MA_60239D0` via `native_asset_compile.py`, replaced `Macbeth_Texture_RotateZ`'s per-pixel 3D matrix transform with direct 2D `sin/cos` rotation, deduplicated `PSP_GFX_OP_PORT_INVALIDATE_RGBA16` across `Fresh(N)`/`Replay(N)` using `sInvDoneEpoch`/`sInvDoneGen` stamped at the end of `PspGfxDl_Run` (fixing late-`Fresh` `sHudSublist` invalidation on Macbeth Replay, −2.00 ms Replay), added a `noinline` LUT + 8×8 swizzle-tile CI8-5551 decoder (`psp_gfx_gu_texture_decode_ci8_5551`), and enabled `mutableRetired` in-place EDRAM refresh for 32×32 `CI8` textures (`actor` −1.22 ms Fresh, zero scene pixel diffs).
5. **Graceful, size-agnostic 12-slot Scratchpad revival promoted to default** (`scratchpad_code.py`, `gfx_psp_scratchpad.c`, `gfx_psp_scratchpad_dispatch.S`, `scratchpad.mk`, `Makefile`):
   - Removed all hardcoded function byte sizes, compiler clone suffixes, callsite counts, and `198`-pin assertions from `scratchpad_code.py`: candidates are matched by base name in priority order, checked for relocation/branch/jump-table safety, and greedily packed into the 16 KiB on-chip scratchpad (`0x00010000`, 64-byte aligned, with head/tail sentinels), gracefully leaving any candidate in RAM if it changes shape or exceeds the 16 KiB budget.
   - Replaced the full per-frame uncached scratchpad scan in `gfx_psp_scratchpad.c` with a 4-word head/tail sentinel check (full copy + readback + I-cache invalidate only on first frame or post-sleep repair). All 12/12 hottest GU/DL functions (`retained_dispatch`, `retained_draw`, `handle_mtx`, `retained_lighting_mode`, `retained_material`, `prepare_colored_draw_with_model`, `BeginMeshDraw`, `DrawMeshSpan`, `resolve_effective_material_state`, `prepare_texture`, `prepare_alpha_blend`, `set_matrices`) pack into `14,852` code bytes (`15,360 / 16,384` total bytes in production), cutting 111 MHz DDR fetch stalls and L1 I-cache conflicts by `0.5–1.8 ms` Fresh and `0.5–2.6 ms` Replay across all four target stages. Promoted to default when pinned layout is active and removed the `SCRATCHPAD` Makefile flag.
6. **Rejected trials worth recording**:
   - *Per-mesh ME CPU lighting (Stage 3.1)*: at 222/111 MHz, synchronous per-mesh ME handoffs increased DDR bus contention and regressed frame time relative to Allegrex VFPU + hardware GE lighting.
   - *Per-mesh `GU_CALL` sublist capture/replay (Attack C)*: while `Replay(N)` improved by `−0.70 ms` on Bolse, per-mesh `GU_CALL` sublist switching added `+1.27 to +2.90 ms` on `Fresh(N)` (and Macbeth's mid-frame `INVALIDATE_RGBA16` invalidated the cache before `fast_replay_end`). Because `Fresh(N)` is the binding 222 MHz constraint, per-mesh sublist capture was reverted.

Measured on the PSP Go at **222/111 MHz, 16:9 at 480 × 272, GU Fast, Async ME audio** (`p3-base-222-*` / `fast222-base-titania` → final `fast222-sp-*`):

| Stage and window (PSP Go, 222/111 MHz, 16:9 GU Fast, Async ME) | Swaps/s (Base → Final) | Worst 30 swaps/s (Base → Final) | Fresh / Replay frontend, ms (Base → Final) | Matched Fresh / Replay delta | Missed deadlines |
| --- | ---: | ---: | ---: | ---: | ---: |
| Macbeth `540–1100` (`K25206784`) | 38.77 → **49.70** (+10.93) | 29.76 → **35.26** | 20.32/17.26 → **16.73 / 12.63** | **−3.59 / −4.79 ms** | 394 → **191** |
| Zoness `520–1080` (`Z16777216`) | 47.07 → **54.50** (+7.43) | 36.03 → **42.34** | 16.12/12.98 → **13.88 / 10.55** | **−2.25 / −2.75 ms** | 239 → **100** |
| Bolse `600–900` (`B16777728`) | 53.66 → **56.54** (+2.88) | 25.16 → **33.27** | 13.37/8.57 → **11.03 / 6.16** | **−2.60 / −2.58 ms** | 59 → **32** |
| Titania `3250–3800` (`D16818688`) | 55.34 → **58.28** (+2.94) | 39.36 → **43.10** | 13.68/11.21 → **12.64 / 8.68** | **−1.04 / −2.78 ms** | 82 → **28** |


### Native effects and presentation at 222 MHz

The [physical PSP census and comparisons](native-effects-presentation.md)
separate recording, traversal and GU submissions. Keep adjacent effect
batches intact while instrumenting them. A marker per callback can turn
a single sprite draw into many and move deferred draws into the next
scope. Record logical command credits separately from emitted commands
and actual list bytes.

* Retained geometry can still be expensive to visit. In Aquas two
  anglerfish produced 24 retained visits, 22 culls and only two draws
  per Fresh. Cost the skeleton, matrices, lighting and material setup
  before adding more retained assets. Keep presentation bounds valid
  for interpolated poses and preserve callback side effects.
* For Macbeth ordinary debris, consecutive instances share material
  setup and only need the scaled transform. Preserve the matrix
  identity and order and restore state at every run boundary. The
  guarded GU implementation saved about 0.17 ms of effects traversal
  in each phase over the full fixture. Hot actor timing changed more
  than that across diagnostic layouts. Use both same-image controls
  and a separate release check.
* Compare HUD command contents and referenced matrix values across
  simulation ticks. Macbeth's HUD changed on eight of 559 adjacent
  tasks, while the entire post-world tail changed 222 times. A
  texture hit still pays for command traversal and material selection.
  The same-task Replay cache already skips almost all of that work.
  Cross-task reuse needs independent checks for mutable inputs,
  inherited state, texture lifetime and scene transitions.
* Flatten known skeletons only after checking the child and sibling
  links against the generic traversal. On Aquas, four lit Sculpin
  limbs precede four decals in reverse order. Removing overwritten
  setup and light commands preserved all eight draw matrices and
  saved 1.36 ms Fresh and 0.90 ms Replay on matched capture samples.
  Check the final light and death callbacks as well as visible poses.

### Native HUD and radar

The [native HUD campaign](native-hud.md) tested compact game-task
records for stable gauges, radar background and radio glyphs. A
record can preserve rectangle coverage and ordering while removing
the texture command stream. The radio atlas can amortise material
setup across a glyph run when the producer supplies positions and
glyph IDs. Keep reveal, animation, visibility and gauge updates in
the game task. Check the final texture tile and viewport state as well
as the visible pixels.

The 222/111 MHz Macbeth trial reduced matched Fresh traversal by
0.183 ms and start to Fresh readiness by 0.197 ms. Distinct selections
rose from 57.04 to 57.31/s and missed presentation deadlines went
from 55 to 49. The worst 30-selection window was slower. These are
same-binary figures with the existing Replay sublist and Async ME
audio. The matched Macbeth framebuffers in Fast widescreen and
Accurate 4:3 were identical below the overlay.

The targeted Macbeth run cut radio glyph traversal from 0.723 to
0.112 ms and logical commands from about 262 to 32 per Fresh.
The unified GU build uses the existing atlas through the native
glyph path in single-view gameplay. The original glyph renderer
also supplies the per-character fallback. The stable rectangle
trial removed commands while leaving texture finds and GU draws
unchanged. Bolse improved from 58.44 to 58.64 selections/s with the
rectangle trial, including its radar background. Dynamic radar
contacts and the gold ring meshes retain the original rendering.

The production [persistent gauges](native-hud.md#persistent-gauges)
remove the material work as well. They keep sprites in a shared atlas and
rebuild vertices only when a HUD value changes. Matched Fresh
traversal fell by 1.2 to 1.5 ms on Macbeth, Zoness and Aquas, against
about 0.18 ms for the rectangle records. Compact records still paid for
texture lookup, material setup and matrices, so remove those before
shrinking the command stream further. Record a counter for the trial
path in every capture, since two inactive arms also match perfectly.

The separate integrated-glyph pair at 222/111 MHz improved Macbeth
from 57.21 to 57.58 distinct selections/s and reduced missed deadlines
from 51 to 44. Matched Fresh traversal fell by 0.402 ms. Replay rose
by 0.284 ms, including 0.225 ms in objects. The measured result
supports removing the Fresh glyph work while retaining the existing
same-task Replay path.

### Locked 60 FPS campaign at 222 MHz

These changes came from the search for the frames that still missed at
222/111 MHz in GU Fast widescreen. The
[replay runs](replay-runs.md) note holds the largest one and the results.

- **Keep a matrix record together.** Interpolation kept its fields in
  separate arrays, so each matrix touched several cache lines. One 16-byte
  record for each matrix, plus skipping the match check on later
  presentations of the same tick, made recording cheaper.
- **Check a candidate list before a full scan.** Each shot tested every
  scenery, sprite, actor and effect slot. Lists of live targets are rebuilt
  only when an object is created or the tick changes. Sector Y simulation
  fell from 9.3 to 5.6 ms in its introduction.
- **Let the GE tint.** Meshes coloured by the primitive colour were lit on
  the CPU. Scaling the GE lights by that colour gives the same product and
  keeps the mesh static. Sector Y Fresh traversal fell from 21.4 to 17.5 ms.
  The CPU path had also lit these meshes with a stale matrix on GU. PSPGL
  matches the new, brighter picture.
- **Use the VFPU for aligned matrix helpers.** Copy, rotate, translate and
  scale take the VFPU path when the matrix is aligned to 16 bytes. The
  matrix stacks now are.
- **Watch for library square roots.** The toolchain `sqrtf` did not compile
  to the FPU instruction. [sqrtf.c](../src/psp/sqrtf.c) does.
- **Put the train atlas in VRAM.** The gain held in both run orders on
  Macbeth.
- **Share IA8 palettes, keep CI4/CI8 unpacked.** Shared 256×32-bit IA8 CLUTs
  (`GU_PSM_T8`) halved EDRAM and cut Prologue `-2.38 ms` and Solar lava max
  `-4.4 ms`. Per-texture CI4/CI8 CLUTs regressed every tested scene (`+0.29` to
  `+1.53 ms`) due to CLUT RAM thrashing between draws.
- **Pack static vertices to 16-bit (`GU_VERTEX_16BIT | GU_TEXTURE_16BIT`).**
  N64 positions and UVs are 16-bit already, so scaling the model matrix upper
  3×3 by 32768 via f24 exponent addition (`+15`) is lossless in Accurate and
  Fast, cuts vertex size 29–50%, and saved `-1.23 ms` on Macbeth and `-1.98 ms`
  on Solar (combined with EDRAM `GU_PSM_4444` fire/smoke and chain texgen).
- **Do not auto-skin arbitrary chains at runtime.** The PSP GE transforms every
  vertex by all N bone matrices even for zero weights, and per-group atlases
  duplicate textures in EDRAM. Hand-authored skinning wins because it bypasses
  `Animation_DrawSkeleton`, `gMasterDisp`, and `dl_tidy` altogether.
- **Match ME offloads to compute-heavy, fire-and-forget work.** Async ME
  `PspDisplayList_Tidy` ran cleanly alongside ME Audio+VME and GE Replay
  (`me_error=0`, `starvations=0`), but streaming 16–32 KiB for ~0.35 ms of
  integer work lost `+0.06–0.29 ms` overall because invalidating Allegrex's
  D-cache made `Fresh` cold and ME DDR traffic contended with GE Replay on the
  111 MHz bus. Reserve ME/VME for high compute-per-byte work whose output is not
  immediately re-read by Allegrex (such as audio mixing/resampling/envelopes).
- **Allow depth-less blended meshes on the GE retained path and record static
  UI caches as GU sublists.** `SETUPDL_62` (`G_RM_CLD_SURF`, no `Z_CMP`/`Z_UPD`)
  was previously rejected by `psp_gfx_dl_retained_depth_allowed`, pushing up to
  7 course-history mini-planet spheres and cloud spheres back onto CPU F3D on
  both Fresh and Replay (~32 FPS late-campaign World Map). Admitting
  `!(otherModeL & Z_CMP)` (pending CPU batches already drain first), backing
  `HistoryHudCache` with a double-buffered `GU_CALL` sublist validated against
  its own texture handles (immune to Venom's 4-frame cloud mottle bumping the
  global eviction epoch), and layer-batching the course-bar icons brought a
  6-mission World Map from 36.6 ms / 284 missed (~32 FPS) to 33.3 ms / 0 missed
  (locked 60 FPS) while freeing ~464 KiB of `.bss`.

Find the heaviest seconds first. A level can average 19 ms and still miss
on a few ticks, and those ticks rarely share a cause.
