# Audio research checkpoint

Base 9f7b2228 on audio-optimisation. Keep the two quiet package manifests
and include/mods.h unchanged. Evidence root is build/experiments/audio-lifecycle.
The frame-pacing captures store raw traces and the launch hashes.

* Recovered unified and legacy object builds, frame tests and host fixtures.
  The checked me-exit/B run used an injected exit after writeback. One
  2112 byte block silenced, 507 CPU jobs and no new empty returns.
* fir-compact/B is invalid. The original reporter shadowed stats and the
  generator lost Count setup. fir-paired/B is preliminary. The checker
  skipped overlapping buffers. The unlaunched corrected PRX f9c1d9ae and
  sources are archived under pre-resume.
* Reviewed mcidclan extension 15884a0f, datapath f9217786 and custom core
  0668e977 against the installed headers and the previous VME2 audit.
  Test a timed unit FIR shadow, then wet staging and descriptor changes.
  Keep live DMA targets reserved and use bounded waits throughout.
* fir-stream/B PRX 2382d6c0 passed 37 unit captures, one synthetic
  signed edge test and 128 overlapping checks. Three-pass FIR 10753 ticks
  vs 8508 scalar. Aquas uses the same binary. Reproduce with census.sh fir
  and agu-trial.txt set to 640 0. Keep scalar authoritative on shadow jobs.
* fir-stream/A completed with two unit captures and one edge check.
  A had 6/1472 unit, 0 half and 165 period 16. B had 401/2293 unit,
  164 half and 0 period 16. Reject the three passes and scalar dispatch.
  fir-results.txt contains paired timings and component costs.
* After writeback HALTED can release storage. FAULT with RUN pins the task
  until process restart. Both direct and late faults passed host regression.
  check_split.py finds seven wrong words including three wrong clipping
  signs for the signed high half model on the original 16 predictor vectors.
* wet-stream/{A,B} bb287b2f staging passed all four lanes. Full two pass
  mean 4049/5563 us vs 4204/5779. Indexed 35 word changes 4055/5546.
  residual adds independent profile, feedback and bounded overlap jobs,
  and unrolls the 35 word patch. No flags in the quiet target.
* residual PRX 31f3236e both scenes valid. Staged wet plus unrolled
  35-word transitions accepted. Clean service A 4439 → 4173 µs and B
  5715 → 5313. All 30976/38016 candidate samples matched and no queue
  errors. A/B breakdown in residual-{A,B}.txt. 748/748 and 903/904
  six-plane masks completed within observed busy windows.
* Host regressions, unified build and legacy objects passed. Quiet
  build/psp/audio-lifecycle/EBOOT.PBP 01002f4e + kcall 3f35bdce
  verified. Compact, scalar and reference manifests unchanged.
* Quiet PRX 4545fb01 booted with helper on HostFS. Two captures in
  hostfs2/release show intro progress. Reset to PSPLink, 5-10 Shared.
  Full-mix and lifecycle evidence in docs/ME.md and docs/VME.md.
  Bounded audio programme closed under recorded limits. Next is the
  GE-first surface gate in docs/optimisation.md. No renderer migration.
