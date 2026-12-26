# Star Fox 64 PSP

## Project objective & conditions

A full-speed, educational quality native PSP port of Star Fox 64.

Graphics interpretation should remain backend-neutral. Fix N64 graphics semantics in the renderer where possible.
Reusable PSP-optimised N64 functionality belongs in n64psp.

Ignore other regions' assets and source trees (EU, JP) and `tools/`, unless requested.
When writing comments in code, please keep them concise (1 line, 2 lines max), lower case, and without punctuation or jargon.

When a suitable opportunity to commit appears, mention it, and I will do so. Don't push anything yourself; allow me to review. Convert any CRLF to LF.
When a Makefile option has been proven good, promote it to default and bin its Makefile flag to avoid bloat.
include/mods.h is a local debug configuration file. Preserve its current working-tree contents.

You may change the pinned layout if it makes sense to do so.

## Renderer architecture

- `src/psp/gfx/gfx_psp_dl.c` is the shared Fast3D/display-list frontend.
- Native GU (`gfx_psp_backend_gu.c` plus its GU device and texture modules) is the preferred default backend.
- PSPGL remains a supported secondary backend. The standard EBOOT is unified and contains both backends.
- `src/psp/renderer_bridge.c` provides the current public renderer entry points.

## Docs

Refer to `docs/optimisation.md` and https://github.com/themriron2/psp-survival-guide/blob/main/optimisation.md for optimising the code. It contains useful lessons and should be updated if new learnings are discovered. Every optimisation that preserves the intended visual result belongs in Accurate. Fast inherits those optimisations and additionally permits selective visual simplification.

## Research retention

- Keep active experiments and any tooling required by current builds or regression checks in the tree. Before retiring a study, audit its callers and move any shared tooling still in use to the appropriate maintained location.
- Preserve completed research in a Git commit available on GitHub, including the experiment sources, reproduction steps and conclusions. Remove retired experiment directories from the active tree and link to their pinned commit from the maintained docs.
- Keep generated data, captures, measurements and accepted builds in their local artifact directories. Preserve those files when archiving research. Keep ROM-derived data and binaries out of Git.

## Optimisation philosophy

Optimise for the requirements of the game, not fidelity to the original implementation. The N64 and PSP are different architectures and should not be expected to perform equivalent work in the same way.

Following the philosophy of Dreamcast's SH4ZAM library:

- Do not reject a faster implementation solely because its output is not bit-for-bit identical to the code it replaces.
- Judge correctness by the intended result on screen, in audio, in gameplay and in simulation.
- Expect and accept insignificant numerical differences as a normal consequence of hardware-optimised arithmetic.
- Use tolerance rather than demanding exact equality by default.
- Retain exact arithmetic where correctness depends on it. Explain why exactness is required.
- Distinguish harmless numerical differences from intentional quality compromises. The former belong in Accurate as well as Fast.
- Validate boundary conditions and long-running behaviour where errors may accumulate or propagate.

The rules you should follow for any performance and optimisation target are clear:
1. Removing work is better than redistributing it. Always seek first to eliminate work entirely.
2. If the GE can do it, it's probably fastest. Accept small differences for Fast mode.
3. If it can't be removed or moved to the GE, use the Media Engine in parallel with Allegrex for best performance.
4. If it's an arithmetic pipeline on the ME, accelerate it with the VME.
5. If it must be performed on Allegrex, accelerate operations with the VFPU wherever possible.
Follow these rules for the best architectural efficiency.

Physical PSP hardware is the primary optimisation target. Preserve a functional execution path when ME or VME access is unavailable (emulator and PS Vita). Prefer shared processing interfaces with hardware-specific implementations. The fallback shouldn't expect equivalent performance, but the engine must not fundamentally depend on ME/VME availability.

## Validation

- Use 16:9 at 480 × 272 as the primary PSP performance qualification configuration. Use 4:3 for basic regression checks.
- Build only the unified PSP target after changes; it contains all backends and settings. (You may use -j$(nproc) to compile faster)
- Report exact commands run.
- Provide a short PSP hardware test checklist where relevant.

## PSPLink testing

Hardware testing can be done by an agent. With PSPLink running on the PSP, share its Type B device with `usbipd` (bind it once from elevated Windows if it is `Not shared`), then run `scripts/psp/psplink_smoke.sh`. On WSL, install PSPDEV's bundled `50-psplink.rules` once for USB permissions. The script builds an isolated unified PRX, launches it through HostFS, and saves a screenshot and logs under `build/experiments/psplink-smoke/`; it leaves the game running and does not automate gameplay or profiling.

## Useful references

- jnmartin84/sf64-dc - Dreamcast OpenGL-driven port.
- z2442/OOT-psp - Ocarina of Time ported to PSP via PSPGL.
- DaedalusX64/daedalus - Mature VFPU code and native interpretations of N64 code.

## Goals

- 60FPS GU Fast at 222MHz
- Using the obstacles and lessons from this codebase to improve upstream projects, community and research (PSPGL, n64psp, VME)
