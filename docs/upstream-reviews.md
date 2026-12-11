# Upstream Reviews

Each section records one review: what was taken, what was left out and why. Sections are append-only; a later review supersedes an earlier decision by recording a new one.

<a id="base-main-5189f8de-20261106"></a>
## BASE-MAIN-5189F8DE-20261106

- Base: KhronosGroup/MoltenVK `main` at `5189f8de86ec365860f63bf1da736815cfaea5cd` (`v1.4.2-58-g5189f8de`). No upstream release contains it.
- Patch set: `1.4.2-patched.1`. The ID keeps the last release; the source's version constant says 1.4.3, which upstream has not released.
- Sources reviewed: [nivogli/MoltenVK](https://github.com/nivogli/MoltenVK) branch `enshrouded-v19` at `96793f1de5fd898a8e4ad3b7d7b52f23b8bac483`, 15 commits on this base; [fortmeier/MoltenVK pull 1](https://github.com/fortmeier/MoltenVK/pull/1), `a58d6bcf04ac4a8c1f59652b340411dde760b33a`, for [KhronosGroup/MoltenVK#2588](https://github.com/KhronosGroup/MoltenVK/issues/2588). Public references: KhronosGroup/MoltenVK #2841, #2891, #2892, #2893; [djnunocunhadev/enshrouded-mac-perfmod](https://github.com/djnunocunhadev/enshrouded-mac-perfmod) (Apache-2.0).

### Evidence

Observed on an Apple M3 Max with macOS 27.0.1, under Wine and Rosetta 2 on Apple Silicon. This is not a conformance statement.

| Build | Result with the game Enshrouded |
|---|---|
| Unmodified MoltenVK 1.4.2 | Fails at startup (`drawIndirectCount` false) |
| This base | Starts; about 20 FPS at Medium |
| The nivogli fork, without the present fix | About 35 FPS at High; repeated older frames and row tearing |
| The fork plus the present fix | Those frames and tearing gone, by visual confirmation; no frame rate was measured for this build |

The fork's benefit was measured as a whole, not per commit. The series below differs from those builds. It has since been run with the game on the same machine: at the High preset it entered the world and played about five minutes, with no draw cap raise and no device loss in the logs; the maintainer saw frame rate fall late in that session, and no frame rate figure was recorded for this series. Tessellated draws in that run were not confirmed, and other Vulkan titles have not been tested with it.

Small local checks of this series (a program that creates `VkInstance` and `VkDevice`, draws offscreen and runs compute on the same machine, not committed):

| Check | Fork | This series |
|---|---|---|
| Indirect-count draws, 300 real of `maxDrawCount` 1000, same command buffer submitted twice, drawn columns counted | 256 and 256 (a raised cap never reached it) | 300 and 300 (at or below the threshold, as the base) |
| The same with `maxDrawCount` 2000 | Not recorded | 256 and 300: the first submission loses 44 draws; for a one-shot command they are lost for good |
| The same, indexed, triangle-fan and within-cap variants, hoisting on and off, with Metal API validation | Not compared | Every count correct, no validation errors |
| 2000 order-sensitive dispatches with compute barriers, `MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS=0` | Wrong result | Correct result |
| The same with argument buffers, also with `vkCmdDispatchIndirect` and a `DRAW_INDIRECT` barrier | Correct result | Correct result |
| 3000 iterations of present then destroying the swapchain without waiting (invalid use) | Not run. The base crashes in `MVKSwapchain::beginPresentation` | Completes without a crash, three runs |
| Converted MSL of one small shader per stage, from `MVK_CONFIG_SHADER_DUMP_DIR` | Not compared | `optnone` removed from `spvFMul` in fragment and compute, kept in vertex |
| The draw clamp as a standalone C++ check | Not compared | Holds for the cases tried, including near `UINT32_MAX` |

Not run locally: tessellated draws, so `0102`'s sizing and the clamp inside the kernels, and tessellation-stage precise-math handling, rest on reading the code and on the kernels compiling. Barrier and concurrency timing gains were not measured per patch.

### Taken

| Patch | Author | Source | Behaviour | Modifications |
|---|---|---|---|---|
| `0101` | Dirk Fortmeier | `a58d6bcf04` | Present from the completed-handler | `_swapchain` and `_device` guarded by `_detachmentLock` in `beginPresentation()`, as the handler can outrun an unwaited swapchain destruction; comment corrected for single-queue semaphores; notice comment added; `Docs/Whats_New.md` hunk dropped |
| `0102` | nivogli | `a6289be3`, `bb88c75c` | Tessellation scratch sizes from reflection; indirect draw clamp | Statistics and completion handler dropped; budget variable removed; 64-bit lengths; switch added; simpler reflection interface |
| `0103` | nivogli | `49a7b097`, `2babf427` | Compute-sourced barriers stay in the encoder | One switch; shared predicate; only over dispatch work; a following `vkCmdDispatchIndirect` ends the encoder if the barrier covers indirect arguments (`DRAW_INDIRECT`, `ALL_GRAPHICS` or `ALL_COMMANDS`) |
| `0104` | nivogli | `71bf4b4e` | `TOP_OF_PIPE` and `BOTTOM_OF_PIPE` as no stages | Same scope as the source commit: only the decision in `0103` |
| `0105` | nivogli | `9674c5bd` | Concurrent `vkCmdDispatch` encoders | Only when barriers are honoured: the source made the encoder concurrent regardless, a data race without argument buffers or a residency set |
| `0106` | nivogli | `3bf6ffe6`, from enshrouded-mac-perfmod | Precise-math helpers without `optnone` | Decided from the Vulkan stage in `MVKShaderModule::convert()` instead of matching `\nvertex ` in text, which missed tessellation stages. Fragment and GLCompute only; vertex and tessellation stages keep theirs because their conversion options carry their own stage |
| `0107` | nivogli | `08e692dc`, `5546b028`, `96793f1d`, part of `d496ec14` | Indirect-count draw cap, self-correcting | Applies only above `maxDrawCount` 1024; read at encode time instead of `setContent()`; one count per encode; no statistics; no upper limit; other devices uncapped; raises log a MoltenVK warning |
| `0108` | nivogli | `d9503da3` | Conversion before dynamic rendering | Records the count each conversion was sized for; also stops at `vkCmdWaitEvents` and `vkCmdExecuteCommands` |

### Left out

| Commit | Why |
|---|---|
| `145cbf0a` | Math-mode experiment, off by default in the source; not tested here |
| `a52d9ec5` | Fast transcendental functions, off by default in the source; community reports higher frame rates with fast math, but it was off in the tested build and was not tested here |
| `34f8bc86` | Cap decay. Dead after `96793f1d`: `floorCap` always equals the new cap, so `cap > lowest` never holds |
| `d496ec14`, except the truncation counter | Diagnostic statistics and histograms |
| Statistics of `bb88c75c` | `MVKPerfTess.h`, its buffer, completion handler and log lines |
| Wider part of KhronosGroup/MoltenVK#2891 | Fence path and render pass dependencies: not in the tested build, and keeping them only synchronizes more |

### Known residuals

- `0107`: a one-shot indirect-count command with `maxDrawCount` above 1024 and a real count above the cap loses those draws permanently. A repeated command loses them on each submission until a raised cap covers its real count, then recovers (one submission per doubling in the local check). Commands at or below 1024 behave as the base.
- `0101`: with the single-queue semaphore style the encoded wait is a no-op, so ordering relies on command buffers completing in queue order. That was observed (0 of 40 samples out of order), but no Metal document found guarantees it.
- `0102`: the tess control output stride is not compared with the tess evaluation input size, unlike the vertex to tess control pair, because the render pipeline compiler requests no reflection. They should match, as the evaluation stage is converted from the control stage's outputs; this is unverified.
- `0106`: a compute shader whose output later feeds vertex positions also loses `NoContraction`; the stage cannot show this.
- `0103`: Metal does not state whether `memoryBarrierWithScope:` covers indirect argument reads, so the patch assumes it does not and ends the encoder before such a `vkCmdDispatchIndirect`.

<a id="linear-tiling-fallback-20261110"></a>
## LINEAR-TILING-FALLBACK-20261110

- Base: unchanged, `5189f8de86ec365860f63bf1da736815cfaea5cd`.
- Patch set: `1.4.2-patched.2`, which is `1.4.2-patched.1` plus `0109`.
- Source reviewed: [KhronosGroup/MoltenVK pull 2825](https://github.com/KhronosGroup/MoltenVK/pull/2825) by Gauthier Piarrette, one commit `982334711641ef88726a88dad7f89e774b50d74b`, open and not merged at the time of this review. It is contributed to MoltenVK under Apache-2.0; nothing was taken from other implementations of the same idea.

### Why

For a `VK_IMAGE_TILING_LINEAR` image that is not 2D, or has more than one mip level or array layer, `validateLinear()` fails `vkCreateImage()` with `VK_ERROR_FEATURE_NOT_PRESENT`, because Metal cannot back such a texture with linear memory. The Vulkan specification guarantees linear tiling only for a 2D image with one level and one layer and leaves anything more to `vkGetPhysicalDeviceImageFormatProperties`, so the refusal is legal, but some applications neither query nor handle it. Such an application exceeds the limits that `vkGetPhysicalDeviceImageFormatProperties` reports, which violates a valid usage rule; MoltenVK still reports those limits, so the fallback being on by default does not change anything for a correct application.

### Evidence

Observed on an Apple M3 Max with macOS 27.0.1. This is not a conformance statement.

- Red Dead Redemption 2 under Wine, with `1.4.2-patched.1`: the MoltenVK log shows `vkCreateImage(): If tiling is VK_IMAGE_TILING_LINEAR, imageType must be VK_IMAGE_TYPE_2D` 16 times and `mipLevels must be 1` 3 times, immediately before the game crashes during its initialisation.
- Red Dead Redemption 2 under Wine, with a build of `1.4.2-patched.2`, run on 2026-11-10: the Game Init crash at `RDR2.exe+0x6f74dc4` did not occur. No run with `MVK_CONFIG_LINEAR_TILING_FALLBACK=0` was made, so that the refusals cause the crash remains a hypothesis, now with stronger evidence.
- Third-party, not reproduced here: the pull request reports that the same change on a 1.4.1 base took the game from never drawing a frame to playing its prologue on an Apple M1 Pro.
- A local probe (a program that loads the dylib directly, creates `VkInstance` and `VkDevice`, and creates 16x16 `R8G8B8A8_UNORM` linear images; not committed), for both the `arm64` slice and the `x86_64` slice under Rosetta 2:

| Image | `1.4.2-patched.1` | `1.4.2-patched.2` | `1.4.2-patched.2`, switch `0` |
|---|---|---|---|
| 2D, 1 level, 1 layer (control) | `VK_SUCCESS` | `VK_SUCCESS` | `VK_SUCCESS` |
| 3D, depth 4 | `VK_ERROR_FEATURE_NOT_PRESENT` | `VK_SUCCESS` | `VK_ERROR_FEATURE_NOT_PRESENT` |
| 2D, 2 levels | `VK_ERROR_FEATURE_NOT_PRESENT` | `VK_SUCCESS` | `VK_ERROR_FEATURE_NOT_PRESENT` |
| 2D, 2 layers | `VK_ERROR_FEATURE_NOT_PRESENT` | `VK_SUCCESS` | `VK_ERROR_FEATURE_NOT_PRESENT` |

With the fallback, one warning was logged for the first such image and none for the others.

Not run locally: binding memory to such an image, host writes or reads through a mapping, and sampling it. Whether the game draws correctly with the fallback is not known.

### Taken

| Patch | Author | Source | Behaviour | Modifications |
|---|---|---|---|---|
| `0109` | Gauthier Piarrette | `98233471` | Linear-tiled 3D, mipmapped and array images are created with optimal tiling, with one warning | `MVK_CONFIG_LINEAR_TILING_FALLBACK` defaults to `1` instead of `0`, marked as a downstream change; `Docs/Whats_New.md` hunk dropped. The appended `MVKConfiguration` member raises the internal padding count from 4 to 8, as in the source; the `static_assert` on the size of `MVKConfiguration` holds for both architectures |

### Known residuals

- `0109`, from reading the code, not from a probe: for dedicated memory, MoltenVK copies between the mapping and the texture at flush and unmap. Other host-visible memory is backed by an `MTLHeap` on Apple GPUs, so the texture overlaps the mapped bytes, and host writes in linear layout give wrong pixels but stay in bounds.
- `0109`: `vkGetImageSubresourceLayout` describes the optimal layout, not the linear one the application asked for. An application that computes offsets itself instead of asking may read or write the wrong bytes.

<a id="pipeline-cache-stored-compile-failure-20261110"></a>
## PIPELINE-CACHE-STORED-COMPILE-FAILURE-20261110

- Base: unchanged, `5189f8de86ec365860f63bf1da736815cfaea5cd`.
- Patch set: `1.4.2-patched.2`, which also gains `0201`.
- Source: none. `0201` is a Runeon fix written for this series. No upstream issue or pull request covers it, and upstream `main` has not changed this code since the base; it is not proposed upstream.

### Why

`MVKPipelineCache::readData()` compiles every stored shader library while `vkCreatePipelineCache()` runs. A Metal compile failure is reported on the owner of the library, which is the pipeline cache, so one stored entry that fails to compile makes `vkCreatePipelineCache()` destroy the cache and return `VK_ERROR_INITIALIZATION_FAILED` with `VK_NULL_HANDLE`. Such an entry is stored whenever a pipeline's shader failed to compile in the run that saved the cache, because the library is cached even though its compile failed. An application that does not check the result and passes the null handle to `vkGetPipelineCacheData()` crashes in `MVKPipelineCache::writeData()`.

### Evidence

Observed on an Apple M3 Max with macOS 27.0.1. This is not a conformance statement.

- Red Dead Redemption 2 under Wine, with `1.4.2-patched.2` before `0201`: the first start ran and saved a 72,773,057-byte pipeline cache; the log has one `Shader library compile failed` for MSL that writes `gl_CullDistance`, which its output struct does not declare. The second start, with that cache present, exited after 73 seconds with `fault in system call ... MVKPipelineCache::writeData` followed by winevulkan's assertion on `vkGetPipelineCacheData`. With the cache files moved away, the game started again.
- The saved data begins with MoltenVK's own header: vendor `0x106b`, device `0x1b000209` and a `pipelineCacheUUID` equal to that of the build that wrote it.
- A local probe (a program that loads the dylib directly, creates `VkInstance` and `VkDevice`, calls `vkCreatePipelineCache()` with the saved data, then `vkGetPipelineCacheData()` for the size and for the data without checking the first result; not committed, and the game data is not in this repository), for both the `arm64` slice and the `x86_64` slice under Rosetta 2. For the build with `0201`, a copy of the data had its UUID rewritten to the new build's, because the UUID follows the patched `HEAD`:

| Build | Data | `vkCreatePipelineCache` | `vkGetPipelineCacheData` |
|---|---|---|---|
| Before `0201` | Saved data, UUID matches | `VK_ERROR_INITIALIZATION_FAILED`, `VK_NULL_HANDLE`; the same compile error logged once | `SIGSEGV` reading address `0x98` in `MVKPipelineCache::writeData` |
| With `0201` | Saved data, UUID rewritten to match | `VK_SUCCESS`; the same compile error logged once | `VK_SUCCESS`, 72,773,057 bytes |
| With `0201` | Saved data, UUID of the older build | `VK_SUCCESS`, data ignored | `VK_SUCCESS`, 36 bytes (header and end marker) |

The written data has the input's size but not its byte order, because the cache iterates an unordered map.

- Red Dead Redemption 2 under Wine, with a build of `1.4.2-patched.2` including `0201`, run on 2026-11-10: the second start, with the game's saved pipeline cache present, no longer crashed in `MVKPipelineCache::writeData`.

### Taken

| Patch | Author | Source | Behaviour | Modifications |
|---|---|---|---|---|
| `0201` | WIndFate | Runeon | After each stored entry is added, the configuration result of the cache is cleared, so a compile failure of that entry is logged but does not fail `vkCreatePipelineCache()`. A read error after the entry still fails it | Not applicable |

### Known residuals

- `0201`: the failed entry stays in the cache, is written out again, and is compiled again on every load. A pipeline that uses it fails as it did when it was saved.
- The SPIR-V to MSL conversion that writes an undeclared `gl_CullDistance` is a separate defect and is not fixed here.
- Every stored entry is still compiled while `vkCreatePipelineCache()` runs; with this cache the whole probe took 224 seconds on each slice, almost all of it in that call.

<a id="pipeline-interface-and-cache-20261129"></a>
## PIPELINE-INTERFACE-AND-CACHE-20261129

- Base: unchanged, `5189f8de86ec365860f63bf1da736815cfaea5cd`.
- Patch set: `1.4.2-patched.3`, which keeps every patch of `1.4.2-patched.2`.
- Source of `0110` and `0112`: [DiAvisoo/MoltenVK-Detroit](https://github.com/DiAvisoo/MoltenVK-Detroit) commits `d131e1c6`, `779b99c8`, `de6b6e40` and `653c1d81`, by squidbus and alexdremov, and [KhronosGroup/SPIRV-Cross pull 2639](https://github.com/KhronosGroup/SPIRV-Cross/pull/2639), open at the time of the review. `0202` to `0204` are Runeon changes.

### Why

Detroit: Become Human creates pipelines that Metal rejects, and the log of a local run names missing vertex attributes as the reason for 182 of them; the source reports the other two. The source repairs them in the conversion of every shader, which changes the shaders of pipelines that already compile and needs a modified SPIRV-Cross. Here nothing changes for a pipeline that Metal accepts.

### Evidence

Observed on an Apple M3 Max with macOS 27.0.1. Every Vulkan probe ran on the `arm64` slice and, under Rosetta 2, the `x86_64` slice, with the same results. "Base" is `1.4.2-patched.2`. The Vulkan probe is `tests/probe.cpp`, run by `tests/run.sh`. This is not a conformance statement.

Metal alone, with `newRenderPipelineStateWithDescriptor`:

- An attribute that is missing from the vertex descriptor fails if the function's `MTLVertexAttribute` is active, also if a function constant activates it, and succeeds if it is not active. Float, signed and unsigned attributes each need a format of their own kind.
- A fragment output of another kind than the attachment format (float, signed or unsigned) fails, also with an empty write mask. A pipeline without that attachment format, or a fragment function without that output, succeeds.
- A fragment input that the vertex function does not write, or writes with another kind or vector length, fails if the fragment function uses it, and succeeds if it does not.

Through Vulkan, drawing a full-screen triangle to a 64 by 64 attachment and reading it back:

| Case | Base | `1.4.2-patched.3` |
|---|---|---|
| Vertex shader reads a float4 attribute that is not described, with another attribute described | `VK_ERROR_INITIALIZATION_FAILED` | Created; the value reads as zero in every pixel |
| The same with uint4 and int4 attributes, and with no vertex input state | `VK_ERROR_INITIALIZATION_FAILED` | Created; zero in every pixel |
| Such a pipeline and a valid one drawn in turn, with all four draw commands | Not possible | Correct pixels |
| Float output to `R32`, `R32G32` and `R32G32B32A32` attachments of type `UINT` or `SINT`, uint and int output to `SFLOAT`, and int and uint output to the other one | `VK_ERROR_INITIALIZATION_FAILED` | Created; the bits of every pixel equal those of the same shader drawn to the format of its own type. The values differ for each pixel and include NaNs and denormals |
| Such an output that is written by component, in a branch, before an early return or a discard, read back, relaxed precision, scalar, or shared with a second entry point | `VK_ERROR_INITIALIZATION_FAILED` | Created; equal bits |
| Such an output beside a valid one and beside another of these, in the first of two subpasses, with a sample mask output, with write mask 0 and one component, and in a tessellation pipeline | `VK_ERROR_INITIALIZATION_FAILED` | Created; equal bits |
| Float output to `R32_UINT` with 4 samples | `VK_ERROR_INITIALIZATION_FAILED` | Created and drawn; the samples were not read |
| Uint output to `R32_SFLOAT` with blending, and with 4 samples and a resolve | `VK_ERROR_INITIALIZATION_FAILED` | Created; the bits equal those of the same bits as a float output |
| A float and a uint output at one location, components 0 and 1, to `R32G32_SFLOAT` and `R32G32_SINT` | `VK_ERROR_INITIALIZATION_FAILED` | Created; equal bits |
| A float output to `R32_UINT` beside one to `R8G8B8A8_UINT` | `VK_ERROR_INITIALIZATION_FAILED` | The same, after one more compile |
| Dual-source outputs, and an output that is an array, has an initializer or is written with `OpCopyMemory`, to `R32_UINT` | `VK_ERROR_INITIALIZATION_FAILED` | The same, without another compile |
| Float output to `R8G8B8A8_UINT` | `VK_ERROR_INITIALIZATION_FAILED` | The same |
| Fragment shader reads a float4, a uint2 and a float with `Component` 2 that the vertex shader does not write | `VK_ERROR_INITIALIZATION_FAILED` | Created; zero in every pixel |
| Fragment shader reads a location with another type than the vertex shader writes | `VK_ERROR_INITIALIZATION_FAILED` | The same |
| The three causes in one pipeline | `VK_ERROR_INITIALIZATION_FAILED` | Created; expected pixels |
| Each switch set to 0 | | `VK_ERROR_INITIALIZATION_FAILED` again |
| A null pipeline bound and used by four draw commands and two dispatch commands, alone, before and after a valid pipeline | `SIGSEGV` while recording | No crash; the draws of the valid pipeline are correct |

- With `MTL_DEBUG_LAYER=1`, and with `MTL_SHADER_VALIDATION=1` as well, every case above runs without an assertion. An earlier draft of `0204` changed the format of the attachment in the pipeline descriptor instead of the type of the output, and asserted when the pipeline was set, because the texture keeps its format; the probe ends there with that draft.
- `0204`: `spirv-val` of the pinned SPIRV-Tools, built for Vulkan 1.1 and 1.3, accepts every corrected shader, and for 1.2 and 1.3 also with the shaders declared as SPIR-V 1.5.
- Pipelines that already compile, with a probe that is not committed: 40 pipelines were created with compression off. The pipeline cache data of the base and of the patched build have the same size (36,988 bytes) and differ only in the 4 bytes of the `pipelineCacheUUID` that follow the build, on both slices, so every MSL shader is byte-identical. When the three repairs use the same modules and the same cache first, every shader of the valid pipelines is in the data unchanged beside the corrected ones, and the pipelines that use the original modules draw as before. In a new process that reads the data and must not convert a shader, all of them are created again, with equal bits.
- `0202`: the same 40 pipelines give 36,988 bytes uncompressed and 30,385 (`arm64`) or 30,053 bytes (`x86_64`) with LZ4; these shaders are very small. Both forms are read back by a process with either setting, and the data written again has the size of the input. Memory use and the time that compression takes were not measured.
- `0202`, in one Vulkan game, Detroit: Become Human, with the environment variable set to 3: the pipeline cache of 99,453 pipelines and 31,051 shader libraries was saved as 1,039,057,605 bytes, with 1,733,305,441 bytes of MSL stored as 526,954,185. Without compression the same data is about 2.09 GiB, calculated from these sizes, which is more than macOS accepts in one write (`INT_MAX` bytes). An earlier start without compression left a file of 0 bytes and stayed in the saving phase; with compression saving completed. The size and the result of that failed write were not recorded, so the cause is inferred.
- `0110`, in the log of the start with compression, with a build without the patch: 182 pipelines failed because of a missing vertex attribute, 46 for `in_color(3)` and 136 for `in_vfMsBindPosePosition(12)`.

Not verified: any game with these patches; `0110` and `0112` with tessellation; multiview, input attachment or alpha-to-coverage use of a changed color attachment; a shader of a game changed by `0204`; GPUs other than the one above; a 32-bit program; whether an Apple update keeps the error texts. If they change, `0112` and `0204` stop acting and the pipelines fail as in the base.

### Taken

| Patch | Author | Source | Behaviour | Modifications |
|---|---|---|---|---|
| `0110` | squidbus | `d131e1c6`, part of `779b99c8` | Active vertex attributes that are not described read zeros that are bound for each draw | Reimplemented on the reflection of the compiled function; the source changes the conversion of every vertex shader, uses one format for every type, and reads an existing vertex buffer or an unbound slot |
| `0112` | alexdremov | `de6b6e40`, `653c1d81` | After this compile error, a copy of the vertex shader with zero outputs at the missing locations is used, once | Reimplemented on the SPIR-V of the vertex shader; the source changes the interface formats of every stage and needs SPIRV-Cross pull 2639 |
| `0202` | WIndFate | Runeon | Retained MSL is compressed with LZ4 by default | Not applicable |
| `0203` | WIndFate | Runeon | Draws and dispatches of a null pipeline are skipped | Not applicable |
| `0204` | WIndFate | Runeon | After this compile error, a copy of the fragment shader whose outputs have the type of their 32-bit attachment and keep their bits is used, once | Not applicable |

### Left out

- The fragment output part of `779b99c8` (alexdremov): `0204` treats the same failure, and the idea that the pipeline should still be created comes from there. The source changes the attachment format of the pipeline, which Metal does not allow for a texture that keeps its format. Nothing of it is left in `0204`, which is therefore a Runeon patch.
- A Metal shader cache directory per Wine program: evaluated, and left out because it takes effect only if Vulkan is loaded before the process first uses Metal, which a program that shows a window first does not do.
- SPIRV-Cross pull 2639: `0112` does not need it.
- `75b2e473` (pipeline cache saving), the shader library export, and the swapchain changes of the source: other behaviours, not reviewed for this patch set.
- The `vkCmdDraw` draw index change in `779b99c8`: not part of these behaviours.

### Known residuals

- `0110`: if the buffer slot is taken by a descriptor, the pipeline fails as before. The vertex stage of a tessellation pipeline is a compute kernel and is not covered.
- `0204`: only attachments with 32-bit components, and scalar or vector outputs that are loaded, stored or accessed by component; not dual-source blending or a build with `MVK_EXCLUDE_SPIRV_TOOLS`. A pipeline with one conflict that is left fails after one more compile.
- `0112`: a location that the vertex shader writes with another type still fails; so do 16-bit inputs and tessellation pipelines. As with `0204`, the failed compile is repeated on every start, before the corrected one.

<a id="pipeline-cache-compile-on-first-use-20261129"></a>
## PIPELINE-CACHE-COMPILE-ON-FIRST-USE-20261129

- Base: unchanged, `5189f8de86ec365860f63bf1da736815cfaea5cd`.
- Patch set: `1.4.2-patched.4`, which keeps every patch of `1.4.2-patched.3` and adds `0205`.
- Source: none. `0205` is a Runeon fix written for this series; it is not proposed upstream.

### Why

`MVKPipelineCache::readData()` adds every stored shader library with the constructor that decompresses its MSL and compiles it with Metal at once, so `vkCreatePipelineCache()` compiles the whole cache before it returns. [PIPELINE-CACHE-STORED-COMPILE-FAILURE-20261110](#pipeline-cache-stored-compile-failure-20261110) already recorded 224 seconds in that call for a 72 MB cache. Detroit: Become Human passes its saved cache of about 1 GB and 31,051 shader libraries (see [PIPELINE-INTERFACE-AND-CACHE-20261129](#pipeline-interface-and-cache-20261129)) to `vkCreatePipelineCache()` before it opens a window; when Metal's own shader cache does not hold the libraries, the game shows no window for many minutes.

### Evidence

Observed on an Apple M3 Max with macOS 27.0.1, with `tests/run.sh` on the `arm64` slice and, under Rosetta 2, the `x86_64` slice, with the same results. Each probe process uses an empty Metal shader cache directory of its own (`MTLSetShaderCachePath`), and counts MSL compiles and SPIR-V conversions with MoltenVK's performance statistics. The cache data is the probe's own, written by `write`, with 13 shader libraries. This is not a conformance statement.

| Check | `1.4.2-patched.3` | `1.4.2-patched.4` |
|---|---|---|
| MSL compiles in `vkCreatePipelineCache()` | 13 | 0 |
| First pipeline from the cache with `FAIL_ON_PIPELINE_COMPILE_REQUIRED` | Created | `VK_PIPELINE_COMPILE_REQUIRED`, no compile, creation feedback 0 for the pipeline and both stages. A draft of `0205` gave the vertex stage the cache hit bit alone (`0x2`), which the specification does not allow without the valid bit |
| Creation feedback of the first pipeline without the flag, and of the next one with it | Valid and cache hit for both stages | The same |
| First pipeline from the cache without that flag | Created, no compile | Created; 2 compiles, no conversion, the same pixels as without a cache |
| 8 threads that create one pipeline at once from a new cache read from the same data | No compile | All created; 2 compiles in total |
| A stored library whose MSL is broken | Compiled and failed in `vkCreatePipelineCache()`; its pipeline fails | Its pipeline fails and compiles it; a second attempt fails without a compile; another pipeline of the cache is created and draws correctly |
| A cache read and never used, then destroyed with its device, with `MallocPreScribble=1` | No crash | No crash. A draft of `0205` left the MTLLibrary pointer of a pending library uninitialized and crashed in its destructor on the `x86_64` slice; on `arm64` the scribble pattern is a tagged Objective-C pointer, which release ignores, so the check cannot catch it there |
| Data written by a cache that was read and not used, and by an empty cache that such a cache was merged into | Same size as the input | Same size; a new process creates every pipeline of the probe from either without a conversion, with the same pixels |

- A cache whose stored libraries are compiled, merged into an empty one: in `1.4.2-patched.4` the copies are pending, and the first pipeline from the merged cache compiles them once, without a conversion; in the base the copies share the compiled libraries.
- The `pipelineCacheUUID` follows the patched `HEAD`, so `1.4.2-patched.4` ignores cache data written by `1.4.2-patched.3`. After an upgrade the first start still begins with an empty cache; the shorter `vkCreatePipelineCache()` shows from the second start, with data that this build wrote.

Not verified: the game with this patch, and the time it saves there; pipelines with macro specialization from a stored library.

### Taken

| Patch | Author | Source | Behaviour | Modifications |
|---|---|---|---|---|
| `0205` | WIndFate | Runeon | A shader library read from cache data is compiled when a pipeline first finds it, under the cache lock, once. A failed compile is not repeated. `FAIL_ON_PIPELINE_COMPILE_REQUIRED` returns `VK_PIPELINE_COMPILE_REQUIRED` for a library that is not compiled yet. The cache hit feedback bit is set only for a library that was found, and a stage without a function, or whose tessellation stage fails, reports no feedback bits; the base reported a cache hit alone for a stage whose library was not found or failed. A copy made by `vkMergePipelineCaches()` takes only the compressed MSL and the conversion results, and compiles on first use; it no longer shares the specialization variants of the source, which both libraries deleted. The clearing of the configuration result that `0201` added to `readData()` is removed, since nothing compiles there any more | Not applicable |

### Known residuals

- `0205`: the compile holds the lock of the pipeline cache, as the conversion and compile of a new library already do, so other pipelines that use the cache wait for it.
- `0205`: a pipeline that compiles a pending library reports a cache hit for its stage, because no conversion was needed.
- `0205`: a merged copy of a library that is already compiled is compiled again once in the destination cache.
- `0201` is superseded by `0205` for `readData()`, which no longer compiles; its change there is removed. A failed library stays in the cache, is written out again, and is compiled once in each process that uses it.

<a id="pipeline-cache-identity-20261130"></a>
## PIPELINE-CACHE-IDENTITY-20261130

- Base: unchanged, `5189f8de86ec365860f63bf1da736815cfaea5cd`.
- Patch set: `1.4.2-patched.5`, which keeps every patch of `1.4.2-patched.4` and adds `0206`.
- Source: none. `0206` is a Runeon fix written for this series; it is not proposed upstream.

### Why

`MVKPhysicalDevice::initPipelineCacheUUID()` puts the first 8 hexadecimal digits of the MoltenVK Git revision into the first 4 bytes of `pipelineCacheUUID`, and `MVKPipelineCache::readData()` ignores cache data with another UUID. Each patch set of this series has another `HEAD`, so each update made applications discard their whole pipeline cache: `1.4.2-patched.3` reports `5BA049B7-1B00-0209-0000-000100000000` and `1.4.2-patched.4` `A9E8A851-1B00-0209-0000-000100000000`. Detroit: Become Human saves about 1 GB with some 99,000 pipelines, which take about 20 minutes to build again. In a maintainer experiment, a `1.4.2-patched.4` build with only the first 4 bytes aligned read the game's 1.04 GB cache saved by `1.4.2-patched.3` with no shader compile; that run is not repeated here.

### Evidence

Observed on an Apple M3 Max with macOS 27.0, with `tests/run.sh` on the `arm64` slice and, under Rosetta 2, the `x86_64` slice. The cache data is the probe's own, written by `write`. This is not a conformance statement.

| Check | `1.4.2-patched.3` | `1.4.2-patched.4` | `1.4.2-patched.5` |
|---|---|---|---|
| `pipelineCacheUUID` | `5BA049B7-1B00-0209-0000-000100000000` | `A9E8A851-1B00-0209-0000-000100000000` | `5BA049B7-1B00-0209-0000-000100000000`, with build `HEAD` `4bcf7db5` |
| Probe cache data written | 10,756 bytes | The same bytes except the 4 of the identifier | The same bytes as `1.4.2-patched.3` |
| Data written by `1.4.2-patched.3`, read | Read | Ignored: the pipelines convert their shaders | Read: every pipeline of the probe is created without a conversion and draws the same pixels as its reference pipeline |
| Data with the first word `A9E8A851`, or another OS and GPU word | Ignored | The first word is accepted, the other ignored | Both ignored: the cache writes 36 bytes, the size of an empty one |

`identity` in `tests/run.sh` checks the value of the first word, the two rejections, and that data which the dylib under test wrote, with the first word of `1.4.2-patched.3`, is read without a conversion. It never reads data written by another build. The rows on data written by `1.4.2-patched.3` and on the written bytes come from a manual cross-build check: `write` with the `1.4.2-patched.3` dylib, `read` with each later one, and `cmp` of the data each build writes. That check is manual and must be repeated for every "keep" of the identifier. Against `1.4.2-patched.4` the automated `identity` fails the first word, the rejection of `A9E8A851`, and the read without conversion. The rejection of another OS and GPU word passes with or without `0206`: it guards the header check, which `0206` does not change.

Not verified: the game with a `1.4.2-patched.5` build; that cache data of other games written by `1.4.2-patched.3` holds nothing that this build reads differently, beyond the review of the diffs listed in [Pipeline cache identity](../MAINTENANCE.md#pipeline-cache-identity).

### Taken

| Patch | Author | Source | Behaviour | Modifications |
|---|---|---|---|---|
| `0206` | WIndFate | Runeon | The first word of `pipelineCacheUUID` is the constant `0x5BA049B7` instead of the Git revision, in the byte order of the base. The rest of the UUID and the header checks are unchanged | Not applicable |

### Known residuals

- `0206`: the identifier changes only by hand. A patch that changes what is written, its keys or the MSL, without changing it, lets an older cache be read with a different meaning; `MAINTENANCE.md` records the call for every patch.

<a id="pipeline-cache-parallel-first-use-20261130"></a>
## PIPELINE-CACHE-PARALLEL-FIRST-USE-20261130

- Base: unchanged, `5189f8de86ec365860f63bf1da736815cfaea5cd`.
- Patch set: `1.4.2-patched.6`, which keeps every patch of `1.4.2-patched.5` and adds `0207`.
- Source: none. `0207` is a Runeon fix written for this series. Its design follows [KhronosGroup/MoltenVK pull 2901](https://github.com/KhronosGroup/MoltenVK/pull/2901), open and not reviewed upstream, from which no code is taken.

### Why

With `0205`, a stored shader library compiles when a pipeline first finds it, inside `MVKShaderLibraryCache::getShaderLibrary()`, while `MVKPipelineCache::getShaderLibrary()` holds the lock of the cache. Detroit: Become Human creates pipelines from about 38 threads with one shared cache. In a maintainer's run with a valid Vulkan cache and an empty Metal shader cache, stack samples showed 28 to 29 of those threads waiting for that lock while one compiled; the game compiled about 4 libraries a second and its screen stayed black for minutes on entering a scene. With Metal's shader cache filled, starts were not affected.

### Evidence

Observed on an Apple M3 Max with macOS 27.0.1, with `tests/run.sh` on the `arm64` slice and, under Rosetta 2, the `x86_64` slice. Each probe process uses an empty Metal shader cache directory of its own. This is not a conformance statement.

`parallel` reads the probe's cache data, which `write` now fills with 48 extra pipelines whose fragment shaders differ only in a constant, and creates those pipelines from 8 threads. MoltenVK's performance statistics give the number of MSL compiles and the sum of their durations; that sum over the time of the whole step is the mean number of compiles at once, which cannot exceed 1 when they run one at a time. A second run in the same Metal shader cache directory took 3 ms of compiles instead of 178, so the first run compiles cold.

| Check | `1.4.2-patched.5` | `1.4.2-patched.6` |
|---|---|---|
| 48 pipelines from stored shaders on 8 threads: compiles, conversions | 49 (48 fragment, 1 shared vertex), none | The same |
| Their compiles at once (`arm64`, then `x86_64`) | 0.97, 0.96: 175 ms of compiles in 180 ms | 3.50, 3.07, and 2.97 to 3.64 over ten more runs: about 260 ms of compiles in 75 to 86 ms |
| Pixels of each of the 48 pipelines against the same pipeline without a cache | Equal | Equal |
| Data written after those compiles | Same size; another cache read from it creates all 48 without a conversion | The same |
| Copies merged from a cache read and not used, created on 8 threads, then every cache destroyed, with `MallocScribble=1` | Each compiles once, no crash | The same |
| A stored library whose MSL is broken, its pipeline created on 8 threads at once from a new cache | Every pipeline fails; the library compiles once | The same |
| A merged copy of a library that is not compiled yet | Compiles once there, no conversion, the same pixels | The same |
| Probe cache data written, with and without LZ4 | Same bytes in both builds (47,359 and 52,524) | |

Against `1.4.2-patched.5`, `tests/run.sh` fails only "their compiles run at the same time", on both slices; every other check passes in both builds.

`macro` uses a fragment shader whose specialization constant sizes an array, which SPIRV-Cross turns into a macro, so each value compiles a variant of the library. It runs with Metal's API and shader validation. From cache data read in the same process, 8 threads that ask for one value compile 3 libraries (vertex, fragment, the variant); 8 threads that ask for two new values compile 2; copies merged into another cache, after the source cache is destroyed, compile 3. Each of the 8 pipelines of every step draws its own value in every pixel, and nothing is converted. A scratch `1.4.2-patched.6` build without the lock of the variant map compiled 10, 8 and 9 to 10 libraries in those steps, in each of 5 runs, so the check fails without it. `1.4.2-patched.5`, which has no lock there, as upstream, compiled 9, 8 and 9 in one run and fails the check too.

A scratch harness, not kept in the repository, linked the MoltenVK objects of each build statically to reach the library compile path: it read the game's 1.04 GB cache (27,788 shader modules, 31,172 libraries; the Vulkan data starts at byte 284 of the game's file) from a read-only clone, took the first 300 libraries in the order of the cache, and had 24 threads ask for each of them twice, in a fixed shuffled order, through `MVKShaderLibraryCache::getShaderLibrary()` under the cache lock and then `MVKShaderLibrary::getMTLFunction()`, as `MVKShaderModule::getMTLFunction()` does, with an empty Metal shader cache. It measured the library compile path, not pipelines of the game.

| `arm64`, 300 libraries, 600 requests | `1.4.2-patched.5` | `1.4.2-patched.6` |
|---|---|---|
| `vkCreatePipelineCache()` | 834 ms | 841 ms |
| 24 threads | 64.5 s, 300 compiles, 1.00 at once | 6.0 s, 300 compiles, 21.5 at once |
| 16 threads | | 6.0 s, 300 compiles, 14.8 at once |
| Libraries compiled, failed, functions not created, configuration result | 300, 0, 0, `VK_SUCCESS` | The same |

A compile takes about 215 ms alone and about 430 ms with 24 at once, so the speed-up is about 11 times, not 24.

In a maintainer's acceptance run of the game with a valid Vulkan cache and an empty Metal shader cache, a build with this patch took about 1 minute of loading and about 1 minute of black screen before the picture, against more than 10 minutes before; a restart reused the Metal shader cache, and a start with a filled one was unchanged.

Not verified: the game beyond that run; a failed compile on many threads in the game.

### Taken

| Patch | Author | Source | Behaviour | Modifications |
|---|---|---|---|---|
| `0207` | WIndFate | Runeon | A stored library compiles in `MVKShaderLibrary::getMTLFunction()`, after the lock of the cache is released, under a lock of the library that a thread takes and then checks the pending flag again, so each library compiles once and different ones compile at the same time. The pending flag is atomic. The macro-specialized variants of a library are found, compiled and added under the same lock of the library, so each compiles once. The configuration result of an object is atomic and set by a compare-exchange from `VK_SUCCESS`, since failed compiles report to the cache from several threads. Everything else of `0205` stays: a failed compile is final, `FAIL_ON_PIPELINE_COMPILE_REQUIRED` gets `VK_PIPELINE_COMPILE_REQUIRED` for a pending library, merge copies are pending, the cache hit bit needs a library, the compile time is in the stage feedback, and the data written is unchanged | Not applicable |

Differences from pull 2901: a library whose compile failed is not retired and converted again, because `0205` keeps a failure final; the copy constructor takes no lock, because `0205` copies only the compressed MSL and the conversion results, which never change once a library is in a cache; a library is compiled before a macro-specialized variant is made from it, as in `0205`. Not taken: [pull 2905](https://github.com/KhronosGroup/MoltenVK/pull/2905), which converts new libraries outside the lock; a library that is not in the cache is still converted and compiled under it. [Pull 2853](https://github.com/KhronosGroup/MoltenVK/pull/2853) (closed) fixes a double delete of the specialization variants by the copy constructor; `0205` already removed that copy, and `operator=` neither copies them nor has a caller. That pull also locks the variant map with a lock of its own; `0207` uses the lock of the library for it.

Lifetime: a library leaves its cache only when the cache is destroyed, since pipelines and merges only add entries, and a merge into a cache is synchronized by the application or, with `VK_PIPELINE_CACHE_CREATE_INTERNALLY_SYNCHRONIZED_MERGE_BIT_KHR`, by the lock of the cache. `vkDestroyPipelineCache()` must not run while a pipeline is created with the cache, so a library outlives a compile that runs without that lock, as it already outlives the rest of `getMTLFunction()`. Writing the cache and merge copies read only data that the compile does not change. Caches created with `VK_PIPELINE_CACHE_CREATE_EXTERNALLY_SYNCHRONIZED_BIT` take no cache lock, as before.

Wrong pictures: reports on pulls 2901 and 2905 describe a blown-out picture in a few runs of one application, cause unknown, once also with neither variant compiling concurrently. In `0207`, a library compiles the same MSL with the same options, which come from its stored conversion results and a new `MTLCompileOptions` for each compile, whichever thread compiles it, and a thread uses the library only after the compile that stored it. The probe compares the pixels of all 48 concurrently compiled pipelines with the same pipelines without a cache on both slices, and the draw probes run with Metal's API and shader validation. That shows no wrong output in those cases; it does not explain or exclude the reports.

### Known residuals

- `0207`: a library that is not in the cache is converted and compiled under the lock of the cache, as upstream does, so pipelines whose shaders are new still wait for each other.
- `0207`: a thread that waits for another thread's compile of the same library adds that wait to its stage feedback duration.
- `0207`: the lock of the variant map closes a race of upstream, where `MVKShaderLibrary::getMTLFunction()` runs without the lock of the cache and two threads that specialize one library at once could both add a variant. `macro` in `tests/run.sh` checks it. A variant compiles under the lock of its library, so other variants of the same library wait for it.

<a id="pipeline-interface-parity-20261210"></a>
## PIPELINE-INTERFACE-PARITY-20261210

- Base: unchanged, `5189f8de86ec365860f63bf1da736815cfaea5cd`.
- Patch set: `1.4.2-patched.8`, which keeps every patch of `1.4.2-patched.6` and adds `0113`, `0209`, `0114` and `0210`. It does not contain `0208`: `1.4.2-patched.7` is not part of this series.
- Sources: [DiAvisoo/MoltenVK-Detroit](https://github.com/DiAvisoo/MoltenVK-Detroit) commits `779b99c8922c5f1775fde6dc92f8f621dcc29587` (vertex input part, for `0113`) and `de6b6e402e4f2dace40acebd521ce821d32bbdb5` (type alignment, for `0114`), by alexdremov, reviewed again with `d131e1c6` and `653c1d81`. [gauthierpiarrette/highball](https://github.com/gauthierpiarrette/highball) `spike/patches/moltenvk-lenient-interfaces.patch` at `6d12171c6edf531c1c62f82f4cdca5e1773bd4ec` carries the same vertex input and color attachment code behind its own switch; no code is taken from it. Hrava 3.1.3 ships a MoltenVK-Detroit library used for Detroit: Become Human only; its [public source archive](https://dl.hrava.com/source/moltenvk-detroit-hrava-3.1.3-source.tar.xz) was checked. `0209` and `0210` are Runeon changes.

### Why

On another Mac, a player of Detroit: Become Human saw characters on the main menu drawn with large dark-blue or inverted skin areas, an offset ghost and colored noise, from time to time; with the MoltenVK-Detroit library the problem did not appear. In a maintainer's main-menu run of `1.4.2-patched.6` on an Apple M3 Max, MoltenVK logged no `Render pipeline compile failed`, so `0204` and `0112` never acted, and logged "It will read zero" from `0110` 324 times: attribute 12 (`in_vfMsBindPosePosition`) 142 times, attribute 13 142 times and attribute 3 (`in_color`) 40 times. The defect was not seen on this machine, and its cause is not established. The one behaviour by which the series differs from the community library in that run is what those attributes read: zeros here, bytes of a vertex buffer there.

### Maintainer decisions

The maintainer approved these on 2026-12-10, as decisions of the maintainer:

1. `0113`: an active vertex attribute that the pipeline does not describe reads what the community library reads, the first 4 bytes of each vertex of a vertex buffer that the pipeline uses, with that buffer's layout, instead of zeros. After an independent review the maintainer chose to make the read safe: only a buffer that has a described attribute of at least 4 bytes at offset 0 is read, else the zeros stay. Reasons: zeros can turn into NaN or infinity in a shader (the normalization of a zero vector, for example), which temporal effects spread; the community values are used by many players of the game; Vulkan leaves the value undefined. This is an exception to the rule of a local reproduction in `CLAUDE.md` §4: the picture defect was not reproduced, and nothing here shows that `0113` removes it. Later the same day the maintainer made `0113` off by default, on only with `MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER=1`, which a launcher sets for a program it has decided needs it: DiAvisoo/MoltenVK-Detroit ships the behaviour in a library for Detroit: Become Human only, Hrava 3.1.3, whose source was checked, ships that library for that game only, and Highball turns it on with a variable of its own for that game. Without the variable no code of `0113` that chooses a buffer runs, so every pipeline is as with `0110` alone. `MVK_FIX_MISSING_VERTEX_ATTRIBUTES=0` still turns off `0110` and `0113` together. This is also an exception to the rule that changes are on by default.
2. `0209`: the repair of `0204` covers 8- and 16-bit integer attachments and integer outputs to float, normalized and half attachments, classified by format type, with the legal approach of `0204`.
3. `0114`: a location that the vertex shader writes with another type than the fragment shader reads (float against an integer, since Metal accepts signed against unsigned) is repaired in the copy of the vertex shader of `0112`, with a bitcast.
4. `0210`: a draw or dispatch skipped for a null pipeline is logged, without one line per draw.

### Evidence

Observed on an Apple M3 Max with macOS 27.0.1. Every Vulkan probe ran on the `arm64` slice and, under Rosetta 2, the `x86_64` slice, with the same results. This is not a conformance statement.

Metal alone, with `newRenderPipelineStateWithDescriptor`, a vertex attribute described with these formats:

- `MTLVertexFormatUChar4` is accepted for `float4`, `half4`, `uint4` and `ushort4` attributes and rejected for `int4` ("cannot be read using MTLAttributeFormatUChar4"); `MTLVertexFormatChar4` is accepted for `int4` and `float4`. So `0113` uses `Char4` for signed attributes, which the source would fail.
- Metal also accepts a vertex buffer layout with a stride of 1 or 2 under a 4-byte attribute, and a vertex buffer index that the function also uses as a `[[buffer]]` argument. It does not guard what the source reads without a vertex buffer: buffer 0 with a constant step, which in MoltenVK's vertex stage is the first descriptor buffer or nothing. `0113` keeps the bound zeros of `0110` there, and wherever no buffer has a described attribute of at least 4 bytes at offset 0.
- A fragment input of `int4` that the vertex function writes as `uint4`, and the reverse, is accepted; a `float4` against either is rejected with "mismatching vertex shader output type(s)". The probe case "uint vertex output to an int input, accepted as it is" checks this through Vulkan with every switch off.

Through Vulkan, with `tests/run.sh`; "Base" is `1.4.2-patched.6`, run with the same probe. These runs were made before `0113` got its variable, when it always read a vertex buffer; the rows of `0113` are what it now does with `MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER=1`:

| Case | Base | `1.4.2-patched.8` |
|---|---|---|
| Float4 attribute not described, beside one described from a buffer of 0.25 | Zeros | The bytes `00 00 80 3e` of 0.25 as `0, 0, 128, 62`: the same pixels as the same shader with the attribute described as `R8G8B8A8_USCALED` at offset 0 |
| Uint4 and int4 attributes not described | Zeros | The same pixels as with `R8G8B8A8_UINT` and `R8G8B8A8_SINT` |
| Two vertex buffers, binding 1 (Metal index 29, holding 0.75) with a float4 at offset 0 | Zeros | The bytes of 0.75 from binding 1, the buffer with the lowest Metal index |
| The same, but binding 1 has only an `R8G8_UNORM` at offset 0 | Zeros | The bytes of 0.25 from binding 0, whose float4 at offset 0 has 4 bytes |
| Not described, with no vertex input state, with only a 2-byte attribute at offset 0 and stride 16, or with a binding of stride 0 and a 2-byte attribute (Metal stride 2) | Zeros | Zeros |
| Such pipelines and valid ones drawn in turn, with all four draw commands, for the vertex buffer and for the zeros | | Each draw has the pixels of its pipeline |
| Float output to `R8G8B8A8_UINT`, `R8G8B8A8_SINT` and `R16G16_UINT`, int output to `R16G16B16A16_UINT` | `VK_ERROR_INITIALIZATION_FAILED` | Created after one more compile; the bytes equal those of an integer output of the same bits. In the first pixel, whose components are `0x12345`, `0xfffedcba`, `0x5a5b791f` and `0xa5a486e0`, Metal clamps them to the range of the attachment: `ff ff ff ff`, `7f 80 7f 80`, `ff ff ff ff`, and all `ff` |
| Uint output to `R8G8B8A8_UNORM` and `R16G16_SFLOAT`, int output to `R8G8B8A8_SNORM` | `VK_ERROR_INITIALIZATION_FAILED` | Created; the bytes equal those of a float output of the same bits |
| Float outputs to `R32_UINT` and `R8G8B8A8_UINT` in one shader | Fails after one more compile | Created after one more compile |
| Float output to `R32_UINT` beside a float array output to two more `R32_UINT` | Fails after one more compile | The same: at most one retry |
| Fragment shader reads location 0 as `uint4`, which the vertex shader writes as the `float4` 0.5, 0.5, 0.5, 1 | `VK_ERROR_INITIALIZATION_FAILED` | Created after one more compile; the same pixels as a vertex shader that writes the bits of that `float4` as `uint4` |
| The same, and location 10, which the vertex shader does not write | `VK_ERROR_INITIALIZATION_FAILED` | Created after one more compile; the same pixels as a vertex shader that writes those bits and zero |
| Location 0 read as `int4`, written as `uint4` | Created | The same, without another compile |
| The same, and location 10, which the vertex shader does not write | Created after one more compile | The same: `0114` leaves the location, and the cache data is the same bytes as with the base |
| Location 0 read as `uint2`, written as `float4` | `VK_ERROR_INITIALIZATION_FAILED` | The same, without another compile |
| A null pipeline used by four draw commands and two dispatch commands, recorded three times | No warning | 6 warnings, one per command |
| Each switch set to 0 | | `VK_ERROR_INITIALIZATION_FAILED` for every case above that is repaired |

- With `MTL_DEBUG_LAYER=1`, and with `MTL_SHADER_VALIDATION=1` as well, every draw case runs without an assertion or a shader validation fault.
- `tests/run.sh` passes all 984 checks with `1.4.2-patched.8`, on `arm64` and `x86_64`. With `1.4.2-patched.6` the same probe fails 15 checks of each draw run, which are the new behaviours above, and the null-pipeline warning check, and passes every other check. The cases with two vertex buffers and with only a 2-byte attribute at offset 0 would fail with the first draft of `0113`, which read the first buffer with a stride of at least 4 or a dynamic one; that draft was not run against them.
- Pipelines that already compile: cache data written by `write` with the dylib of `1.4.2-patched.6` and of `1.4.2-patched.8` is the same bytes, with LZ4 (47,359 bytes on `arm64`, 47,473 on `x86_64`) and without (52,524), for the probe of `1.4.2-patched.6` and for this one. `dump`, a new probe mode, writes the data of each probe pipeline in a cache of its own: with and without compression, the 106 pipelines that `1.4.2-patched.6` creates give the same bytes with `1.4.2-patched.8`, so every MSL shader of them is the same, among them both pipelines of "uint vertex output to an int input, and a missing one"; `1.4.2-patched.8` creates 10 more, the new cases above. A first draft of `0114` retyped signed against unsigned too, which would have changed the shader of that pipeline, or failed it where the output could not be retyped. `1.4.2-patched.8` `read`s the data written by `1.4.2-patched.6` with no conversion, and writes data of the same size. So the identifier stays `0x5BA049B7`.

Probe changes: with `MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER=1`, the references of "missing vertex attribute", "missing integer vertex attributes", the two-buffer cases and "all three" describe the attributes as the bytes that `0113` reads, which the same shader then reads; without it they are shaders that do not read the attribute, as with `1.4.2-patched.6`, and the alternating check expects both pipelines with a vertex buffer to draw alike. `tests/run.sh` runs the draws without the variable, once with it set to `2`, which must draw as without it, once more with it and Metal shader validation, and the switch-off run with it set, so the switch of `0110` must win; the cases "output f4 to RGBA8_UINT" and "vertex output with another type" are now repaired; "at most one retry" uses an output array as the conflict that is left, since its earlier pair, kept as "two attachments, 32 and 8 bits", is now repaired; the alternating check covers both the vertex buffer and the zeros. The cache modes run without the variable, so their pipelines are those of `1.4.2-patched.6`.

After `0113` got its variable, before any build of it: the new probe passed every `0113` case and the alternating check with the `1.4.2-patched.6` dylib without the variable, and with the earlier `1.4.2-patched.8` dylib, which always read a vertex buffer, with the variable at 1 (`draw` on `arm64`). Neither dylib contains the gate itself. A build of `1.4.2-patched.8` with the gate then passed all 984 checks of `tests/run.sh`, and the cross-build check above gave the same bytes, sizes and file counts on both architectures.

Not verified: any game with these patches; whether `0113` removes the defect reported on the other Mac; that the values the game reads now are the ones the community library gives it there, beyond reading the same code; GPUs other than the one above, and whether they also clamp narrow integer attachments; `0113` with a translated binding (an attribute offset beyond the stride), which the probe does not exercise; `0114` with a location split into components, which it leaves alone and the probe does not exercise; `0209` with blending or multisampling of a narrow integer attachment; `0114` with outputs written by `OpCopyMemory` or in a block, which it leaves to fail.

### Taken

| Patch | Author | Source | Behaviour | Modifications |
|---|---|---|---|---|
| `0113` | alexdremov | `779b99c8` | With `MVK_MISSING_VERTEX_ATTRIBUTES_FROM_BUFFER=1`, off by default, an active vertex attribute that the pipeline does not describe reads the first 4 bytes of each vertex of a vertex buffer, at offset 0, with its layout: `UChar4` for float and unsigned attributes, `Char4` for signed ones. The buffer is the one with the lowest Metal index among those with a described attribute of at least 4 bytes at offset 0, which the application's own draws read for every vertex, so the read stays in bounds with a static or dynamic stride. Bound zeros, as in `0110`, without such a buffer | Applied to the reflection of the compiled function in `MVKGraphicsPipeline::addMissingVertexAttributes()`, as in `0110`, not the conversion; `Char4` for signed attributes; the source takes the first buffer that the pipeline uses whatever it holds, and buffer slot 0 without one; off by default |
| `0209` | WIndFate | Runeon | `matchFragmentOutputTypes()` takes the wanted output type of each color attachment from `MVKPixelFormats::getFormatType()`: float for float, half, unorm and snorm, unsigned or signed for integer formats of every width. Shader outputs stay 32-bit and keep their bits; the attachment format is not changed | Not applicable |
| `0114` | alexdremov | `de6b6e40` | In `addMissingVertexOutputs()`, after the same Metal error, a vertex output at a location where exactly one of it and the fragment input is float, both 32-bit, with the same vector length and no component split, gets that type in the copy of the vertex shader, with bitcasts at its loads and stores, in the same retry as the zero outputs. The changer of `0204` becomes `changeOutputTypes()` for any execution model | Reimplemented on the SPIR-V of the vertex shader; the source changes the interface types of every conversion and needs SPIRV-Cross pull 2639 |
| `0210` | WIndFate | Runeon | `MVKCommandEncoder::logSkippedCommand()` logs one warning the first time each of the six draw and dispatch commands that `0203` skips is skipped in the process, with an atomic flag per command | Not applicable |

Thread safety: `0113` and `0114` work on the descriptor and on copies owned by the pipeline being created, as `0110` and `0112` do. `0209` reads the pixel format tables, which hold every format of a color attachment from device creation, as `addFragmentOutputToPipeline()` already does on many threads. A repaired shader is converted and compiled through the pipeline cache as with `0204` and `0112`, so libraries compiled on first use (`0205`) and outside the cache lock (`0207`) are handled as before.

### Left out

- The buffer choice of `779b99c8` and of the Highball patch: the first buffer whatever it holds, and without one buffer slot 0 with stride 1 and a constant step. `0113` reads only a buffer with a described attribute of at least 4 bytes at offset 0, and zeros otherwise.
- The color attachment part of `779b99c8` and of the Highball patch, which changes the attachment format: left out in [PIPELINE-INTERFACE-AND-CACHE-20261129](#pipeline-interface-and-cache-20261129), and still left out.
- The Highball patch adds undescribed inputs to the conversion of every vertex shader and sets a bit of `pipelineCacheUUID` for its switch. Neither is needed: nothing that is converted or cached changes here.

### Known residuals

- `0113`: with its variable at 1, unlike `0110`, the values are not defined by the series: they are whatever the application's vertex data holds. The variable acts on every pipeline of the process, not on one game's. The vertex stage of a tessellation pipeline is still not covered. Packed 4-byte formats such as `A2B10G10R10` do not count as 4 bytes, so such a pipeline reads zeros.
- `0209`: 16-bit and dual-source outputs, and a build with `MVK_EXCLUDE_SPIRV_TOOLS`, still fail. Metal clamps out-of-range values for narrow integer attachments on this GPU; Vulkan leaves them undefined.
- `0114`: another vector length, 16-bit types, outputs in a block, locations split into components or above location 31, and tessellation pipelines still fail, after one compile.
- `0210`: a null handle names no pipeline; the failed creation is logged when the pipeline is created.
