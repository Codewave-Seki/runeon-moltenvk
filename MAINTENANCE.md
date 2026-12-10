# Maintenance Policy

This repository carries a patch series on a pinned MoltenVK commit. What may enter a patch set is in `CLAUDE.md` §4.

## Review records

| Record | Scope | First patch set |
|---|---|---|
| [BASE-MAIN-5189F8DE-20261106](docs/upstream-reviews.md#base-main-5189f8de-20261106) | New base on upstream `main` `5189f8de`, and the first community fixes | `1.4.2-patched.1` |
| [LINEAR-TILING-FALLBACK-20261110](docs/upstream-reviews.md#linear-tiling-fallback-20261110) | KhronosGroup/MoltenVK pull 2825: linear-tiled 3D, mipmapped and array images created with optimal tiling | `1.4.2-patched.2` |
| [PIPELINE-CACHE-STORED-COMPILE-FAILURE-20261110](docs/upstream-reviews.md#pipeline-cache-stored-compile-failure-20261110) | Runeon fix: a stored shader library that fails to compile no longer fails `vkCreatePipelineCache` | `1.4.2-patched.2` |
| [PIPELINE-INTERFACE-AND-CACHE-20261129](docs/upstream-reviews.md#pipeline-interface-and-cache-20261129) | Pipelines that Metal rejects for a stage interface, null pipelines, and LZ4 for retained MSL | `1.4.2-patched.3` |
| [PIPELINE-CACHE-COMPILE-ON-FIRST-USE-20261129](docs/upstream-reviews.md#pipeline-cache-compile-on-first-use-20261129) | Runeon fix: shader libraries read from pipeline cache data compile when a pipeline first uses them | `1.4.2-patched.4` |
| [PIPELINE-CACHE-IDENTITY-20261130](docs/upstream-reviews.md#pipeline-cache-identity-20261130) | Runeon fix: a fixed cache-compatibility identifier in `pipelineCacheUUID` instead of the Git revision | `1.4.2-patched.5` |
| [PIPELINE-CACHE-PARALLEL-FIRST-USE-20261130](docs/upstream-reviews.md#pipeline-cache-parallel-first-use-20261130) | Runeon fix: shader libraries read from pipeline cache data compile outside the cache lock, so different ones compile at the same time | `1.4.2-patched.6` |
| [PIPELINE-INTERFACE-PARITY-20261210](docs/upstream-reviews.md#pipeline-interface-parity-20261210) | Undescribed vertex attributes read a vertex buffer as in the source fork, when a launcher turns it on; more fragment output and vertex output types repaired; skipped null-pipeline commands logged | `1.4.2-patched.8` |

## Gates for entering a patch set

- For a fix from a fork, record the source URL and full commit SHAs, and keep the original author.
- Apply with `git am` and no conflict; describe any adaptation in the commit message.
- Build for `x86_64` and `arm64` with `scripts/build.sh`.
- Run a before-and-after probe for every behaviour a small program can observe. `tests/run.sh <dylib>` holds the probes for `0110`, `0112` to `0114` and `0202` to `0210`; extend it rather than starting another one. Say plainly what only a game or only reading the code can show.

## Environment switches

Each is read once per process, and each restores the base behaviour of its patch.

| Variable | Default | Scope | Patch |
|---|---|---|---|
| `MVK_PERF_TESS_REFLECTED_SIZES` | `1` | `0`: tessellation scratch buffers keep the device-maximum sizes | `0102` |
| `MVK_PERF_KEEP_COMPUTE_ENCODER` | `1` | `0`: every barrier takes the fence path and ends the encoder; also disables `0104` | `0103`, `0104` |
| `MVK_PERF_CONCURRENT_DISPATCH` | `1` | `0`: `vkCmdDispatch` encoders stay serial. Concurrency also needs Metal argument buffers and a residency set | `0105` |
| `MVK_PERF_OPTIMIZE_PRECISE_MATH` | `1` | `0`: fragment and compute stages keep `optnone` helpers, for shaders converted afterwards; MSL already in a pipeline cache stays as stored | `0106` |
| `MVK_PERF_ICOUNT_MAX_DRAWS` | `256` | Initial cap on Metal draws per indirect-count command with a `maxDrawCount` above 1024. `0`, a negative value or an unparsable one disables the cap and its counter. Each raise logs one MoltenVK warning | `0107` |
| `MVK_PERF_HOIST_INDIRECT_COUNT` | `1` | `0`: every indirect-count draw converts in place, restarting the render pass | `0108` |
| `MVK_CONFIG_LINEAR_TILING_FALLBACK` | `1` | `0`: `vkCreateImage` fails with `VK_ERROR_FEATURE_NOT_PRESENT` for a linear-tiled 3D, mipmapped or array image. Upstream proposes this name with default `0`; the default is the downstream change | `0109` |
| `MVK_FIX_MISSING_VERTEX_ATTRIBUTES` | `1` | `0`: a pipeline fails to compile if the vertex shader reads an attribute that it does not describe, whatever `MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER` says | `0110`, `0113` |
| `MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER` | `0` | `1`: such an attribute reads the first 4 bytes of each vertex of a vertex buffer that has a described attribute of at least 4 bytes at offset 0, instead of the zeros of `0110` | `0113` |
| `MVK_FIX_COLOR_ATTACHMENT_TYPES` | `1` | `0`: a pipeline fails to compile if a fragment output does not match the type of its color attachment | `0204`, `0209` |
| `MVK_FIX_MISSING_VERTEX_OUTPUTS` | `1` | `0`: a pipeline fails to compile if the fragment shader reads an input that the vertex shader does not write, or writes as float against an integer | `0112`, `0114` |
| `MVK_CONFIG_SHADER_COMPRESSION_ALGORITHM` | `3` | `0`: retained MSL is not compressed, as in the base. The name and the other values are upstream's; the default is the downstream change | `0202` |

Documented exceptions to one switch per behaviour change:

- `0101` has no switch: to isolate the change, build without the patch.
- The draw clamp in `0102` has no switch: it acts only where the base writes past its buffers.
- `0201` has no switch: it acts only where the base fails `vkCreatePipelineCache`. In `1.4.2-patched.4`, `0205` removes its change, because `readData()` no longer compiles.
- `0203` has no switch: it acts only where the base crashes.
- `0205` has no switch: to isolate the change, build without the patch.
- `0206` has no switch: to isolate the change, build without the patch.
- `0207` has no switch: to isolate the change, build without the patch.
- `0210` has no switch: it only logs, at most once for each of six commands.

Documented exceptions to changes on by default (`CLAUDE.md` §4):

- `0113` is off by default: the public forks that read a vertex buffer for undescribed attributes ship it for Detroit: Become Human only, or behind a setting of that game, so a launcher turns it on only for a program it has decided needs it. Off, every pipeline is as with `1.4.2-patched.6`. The maintainer approved this exception on 2026-12-10.

Documented exceptions to a local reproduction (`CLAUDE.md` §4):

- `0113` was adopted without a local reproduction of the picture defect that it is meant to avoid. The maintainer approved this on 2026-12-10; the reasons are in [the review record](docs/upstream-reviews.md#pipeline-interface-parity-20261210).

## Patch notes

- Pipeline cache: up to `1.4.2-patched.4`, MoltenVK derives the first word of `pipelineCacheUUID` from the first 8 hexadecimal digits of the Git `HEAD` of the build tree, so no two patch sets share a cache. From `1.4.2-patched.5`, `0206` puts a fixed identifier there; see [Pipeline cache identity](#pipeline-cache-identity).
- Prefilled command buffers: with `MVK_CONFIG_PREFILL_METAL_COMMAND_BUFFERS` set, a command buffer keeps the cap of its encode for that one submission. MoltenVK clears the prefilled buffer on submit, and later submissions encode again with the current cap.
- One-shot commands: `0107` can lose draws of a one-shot command with `maxDrawCount` above 1024 permanently. See the review record.
- Immediate encoding: following commands are not recorded yet when dynamic rendering begins, so `0108` has no effect and draws convert in place.
- A second device: `0107` keeps one process-wide counter bound to the first device with a capped command. Other devices get no cap.
- Linear images created with optimal tiling: host access to such an image under `0109` does not follow the linear layout; see [the review record](docs/upstream-reviews.md#linear-tiling-fallback-20261110).
- Pipeline compile errors: `0112` and `0204`, with `0114` and `0209`, act after a failed compile, which stays in the log and is followed by a warning that the pipeline is compiled again.

## Pipeline cache identity

`0206` sets the first word of `pipelineCacheUUID` to the constant `kMVKPipelineCacheCompatibilityID`. MoltenVK ignores pipeline cache data whose UUID differs, so the constant decides whether cache data saved by an earlier build is read. The rest of the UUID (OS version, GPU families, Metal features) and the vendor and device checks of the header stay as in the base.

- Keep the identifier for changes to logging, locking, object lifetime or compile timing.
- Change it for any change to serialization, cache keys, MSL generation (SPIRV-Cross output), resource binding, or the interpretation of cached metadata.
- A new upstream base or a dependency bump (SPIRV-Cross and others) changes it by default; keep it only after checking that the written data and the MSL are the same.
- Never derive it from the upstream version string.
- Every new patch records its call in the list below, after reading its diff.
- Every "keep" is checked by hand across builds, because `tests/run.sh` reads only data that the dylib under test wrote: write cache data with the previous patch set's dylib (`probe <dylib> write <file>`), `read` it with the new one, and compare with `cmp` the data that each build writes. Only the identifier may differ. For a change to shader conversion, `probe <dylib> dump <dir>` also writes the data of each probe pipeline in a cache of its own; every file that the previous build writes must be the same bytes from the new one.

The current value, `0x5BA049B7`, is the revision word that `1.4.2-patched.3` wrote, so data saved by that build stays readable. It stands for the `1.4.2-patched.3` series on base `5189f8de`; the `01NN` patches entered with that series and are covered by the value.

- `0201` keep: error handling while cache data is read; nothing written or keyed changes.
- `0202` keep: only the default compression of retained MSL; each entry records its algorithm, and both forms are read.
- `0203` keep: command encoding of a null pipeline; no cache data is involved.
- `0204` keep: a corrected fragment shader is a new module with its own key and MSL, added beside the original entries, which do not change. Reading data saved without `0204` makes the corrected pipeline convert once. It entered with `1.4.2-patched.3`, which the value covers either way.
- `0205` keep: compile timing, the lock, feedback bits and merge copies. The writer is unchanged; cache data written by `1.4.2-patched.3` and `1.4.2-patched.4` for the probe differs only in the identifier.
- `0207` keep: only which lock a stored library and a specialization variant compile under, and an atomic configuration result; nothing written, keyed or converted changes. Cache data written for the probe by `1.4.2-patched.5` and `1.4.2-patched.6` is the same bytes, with and without compression, and `1.4.2-patched.6` reads the data of `1.4.2-patched.5` without a conversion.
- `0113` keep: only the Metal vertex descriptor of a pipeline, which is not in cache data; the shader conversion and its key do not change, with `MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER` set or not, so cache data written with one setting is right for the other.
- `0209` and `0114` keep: they act only on pipelines that Metal rejects, with copies of a shader that are new modules with their own keys, as `0204` and `0112`. A copy that `0204` or `0112` already made is the same code, so the same key. Cache data written for the probe by `1.4.2-patched.6` and `1.4.2-patched.8` is the same bytes, with and without compression; the cache data of every probe pipeline that `1.4.2-patched.6` creates, each in a cache of its own, is the same bytes; `1.4.2-patched.8` reads the data of `1.4.2-patched.6` without a conversion.
- `0210` keep: log messages only.

## Release policy

A patch set's annotated Git tag, named after its ID, is the source of record for builds consumed downstream. There are no binary Releases: `scripts/build.sh` at the tag rebuilds the dylib. The repository never contains a MoltenVK source tree or a built dylib.

Pushing, tagging and publishing are explicit maintainer decisions.
