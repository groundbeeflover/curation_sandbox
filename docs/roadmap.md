# Roadmap

Status: **draft for approval**, 10 November 2026. The product is described in the
[blueprint](product/blueprint.md); decisions are in [`docs/adr/`](adr/). Once the GitHub issues
exist, **the issues are the source of truth for task status**; this page is the high-level
picture, and `/groom` updates its progress section weekly.

## How the work is cut

- **Milestones** are usable increments of the product, each ending in something a curator could
  try, with exit criteria stated as checks.
- **Epics** are feature areas of a handful of tasks; each ends with a screenshot or render.
- **Tasks** are one session, one branch, one pull request: 50 to 400 changed lines of non-test
  code, reviewable in 10 to 20 minutes, each with an automated check that fails before it and
  passes after. They live in [`roadmap/tasks.toml`](roadmap/tasks.toml) and become GitHub
  issues through `scripts/github-bootstrap.py`.
- **Planning horizon:** milestones 1 and 2 are decomposed into tasks now. Later milestones stay
  at epic level; `/groom` decomposes each when the one before it is about 70% done.
- **Walking skeleton first.** Milestone 1 builds every layer thinly (document, geometry, light,
  engine, GPU, app) and proves the whole path; later milestones deepen every part.

## Milestones

| Milestone | Goal | Journeys | Tasks | Target date |
| --- | --- | --- | --- | --- |
| [M1 Walking skeleton](#m1-walking-skeleton) | The app opens, a room is built, one painting hangs at true size under one spotlight in candela, you walk around and read its lux | first steps of J1, J2 | 52 | 11 Dec 2026 |
| [M2 Build and hang](#m2-build-and-hang) | Walls, frames, imports and checklists, hanging with snapping, save, undo and recovery, a 50-work gallery in budget | J1, J3; J5's undo and Save As | 62 | 29 Jan 2027 |
| [M3 Light it right](#m3-light-it-right) | Real fixtures, painting materials and glazing, bounced light, conservation, stills | J2, J4 (stills) | about 32 | 26 Mar 2027 |
| [M4 Curator alpha](#m4-curator-alpha) | The catalogue, installation documents, portable builds; v0.1.0 to curators | J1 to J4 | about 32 | 30 Apr 2027 |
| [M5 Ray-traced tier](#m5-ray-traced-tier) | Ray-traced shadows, reflections and bounced light; the GPU path tracer | all, faster and finer | about 28 | 11 Jun 2027 |
| [M6 Release 1.0](#m6-release-10) | Floor-plan underlay, plinths and benches, daylight, walkthroughs, 300 works, labels, signed installers; v1.0.0 | all | about 40 | 6 Aug 2027 |

## Epic dependencies

```mermaid
graph LR
  subgraph M1
    E1_1[E1.1 Foundations] --> E1_2[E1.2 Light you can measure]
    E1_1 --> E1_3[E1.3 Document to picture]
    E1_2 --> E1_3
    E1_3 --> E1_4[E1.4 First light on the GPU]
    E1_1 --> E1_4
    E1_4 --> E1_5[E1.5 Walk around it]
    E1_3 --> E1_5
  end
  subgraph M2
    E2_1[E2.1 Walls and openings]
    E2_2[E2.2 Frames and mats]
    E2_3[E2.3 Bringing works in]
    E2_4[E2.4 Hanging tools]
    E2_5[E2.5 Projects that last]
    E2_6[E2.6 A full gallery]
  end
  subgraph M3
    E3_1[E3.1 Real fixtures]
    E3_2[E3.2 Materials and glazing]
    E3_3[E3.3 Bounced light]
    E3_4[E3.4 Conservation]
    E3_5[E3.5 Stills]
  end
  subgraph M4
    E4_1[E4.1 Catalogue pipeline]
    E4_2[E4.2 Catalogue in the app]
    E4_3[E4.3 Installation documents]
    E4_4[E4.4 Builds curators can run]
    E4_5[E4.5 Alpha readiness]
  end
  subgraph M5
    E5_1[E5.1 RT shadows]
    E5_2[E5.2 RT reflections]
    E5_3[E5.3 Dynamic bounced light]
    E5_4[E5.4 GPU path tracer]
    E5_5[E5.5 Upscaling]
  end
  subgraph M6
    E6_1[E6.1 Floor-plan underlay]
    E6_2[E6.2 Plinths and benches]
    E6_3[E6.3 Daylight]
    E6_4[E6.4 Walkthroughs]
    E6_5[E6.5 Catalogue 1.0]
    E6_6[E6.6 Labels]
    E6_7[E6.7 Release 1.0]
  end
  E1_5 --> E2_1 & E2_3 & E2_4
  E1_3 --> E2_2 & E2_5
  E1_4 --> E2_6
  E2_2 --> E2_6
  E2_1 --> E2_4
  E2_4 --> E3_1
  E1_2 --> E3_2
  E2_2 --> E3_2
  E2_6 --> E3_3
  E3_2 --> E3_3
  E3_1 --> E3_4
  E2_6 --> E3_4
  E3_2 --> E3_5
  E2_3 --> E4_1
  E4_1 --> E4_2
  E2_6 --> E4_2
  E2_4 --> E4_3
  E3_4 --> E4_3
  E4_2 --> E4_4
  E3_3 --> E4_5
  E4_3 --> E4_5
  E4_4 --> E4_5
  E4_5 --> E5_1
  E5_1 --> E5_2 & E5_3 & E5_4
  E3_2 --> E5_2 & E5_4
  E3_3 --> E5_3
  E2_6 --> E5_5
  E2_1 --> E6_1
  E2_4 --> E6_2
  E5_3 --> E6_3
  E3_5 --> E6_4
  E4_2 --> E6_5
  E4_3 --> E6_6
  E6_1 & E6_2 & E6_3 & E6_4 & E6_5 & E6_6 --> E6_7
  classDef crit stroke:#b60205,stroke-width:3px
  class E1_1,E1_2,E1_3,E1_4,E2_6,E3_3,E4_5,E5_1,E5_3,E6_3,E6_7 crit
```

The **critical path** (red) runs through the light: foundations, the calculation engine, the
GPU tier, the full gallery, bounced light, the alpha, then the ray-traced tier and daylight.
Editor epics run beside it in other lanes.

## M1 Walking skeleton

**Goal.** The app opens, a room is built, one painting hangs at its true size under one
spotlight given in candela, you walk around it and read its lux. Every layer exists thinly, and
the harness that later tasks rely on (module layout, golden images, benchmarks, GPU tests in CI)
is in place.

**Exit criteria**, each delivered by the tasks named:

| # | Check | Delivered by |
| --- | --- | --- |
| 1 | CI passes on Linux (GCC; Clang with sanitizers) and Windows (MSVC) with warnings as errors, the format check and the dependency check | M1-01, M1-02, M1-30 |
| 2 | Adding a source or test file to any module, or an entry to a registry, needs no CMake edit (`cmake_module_glob` and `cmake_registry` tests) | M1-01, M1-34 |
| 3 | Engine accuracy: inverse-square 250 lux, cosine 125 lux and a 15° cone 1167.7 lux, each within 1%; white furnace 100 nits within 1% | M1-15, M1-16 |
| 4 | Engine renders and lux readings are bit-identical with 1 and 8 threads | M1-15, M1-16 |
| 5 | Undo: 1000 random transactions undone serialise byte-identical to the start | M1-09 |
| 6 | Standard tier: illuminance at the painting's centre within 2% of the engine's direct value; zero validation messages on lavapipe and the 780M | M1-19 to M1-23 |
| 7 | Golden images `skeleton-path` (CPU) and `skeleton-standard` (lavapipe in CI, RADV locally) pass; Standard against the engine's direct render, mean FLIP at most 0.08. M1-29 measured 0.072: 0.035 the frame's shadow, which the tier lacks until M2-26 brings it to 0.05; 0.022 one sample per pixel; 0.005 Lambert paintings | M1-18, M1-29 |
| 8 | In the app (UI test): build a room, hang a 73 × 92 cm painting, light it; the lux panel equals `cs-render`'s report within 1% | M1-27 |
| 9 | `empty-room` at 1080p on the 780M: 95th-percentile frame time at most 8 ms, checked by `perf-compare.py` against `bench/budgets.json` and saved as the first baseline | M1-28, M1-33 |
| 10 | The Qt viewport and GPU-CI spikes are decided (ADR 0010, ADR 0011) | M1-03, M1-04 |
| 11 | The app builds on Windows and Linux in CI, and its UI tests run headless on lavapipe | M1-31, M1-51 |
| 12 | Every GPU test runs in CI's Windows job (MSVC debug, lavapipe), none left out but the five presenter tests that need a window, which M2-45 brings; the engine's tests run there too | M1-29, M1-46, M1-48 |

**Owner activity:** after the milestone, a 30-minute call with two or three curators
(blueprint, section 11).

### Tasks

Bold IDs are on the critical path.

| ID | Title | Area | Type | Size | Owner | Blocked by | Touches |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **M1-01** | Module layout with cs_add_module, presets and a vcpkg baseline | build | chore | M | agent | - | `CMakeLists.txt`, `CMakePresets.json`, `cmake/CsModule.cmake`, `cmake/CsOptions.cmake`, `cmake/tests/`, `vcpkg.json`, `vcpkg-configuration.json`, `core/`, `tests/CMakeLists.txt`, `tests/test_image.cpp`, `tests/test_photometry.cpp`, `libs/`, `apps/CMakeLists.txt`, `apps/pt/CMakeLists.txt`, `tools/sanitizers/`, `.github/workflows/ci.yml`, `.gitignore`, `README.md` |
| M1-02 | Dependencies for M1 and M2, licence files and the dependency policy | build | chore | M | agent | M1-01 | `vcpkg.json`, `vcpkg-configuration.json`, `libs/core/CMakeLists.txt`, `libs/engine/CMakeLists.txt`, `libs/gpu/CMakeLists.txt`, `libs/assets/CMakeLists.txt`, `libs/doc/CMakeLists.txt`, `third_party/`, `docs/dependencies.md`, `scripts/check-dependencies.py`, `scripts/tests/test_check_dependencies.py`, `LICENSE`, `NOTICE` |
| M1-03 | Spike: Vulkan tests in CI on lavapipe | gpu | spike | S | agent | - | `docs/adr/0010-gpu-tests-in-ci.md` |
| M1-04 | Spike: Qt Widgets shell around a Vulkan viewport | ui | spike | M | agent | - | `docs/adr/0011-qt-vulkan-viewport.md` |
| M1-05 | Counter-based random numbers and sampling functions | core | feature | S | agent | M1-01 | `libs/core/include/cs/core/random.hpp`, `libs/core/include/cs/core/sampling.hpp`, `libs/core/src/sampling.cpp`, `libs/core/tests/test_random.cpp`, `libs/core/tests/test_sampling.cpp` |
| M1-06 | Colour, exposure and tone mapping | core | feature | M | agent | M1-01 | `libs/core/include/cs/core/colour.hpp`, `libs/core/src/colour.cpp`, `libs/core/include/cs/core/math.hpp`, `libs/core/tests/test_colour.cpp`, `libs/core/tests/test_math.cpp` |
| M1-07 | EXR and PNG files, and image comparison with FLIP | core | feature | M | agent | M1-02 | `libs/core/include/cs/core/image_io.hpp`, `libs/core/src/image_io.cpp`, `libs/core/include/cs/core/image_compare.hpp`, `libs/core/src/image_compare.cpp`, `libs/core/tests/test_image_io.cpp`, `libs/core/tests/test_image_compare.cpp`, `libs/core/tests/data/` |
| **M1-08** | Document store, MVP components and project folders | doc | feature | M | agent | M1-01 | `libs/doc/include/`, `libs/doc/src/`, `libs/doc/tests/` |
| M1-09 | Mutation API, transactions and undo | doc | feature | M | agent | M1-08, M1-32 | `libs/doc/include/cs/doc/document.hpp`, `libs/doc/src/document.cpp`, `libs/doc/include/cs/doc/transaction.hpp`, `libs/doc/src/transaction.cpp`, `libs/doc/include/cs/doc/history.hpp`, `libs/doc/src/history.cpp`, `libs/doc/tests/test_transaction.cpp`, `libs/doc/tests/test_history.cpp`, `libs/doc/include/cs/doc/project_io.hpp`, `libs/doc/src/project_io.cpp` |
| M1-10 | Room, painting and box-frame meshes | geom | feature | M | agent | M1-01 | `libs/geom/include/`, `libs/geom/src/`, `libs/geom/tests/` |
| M1-11 | Luminaires in candela: a generic spotlight | light | feature | S | agent | M1-01 | `libs/light/include/`, `libs/light/src/`, `libs/light/tests/` |
| M1-12 | Lambertian paint layer and the reference BRDF interface | material | feature | S | agent | M1-05 | `libs/material/include/`, `libs/material/src/`, `libs/material/tests/` |
| **M1-13** | Compile a document into a render world | world | feature | M | agent | M1-08, M1-10, M1-11, M1-12, M1-32, M1-35 | `libs/world/include/`, `libs/world/src/`, `libs/world/tests/` |
| M1-14 | Import an image as a linear texture with mipmaps | assets | feature | S | agent | M1-02 | `libs/assets/include/`, `libs/assets/src/`, `libs/assets/tests/` |
| **M1-15** | Embree scene and the lux meter, with analytic accuracy tests | engine | feature | M | agent | M1-13, M1-05, M1-02 | `libs/engine/include/cs/engine/scene.hpp`, `libs/engine/src/scene.cpp`, `libs/engine/include/cs/engine/lux.hpp`, `libs/engine/src/lux.cpp`, `libs/engine/tests/test_scene.cpp`, `libs/engine/tests/test_lux.cpp`, `libs/core/include/cs/core/thread_pool.hpp`, `libs/core/src/thread_pool.cpp`, `libs/core/tests/test_thread_pool.cpp` |
| **M1-16** | Path tracer with next-event estimation and the white furnace test | engine | feature | M | agent | M1-15 | `libs/engine/include/cs/engine/path_tracer.hpp`, `libs/engine/src/path_tracer.cpp`, `libs/engine/tests/test_path_tracer.cpp` |
| **M1-17** | cs-render: headless renders and lux reports; remove pt | engine | feature | M | agent | M1-16, M1-07, M1-06, M1-14 | `apps/cs-render/`, `apps/pt/`, `libs/engine/include/cs/engine/textures.hpp`, `libs/engine/src/textures.cpp`, `libs/engine/tests/test_textures.cpp`, `README.md`, `libs/engine/include/cs/engine/work_lux.hpp`, `libs/engine/src/work_lux.cpp`, `libs/engine/tests/test_work_lux.cpp` |
| **M1-18** | Golden-image test runner | build | test | M | agent | M1-17 | `cmake/CsGolden.cmake`, `apps/cs-render/`, `tests/golden/` |
| M1-19 | Vulkan device bootstrap, headless, with validation as test failure | gpu | feature | M | agent | M1-02, M1-36 | `libs/gpu/include/cs/gpu/device.hpp`, `libs/gpu/src/device.cpp`, `libs/gpu/tests/test_device.cpp`, `libs/gpu/tests/main.cpp`, `.claude/agents/gpu-reviewer.md`, `tools/sanitizers/lsan.supp` |
| M1-20 | Slang shaders at build time and an offscreen triangle | gpu | feature | M | agent | M1-19 | `cmake/CsShaders.cmake`, `libs/gpu/CMakeLists.txt`, `libs/gpu/shaders/`, `libs/gpu/include/cs/gpu/pipeline.hpp`, `libs/gpu/src/pipeline.cpp`, `libs/gpu/include/cs/gpu/offscreen.hpp`, `libs/gpu/src/offscreen.cpp`, `libs/gpu/tests/test_offscreen.cpp` |
| M1-21 | Upload the render world: meshes, materials and textures | gpu | feature | M | agent | M1-20, M1-13, M1-14 | `libs/gpu/include/cs/gpu/scene.hpp`, `libs/gpu/src/scene.cpp`, `libs/gpu/src/upload.cpp`, `libs/gpu/tests/test_scene.cpp` |
| M1-22 | Standard tier: exact direct light from spotlights | gpu | feature | M | agent | M1-21, M1-06, M1-11, M1-15, M1-34 | `libs/gpu/shaders/standard.slang`, `libs/gpu/shaders/modules/lighting.slang`, `libs/gpu/shaders/modules/luminaire.slang`, `libs/gpu/include/cs/gpu/standard_tier.hpp`, `libs/gpu/src/standard_tier.cpp`, `libs/gpu/tests/test_standard_tier.cpp`, `tests/integration/test_standard_vs_engine.cpp`, `tests/integration/gpu_validation.cpp` |
| M1-23 | Swapchain presenter for a window surface | ui | feature | S | agent | M1-20 | `libs/gpu/include/cs/gpu/presenter.hpp`, `libs/gpu/src/presenter.cpp`, `libs/gpu/tests/test_presenter.cpp` |
| M1-24 | Orbit and walk camera controllers | editor | feature | S | agent | M1-13 | `libs/editor/include/cs/editor/camera_controller.hpp`, `libs/editor/src/camera_controller.cpp`, `libs/editor/tests/test_camera_controller.cpp` |
| M1-25 | Commands and tools: new room, add a painting, light it | editor | feature | M | agent | M1-09, M1-10 | `libs/editor/include/cs/editor/commands/`, `libs/editor/src/commands/`, `libs/editor/include/cs/editor/tool.hpp`, `libs/editor/src/tool.cpp`, `libs/editor/tests/test_commands.cpp`, `libs/editor/tests/test_tool.cpp` |
| M1-26 | Application shell with the Vulkan viewport | ui | feature | M | agent | M1-04, M1-22, M1-23, M1-34, M1-44, M1-45 | `libs/ui/`, `apps/curation/`, `cmake/CsQt.cmake` |
| M1-27 | Walking skeleton: build a room, hang a painting, light it, walk | ui | feature | M | agent | M1-26, M1-24, M1-25, M1-15, M1-17, M1-43, M1-47 | `libs/ui/src/features/skeleton_commands.cpp`, `libs/ui/src/features/camera_input.cpp`, `libs/ui/src/features/lux_panel.cpp`, `libs/ui/tests/test_walking_skeleton.cpp`, `libs/editor/include/cs/editor/work_title.hpp`, `libs/editor/src/work_title.cpp`, `libs/editor/tests/test_work_title.cpp`, `libs/editor/include/cs/editor/commands/hanging.hpp`, `libs/editor/src/commands/hanging.cpp`, `libs/editor/tests/test_commands.cpp`, `.claude/agents/ux-reviewer.md`, `docs/product/screens/m1-walking-skeleton.png` |
| M1-28 | cs-bench, the empty-room scene and the first baseline | build | test | M | agent | M1-22, M1-33, M1-44 | `apps/cs-bench/`, `bench/scenes/empty-room/`, `bench/baselines/` |
| **M1-29** | GPU and golden tests on lavapipe in CI | ci | test | S | agent | M1-03, M1-18, M1-22 | `.github/workflows/gpu.yml`, `apps/cs-render/`, `tests/golden/skeleton-standard/` |
| M1-30 | CI: binary caches and the full compiler matrix | build | chore | S | agent | M1-02 | `.github/workflows/ci.yml` |
| **M1-31** | The app in CI on Linux, with UI tests on lavapipe | ci | chore | S | agent | M1-26, M1-29, M1-46, M1-48 | `.github/workflows/gpu.yml` |
| **M1-32** | The skeleton test scene and its test chart | doc | test | S | agent | M1-08 | `tests/scenes/skeleton/`, `tools/test-chart/`, `libs/doc/tests/test_skeleton_scene.cpp` |
| M1-33 | Budgets as data and the benchmark comparison script | build | test | S | agent | - | `bench/budgets.json`, `scripts/perf-compare.py`, `scripts/tests/test_perf_compare.py` |
| M1-34 | Generated registries and the integration-test executable | build | chore | S | agent | M1-01 | `cmake/CsRegistry.cmake`, `cmake/CsIntegration.cmake`, `tests/integration/` |
| M1-35 | Re-exported module dependencies (EXPORTS in cs_add_module) | build | chore | S | agent | M1-01, M1-36 | `cmake/CsModule.cmake`, `cmake/tests/module_glob.cmake`, `cmake/tests/module_glob/`, `libs/world/CMakeLists.txt`, `docs/product/blueprint.md`, `CLAUDE.md` |
| M1-36 | Fix the lavapipe manifest path in CLAUDE.md and /ship | gpu | chore | S | agent | - | `CLAUDE.md`, `.claude/skills/ship/SKILL.md` |
| M1-37 | Per-run temporary folders in the doc tests | doc | bug | S | agent | M1-32 | `libs/doc/tests/test_project_io.cpp`, `libs/doc/tests/test_skeleton_scene.cpp`, `libs/doc/tests/temp_folder.hpp` |
| M1-38 | CI: check installed dependency versions and test the test chart | ci | chore | S | agent | M1-30, M1-32, M1-02 | `.github/workflows/ci.yml` |
| M1-39 | Build Embree and Slang in release only, through overlay triplets | ci | chore | S | agent | M1-38 | `triplets/`, `vcpkg-configuration.json`, `.github/workflows/ci.yml`, `docs/dependencies.md` |
| M1-40 | Private external libraries, and third_party/ from the root | build | chore | S | agent | M1-35, M1-02, M1-41, M1-50 | `cmake/CsModule.cmake`, `cmake/tests/module_glob.cmake`, `cmake/tests/module_glob/`, `CMakeLists.txt`, `third_party/`, `libs/core/CMakeLists.txt`, `libs/assets/CMakeLists.txt`, `libs/ui/CMakeLists.txt`, `docs/product/blueprint.md`, `CLAUDE.md` |
| M1-41 | Link vcpkg's libtiff, not the system's, and check every vcpkg library | build | bug | S | agent | M1-02 | `libs/assets/CMakeLists.txt`, `cmake/CsVcpkgPackages.cmake` |
| M1-42 | Defaulted equality for meshes, materials and spots | world | chore | S | agent | M1-13 | `libs/geom/include/cs/geom/mesh.hpp`, `libs/material/include/cs/material/painting_material.hpp`, `libs/light/include/cs/light/distribution.hpp`, `libs/world/include/cs/world/world.hpp`, `libs/world/src/world.cpp`, `libs/world/tests/test_determinism.cpp` |
| M1-43 | One check for asset file names, in libs/assets | assets | chore | S | agent | M1-17, M1-21, M1-34 | `libs/assets/include/cs/assets/asset_file.hpp`, `libs/assets/src/asset_file.cpp`, `libs/assets/tests/test_asset_file.cpp`, `libs/engine/include/cs/engine/textures.hpp`, `libs/engine/src/textures.cpp`, `libs/engine/tests/test_textures.cpp`, `libs/gpu/include/cs/gpu/scene.hpp`, `libs/gpu/src/scene.cpp`, `libs/gpu/tests/test_scene.cpp`, `tests/integration/test_asset_names.cpp` |
| M1-44 | Colour pipeline in Slang and the tone-mapping pass | core | feature | S | agent | M1-20, M1-06 | `libs/gpu/shaders/modules/colour.slang`, `libs/gpu/shaders/tonemap.slang`, `libs/gpu/shaders/colour_check.slang`, `libs/gpu/include/cs/gpu/tonemap.hpp`, `libs/gpu/src/tonemap.cpp`, `libs/gpu/tests/test_tonemap.cpp` |
| M1-45 | Relative pointer mode for walking: Wayland lock and grab fallback | ui | feature | S | agent | M1-04, M1-01 | `cmake/CsQt.cmake`, `libs/ui/CMakeLists.txt`, `libs/ui/src/viewport/`, `libs/ui/tests/main.cpp`, `libs/ui/tests/test_pointer_lock.cpp` |
| **M1-46** | Fix the engine's crash in an MSVC debug build | engine | bug | S | agent | M1-29, M1-43 | `libs/engine/src/`, `libs/engine/tests/`, `.github/workflows/gpu.yml` |
| M1-47 | Store an image in a project's assets | assets | feature | S | agent | M1-43 | `libs/assets/include/cs/assets/project_assets.hpp`, `libs/assets/src/project_assets.cpp`, `libs/assets/src/sha256.hpp`, `libs/assets/src/sha256.cpp`, `libs/assets/tests/test_project_assets.cpp`, `libs/assets/tests/test_sha256.cpp` |
| **M1-48** | One GPU test harness, and every GPU test in CI's Windows job | gpu | chore | S | agent | M1-46 | `libs/gpu/include/cs/gpu/device.hpp`, `libs/gpu/src/device.cpp`, `libs/gpu/tests/gpu_test.hpp`, `libs/gpu/tests/test_device.cpp`, `tests/integration/test_skeleton_gpu_scene.cpp`, `apps/cs-render/standard.cpp`, `libs/gpu/src/scene.cpp`, `libs/core/tests/test_image_compare.cpp`, `.github/workflows/gpu.yml` |
| M1-49 | PBR Neutral shows an infinite channel as white | core | bug | S | agent | M1-44 | `libs/core/include/cs/core/colour.hpp`, `libs/core/tests/test_colour.cpp`, `libs/gpu/tests/test_tonemap.cpp` |
| M1-50 | Sample paintings to try in the walking skeleton | ui | feature | M | agent | M1-27 | `data/samples/paintings/`, `scripts/fetch-samples.py`, `scripts/tests/test_fetch_samples.py`, `libs/ui/src/features/sample_paintings.cpp`, `libs/ui/tests/test_sample_paintings.cpp`, `libs/ui/tests/data/samples/`, `libs/ui/CMakeLists.txt` |
| **M1-51** | The app in CI on Windows | ci | chore | S | agent | M1-31, M1-39 | `.github/workflows/ci.yml`, `.github/workflows/gpu.yml` |
| M1-52 | Add spot lights the painting hung last by any command | ui | bug | S | agent | M1-50 | `libs/ui/src/features/skeleton_commands.cpp`, `libs/ui/src/features/sample_paintings.cpp`, `libs/ui/src/features/lux_panel.cpp`, `libs/ui/tests/test_walking_skeleton.cpp`, `libs/ui/tests/test_sample_paintings.cpp` |

### Task graph

```mermaid
graph LR
  subgraph E1_1["E1.1 Foundations for parallel, verified work"]
    M1_01["M1-01 Module layout with cs_add_module..."]
    M1_02["M1-02 Dependencies for M1 and M2, lice..."]
    M1_03["M1-03 Spike: Vulkan tests in CI on lav..."]
    M1_18["M1-18 Golden-image test runner"]
    M1_28["M1-28 cs-bench, the empty-room scene a..."]
    M1_30["M1-30 CI: binary caches and the full c..."]
    M1_33["M1-33 Budgets as data and the benchmar..."]
    M1_34["M1-34 Generated registries and the int..."]
    M1_35["M1-35 Re-exported module dependencies ..."]
    M1_36["M1-36 Fix the lavapipe manifest path i..."]
    M1_38["M1-38 CI: check installed dependency v..."]
    M1_39["M1-39 Build Embree and Slang in releas..."]
    M1_40["M1-40 Private external libraries, and ..."]
    M1_41["M1-41 Link vcpkg's libtiff, not the sy..."]
  end
  subgraph E1_2["E1.2 Light you can measure"]
    M1_05["M1-05 Counter-based random numbers and..."]
    M1_06["M1-06 Colour, exposure and tone mapping"]
    M1_07["M1-07 EXR and PNG files, and image com..."]
    M1_11["M1-11 Luminaires in candela: a generic..."]
    M1_12["M1-12 Lambertian paint layer and the r..."]
    M1_15["M1-15 Embree scene and the lux meter, ..."]
    M1_16["M1-16 Path tracer with next-event esti..."]
    M1_49["M1-49 PBR Neutral shows an infinite ch..."]
  end
  subgraph E1_3["E1.3 From document to picture"]
    M1_08["M1-08 Document store, MVP components a..."]
    M1_09["M1-09 Mutation API, transactions and u..."]
    M1_10["M1-10 Room, painting and box-frame mes..."]
    M1_13["M1-13 Compile a document into a render..."]
    M1_14["M1-14 Import an image as a linear text..."]
    M1_17["M1-17 cs-render: headless renders and ..."]
    M1_32["M1-32 The skeleton test scene and its ..."]
    M1_37["M1-37 Per-run temporary folders in the..."]
    M1_42["M1-42 Defaulted equality for meshes, m..."]
    M1_43["M1-43 One check for asset file names, ..."]
    M1_46["M1-46 Fix the engine's crash in an MSV..."]
  end
  subgraph E1_4["E1.4 First light on the GPU"]
    M1_19["M1-19 Vulkan device bootstrap, headles..."]
    M1_20["M1-20 Slang shaders at build time and ..."]
    M1_21["M1-21 Upload the render world: meshes,..."]
    M1_22["M1-22 Standard tier: exact direct ligh..."]
    M1_23["M1-23 Swapchain presenter for a window..."]
    M1_29["M1-29 GPU and golden tests on lavapipe..."]
    M1_44["M1-44 Colour pipeline in Slang and the..."]
    M1_48["M1-48 One GPU test harness, and every ..."]
  end
  subgraph E1_5["E1.5 Walk around it"]
    M1_04["M1-04 Spike: Qt Widgets shell around a..."]
    M1_24["M1-24 Orbit and walk camera controllers"]
    M1_25["M1-25 Commands and tools: new room, ad..."]
    M1_26["M1-26 Application shell with the Vulka..."]
    M1_27["M1-27 Walking skeleton: build a room, ..."]
    M1_31["M1-31 The app in CI on Linux, with UI ..."]
    M1_45["M1-45 Relative pointer mode for walkin..."]
    M1_47["M1-47 Store an image in a project's as..."]
    M1_50["M1-50 Sample paintings to try in the w..."]
    M1_51["M1-51 The app in CI on Windows"]
    M1_52["M1-52 Add spot lights the painting hun..."]
  end
  M1_01 --> M1_02
  M1_01 --> M1_05
  M1_01 --> M1_06
  M1_02 --> M1_07
  M1_01 --> M1_08
  M1_08 --> M1_09
  M1_32 --> M1_09
  M1_01 --> M1_10
  M1_01 --> M1_11
  M1_05 --> M1_12
  M1_08 --> M1_13
  M1_10 --> M1_13
  M1_11 --> M1_13
  M1_12 --> M1_13
  M1_32 --> M1_13
  M1_35 --> M1_13
  M1_02 --> M1_14
  M1_13 --> M1_15
  M1_05 --> M1_15
  M1_02 --> M1_15
  M1_15 --> M1_16
  M1_16 --> M1_17
  M1_07 --> M1_17
  M1_06 --> M1_17
  M1_14 --> M1_17
  M1_17 --> M1_18
  M1_02 --> M1_19
  M1_36 --> M1_19
  M1_19 --> M1_20
  M1_20 --> M1_21
  M1_13 --> M1_21
  M1_14 --> M1_21
  M1_21 --> M1_22
  M1_06 --> M1_22
  M1_11 --> M1_22
  M1_15 --> M1_22
  M1_34 --> M1_22
  M1_20 --> M1_23
  M1_13 --> M1_24
  M1_09 --> M1_25
  M1_10 --> M1_25
  M1_04 --> M1_26
  M1_22 --> M1_26
  M1_23 --> M1_26
  M1_34 --> M1_26
  M1_44 --> M1_26
  M1_45 --> M1_26
  M1_26 --> M1_27
  M1_24 --> M1_27
  M1_25 --> M1_27
  M1_15 --> M1_27
  M1_17 --> M1_27
  M1_43 --> M1_27
  M1_47 --> M1_27
  M1_22 --> M1_28
  M1_33 --> M1_28
  M1_44 --> M1_28
  M1_03 --> M1_29
  M1_18 --> M1_29
  M1_22 --> M1_29
  M1_02 --> M1_30
  M1_26 --> M1_31
  M1_29 --> M1_31
  M1_46 --> M1_31
  M1_48 --> M1_31
  M1_08 --> M1_32
  M1_01 --> M1_34
  M1_01 --> M1_35
  M1_36 --> M1_35
  M1_32 --> M1_37
  M1_30 --> M1_38
  M1_32 --> M1_38
  M1_02 --> M1_38
  M1_38 --> M1_39
  M1_35 --> M1_40
  M1_02 --> M1_40
  M1_41 --> M1_40
  M1_50 --> M1_40
  M1_02 --> M1_41
  M1_13 --> M1_42
  M1_17 --> M1_43
  M1_21 --> M1_43
  M1_34 --> M1_43
  M1_20 --> M1_44
  M1_06 --> M1_44
  M1_04 --> M1_45
  M1_01 --> M1_45
  M1_29 --> M1_46
  M1_43 --> M1_46
  M1_43 --> M1_47
  M1_46 --> M1_48
  M1_44 --> M1_49
  M1_27 --> M1_50
  M1_31 --> M1_51
  M1_39 --> M1_51
  M1_50 --> M1_52
  classDef crit stroke:#b60205,stroke-width:3px
  class M1_01,M1_08,M1_32,M1_13,M1_15,M1_16,M1_17,M1_18,M1_29,M1_46,M1_48,M1_31,M1_51 crit
  linkStyle 4,14,17,20,21,25,58,64,65,87,90,93 stroke:#b60205,stroke-width:3px
```

The critical path is thirteen tasks: the module layout, the document store, the skeleton scene, the
render world, the engine's lux meter and path tracer, `cs-render`, the golden runner, GPU tests in
CI and on Windows (M1-29, M1-46, M1-48), and the app in CI on Linux and on Windows (M1-31, M1-51).
On 30 November all of it up to M1-31 had merged; the chains left are two tasks in the ci lane (M1-39
→ M1-51) and two in the build lane (M1-28, then M1-40). Tests that compare modules (the GPU tier
against the engine) live in `tests/integration/`, so no module depends on another just to test it.

### Lanes in M1

A lane is a group of tasks that touch different files, so they can run in parallel sessions.

| Stage | Opens when | Lanes open (tasks) |
| --- | --- | --- |
| 0 | at once | build (M1-01, M1-33), gpu spike (M1-03), ui spike (M1-04) |
| 1 | M1-01 merged | build (M1-02, M1-34, M1-35), core (M1-05, M1-06), doc (M1-08), geom (M1-10), light (M1-11), gpu (M1-36, once M1-03 frees the lane), editor (M2-10, M2-12 from M2, which need only the layout) |
| 2 | M1-02, M1-05, M1-08, M1-36 merged | core (M1-07), doc (M1-32 → M1-37, M1-09), material (M1-12), assets (M1-14), gpu (M1-19 → M1-20), build (M1-30, M1-33, M1-41 → M1-40), ci (M1-38 → M1-39) |
| 3 | M1-13 merged | engine (M1-15 → M1-17), gpu (M1-21 → M1-22), editor (M1-24, M1-25), world (M1-42), ui (M1-23 → M1-45), core (M1-44), assets (M1-43, once M1-17 and M1-21 merge) |
| 4 | M1-22 merged | ui (M1-26 → M1-27 → M1-50 → M1-52), build (M1-18, M1-28), ci (M1-29 → M1-31; M1-51 once M1-31 and M1-39 merge) |

Three sessions are never short of work after stage 0: from stage 1 on, at least five lanes are
open.

The groom of 16 November 2026 changed three lanes. The workflow tasks (M1-29, M1-31, M1-38,
M1-39) moved from build to a lane of their own, ci, because build held nine of the sixteen M1
tasks not yet started and would have set the milestone's end. M1-23 moved to the ui lane, idle
until M1-26 can start, so that the presenter M1-26 needs is not queued behind M1-22 in the gpu
lane. M1-22 gave its colour pipeline to M1-44 (in the core lane, also idle), and M1-26 its
pointer plumbing to M1-45, so that the two largest tasks between today and the app are smaller.

The groom of 25 November 2026 split M1-31, which had gathered five additions in its comments.
M1-31 now builds the app and runs its UI tests on lavapipe in the gpu workflow's Linux job, and
can start at once; M1-51 builds the app on Windows once M1-39 has changed the triplets, so that
a cold Windows rebuild (one to two hours) holds up only the Windows half. M1-40 gained
`libs/ui/CMakeLists.txt` from its comment and waits for M1-50, which edits it too.

The groom of 30 November 2026 added M1-52, filed by hand from M1-50's UX review: Add spot cannot
light a sample painting hung after Works > Add painting. It stays in M1, because the curator
call after the milestone uses the sample paintings.

## M2 Build and hang

**Goal.** Journey J1 without the catalogue: draw walls with typed lengths and doorways, frame
works in six styles, import images and a whole checklist, hang with centre-line and neighbour
snapping, and keep the work safe with a real project file, undo, autosave and recovery. A
50-work gallery stays within its memory budget.

**Exit criteria:**

| # | Check | Delivered by |
| --- | --- | --- |
| 1 | Journey J1 as an automated test (six walls, a door, a 40-row checklist, 40 works hung and distributed, saved and reopened byte-identical) passes in under 5 s | M2-30 |
| 2 | UI tests for walls, doorways and finishes, import, checklist, hanging, the inspector, lux, and save and recovery pass offscreen in CI | M2-04, M2-34, M2-11, M2-47, M2-13, M2-46, M2-20, M2-35, M2-37, M2-48, M2-25 |
| 3 | For a work 73 cm wide and 92 cm high: the four moulding styles give a 72 × 91 cm sight opening, the floater a 75 × 94 cm opening, the works-on-paper style a 72.2 × 91.2 cm mat window, each within 1 mm, with closed meshes | M2-05, M2-06, M2-07, M2-08 |
| 4 | `.curation` zip and folder round-trip byte-identical; atomic save survives an interrupted write; recovery after a simulated crash equals the last complete change | M2-21, M2-23 |
| 5 | Incremental world and GPU updates equal a full rebuild over random transactions; moving one work touches only its 2 to 4 instances | M2-24, M2-36 |
| 6 | `gallery-50` on lavapipe in CI: GPU memory at most 1.5 GB, and resident memory other than GPU memory at most 2 GB | M2-27, M2-29 |
| 7 | Lux on all 50 works refreshed in at most 1 s at 2% standard error on the reference CPU | M2-28 |
| 8 | Standard-tier shadows: lux on the skeleton work within 5% of the engine's direct lux | M2-26 |
| 9 | Fuzz targets for images, checklists and project files run 60 s without findings | M2-09, M2-12, M2-21 |
| 10 | `gallery-50` frame time on the 780M at 1080p is measured and recorded against the 16.7 ms budget (enforced from M4) | M2-29 |
| 11 | Free walls, doorways, finishes and placeholder works appear in every renderer; the walk camera passes through a doorway | M2-31, M2-14 |

**Owner activities:** hands-on curator sessions with J1 after the milestone; test builds on
friends' machines (an RTX 40-series PC and an Intel integrated laptop) to record their
`gallery-50` numbers.

### Tasks

| ID | Title | Area | Type | Size | Owner | Blocked by | Touches |
| --- | --- | --- | --- | --- | --- | --- | --- |
| M2-01 | Walls with thickness, joined corners and openings | geom | feature | M | agent | M1-10 | `libs/geom/include/cs/geom/walls.hpp`, `libs/geom/src/walls.cpp`, `libs/geom/tests/test_walls.cpp`, `libs/geom/include/cs/geom/room.hpp`, `libs/geom/src/room.cpp`, `libs/geom/tests/test_room.cpp` |
| M2-02 | Wall tool: draw walls with typed lengths and snapping | editor | feature | M | agent | M1-25 | `libs/editor/include/cs/editor/tools/wall_tool.hpp`, `libs/editor/src/tools/wall_tool.cpp`, `libs/editor/tests/test_wall_tool.cpp`, `libs/editor/fuzz/parse_typed_value.cpp` |
| M2-03 | Openings and wall finishes | editor | feature | S | agent | M1-25, M2-06, M2-63 | `libs/editor/include/cs/editor/commands/openings.hpp`, `libs/editor/src/commands/openings.cpp`, `libs/editor/include/cs/editor/commands/finishes.hpp`, `libs/editor/src/commands/finishes.cpp`, `libs/editor/tests/test_openings.cpp`, `data/finishes/wall-` |
| M2-04 | Plan view and wall drawing in the app | ui | feature | M | agent | M2-02, M2-18, M2-31, M1-27 | `libs/ui/src/features/walls.cpp`, `libs/ui/src/widgets/measurements_box.cpp`, `libs/ui/include/cs/ui/widgets/measurements_box.hpp`, `libs/ui/tests/test_walls_ui.cpp`, `docs/product/screens/m2-walls.png` |
| M2-05 | Parametric frames from a profile | geom | feature | M | agent | M1-10 | `libs/geom/include/cs/geom/frame.hpp`, `libs/geom/src/frame.cpp`, `libs/geom/tests/test_frame.cpp` |
| **M2-06** | Built-in library: frame styles and finishes as data files | doc | feature | M | agent | M1-08, M1-32, M1-09 | `libs/doc/include/cs/doc/library.hpp`, `libs/doc/src/library.cpp`, `libs/doc/tests/test_library.cpp`, `data/frames/`, `data/finishes/frame-`, `libs/doc/src/project_io.cpp`, `tests/scenes/skeleton/project.json` |
| M2-07 | Mats and glazing panes | geom | feature | S | agent | M2-05 | `libs/geom/include/cs/geom/mat.hpp`, `libs/geom/src/mat.cpp`, `libs/geom/tests/test_mat.cpp` |
| M2-08 | Frames, mats and glazing in the render world | world | feature | S | agent | M2-05, M2-06, M2-07, M1-13, M2-31, M1-31, M1-42 | `libs/world/src/compile.cpp`, `libs/world/src/exhibits.cpp`, `libs/world/tests/test_exhibits.cpp`, `libs/world/include/cs/world/world.hpp`, `libs/engine/src/scene.cpp`, `tests/integration/test_skeleton_work_lux.cpp` |
| M2-09 | Colour-managed import: ICC profiles and 16-bit images | assets | feature | M | agent | M1-14, M1-02 | `libs/assets/include/cs/assets/import.hpp`, `libs/assets/src/import.cpp`, `libs/assets/src/icc.cpp`, `libs/assets/tests/test_import_colour.cpp`, `libs/assets/tests/data/icc/` |
| M2-10 | Parse dimensions and media from museum text | editor | feature | S | agent | M1-01 | `libs/editor/include/cs/editor/parse_text.hpp`, `libs/editor/src/parse_text.cpp`, `libs/editor/tests/test_parse_text.cpp`, `libs/editor/tests/data/museum_strings.toml`, `data/presets/`, `libs/editor/fuzz/parse_text.cpp` |
| M2-11 | Import dialog: the four questions, and hanging at the drop point | ui | feature | M | agent | M2-09, M2-10, M1-27, M2-14 | `libs/ui/src/features/import_image.cpp`, `libs/ui/src/features/import_dialog.cpp`, `libs/ui/tests/test_import_ui.cpp`, `docs/product/screens/m2-import.png` |
| M2-12 | A fuzzed CSV reader for checklists | editor | feature | S | agent | M1-01 | `libs/editor/include/cs/editor/csv.hpp`, `libs/editor/src/csv.cpp`, `libs/editor/tests/test_csv.cpp`, `libs/editor/fuzz/csv.cpp` |
| M2-13 | Checklist panel | ui | feature | S | agent | M2-33, M2-11 | `libs/ui/src/features/checklist_panel.cpp`, `libs/ui/tests/test_checklist_ui.cpp`, `docs/product/screens/m2-checklist.png` |
| M2-14 | Picking and walk collision through scene queries | editor | feature | S | agent | M1-15, M1-24, M2-31 | `libs/editor/include/cs/editor/picking.hpp`, `libs/editor/src/picking.cpp`, `libs/editor/src/camera_controller.cpp`, `libs/editor/tests/test_picking.cpp`, `libs/editor/include/cs/editor/selection.hpp`, `libs/editor/src/selection.cpp`, `libs/editor/tests/test_selection.cpp` |
| M2-15 | Move works along a wall, with centre-line snapping and typed values | editor | feature | M | agent | M2-14, M1-25, M2-42 | `libs/editor/include/cs/editor/tools/hang_tool.hpp`, `libs/editor/src/tools/hang_tool.cpp`, `libs/editor/tests/test_hang_tool.cpp` |
| M2-16 | Snapping to neighbours: equal gaps, alignment and margins | editor | feature | M | agent | M2-15 | `libs/editor/include/cs/editor/snapping.hpp`, `libs/editor/src/snapping.cpp`, `libs/editor/tests/test_snapping.cpp` |
| M2-17 | Group commands and overlap warnings | editor | feature | M | agent | M2-16 | `libs/editor/include/cs/editor/commands/arrange.hpp`, `libs/editor/src/commands/arrange.cpp`, `libs/editor/include/cs/editor/warnings.hpp`, `libs/editor/src/warnings.cpp`, `libs/editor/tests/test_arrange.cpp` |
| M2-18 | Plan and wall-elevation cameras | editor | feature | S | agent | M1-22, M1-24, M1-34 | `libs/editor/include/cs/editor/camera_views.hpp`, `libs/editor/src/camera_views.cpp`, `libs/editor/tests/test_camera_views.cpp`, `tests/integration/test_elevation_view.cpp` |
| M2-19 | Viewport overlays: lines, dimension marks, outlines and labels | gpu | feature | M | agent | M1-22, M1-29 | `libs/gpu/include/cs/gpu/overlay.hpp`, `libs/gpu/src/overlay.cpp`, `libs/gpu/src/font_atlas.cpp`, `libs/gpu/shaders/overlay.slang`, `libs/gpu/tests/test_overlay.cpp`, `libs/gpu/tests/data/overlay/`, `data/fonts/` |
| M2-20 | Hanging in the viewport: drag along a wall with guides | ui | feature | M | agent | M2-15, M2-16, M2-19, M2-46, M1-27 | `libs/ui/src/features/hanging.cpp`, `libs/ui/tests/test_hanging_ui.cpp`, `docs/product/screens/m2-hanging.png` |
| M2-21 | The .curation file: zip container with atomic save | doc | feature | M | agent | M1-09, M1-02 | `libs/doc/include/cs/doc/container.hpp`, `libs/doc/src/container.cpp`, `libs/doc/tests/test_container.cpp`, `libs/doc/fuzz/` |
| **M2-22** | Schema versions and migrations | doc | feature | M | agent | M2-06, M1-34, M1-02, M2-42 | `libs/doc/include/cs/doc/migrate.hpp`, `libs/doc/src/migrate.cpp`, `libs/doc/src/migrations/`, `libs/doc/CMakeLists.txt`, `libs/doc/tests/test_migrate.cpp`, `libs/doc/tests/data/migrations/`, `libs/doc/src/project_io.cpp`, `libs/doc/include/cs/doc/document.hpp`, `libs/doc/include/cs/doc/work.hpp` |
| M2-23 | Autosave journal and crash recovery | doc | feature | M | agent | M1-09, M2-21 | `libs/doc/include/cs/doc/journal.hpp`, `libs/doc/src/journal.cpp`, `libs/doc/tests/test_journal.cpp`, `libs/doc/fuzz/journal.cpp` |
| M2-24 | Incremental render-world updates from change lists | world | feature | M | agent | M1-09, M2-08 | `libs/world/include/cs/world/update.hpp`, `libs/world/src/update.cpp`, `libs/world/tests/test_update.cpp` |
| **M2-25** | Undo, redo and crash recovery in the app | ui | feature | S | agent | M2-23, M2-41, M2-48, M1-27 | `libs/ui/src/features/edit_menu.cpp`, `libs/ui/src/features/recovery.cpp`, `libs/ui/tests/test_project_ui.cpp`, `docs/product/screens/m2-recovery.png` |
| M2-26 | Spotlight shadow maps, cached while lights are still | gpu | feature | M | agent | M1-22, M1-29, M1-34 | `libs/gpu/include/cs/gpu/shadows.hpp`, `libs/gpu/src/shadows.cpp`, `libs/gpu/shaders/shadow.slang`, `libs/gpu/shaders/standard.slang`, `libs/gpu/src/standard_tier.cpp`, `libs/gpu/tests/test_shadows.cpp`, `tests/golden/skeleton-standard/`, `tests/integration/test_shadows_vs_engine.cpp`, `docs/adr/0002-rendering-tiers.md` |
| M2-27 | Texture residency by on-screen size, within a budget | gpu | feature | M | agent | M1-21, M2-26, M1-43, M1-48, M2-56, M2-61, M1-50 | `libs/gpu/include/cs/gpu/residency.hpp`, `libs/gpu/src/residency.cpp`, `libs/gpu/src/scene.cpp`, `libs/gpu/tests/test_residency.cpp`, `libs/gpu/shaders/standard.slang`, `libs/gpu/include/cs/gpu/scene.hpp`, `libs/ui/src/viewport/gpu_context.hpp` |
| M2-28 | Lux on every work, recomputed in the background | engine | feature | M | agent | M1-15, M2-24, M1-28, M2-29 | `libs/engine/include/cs/engine/lux_service.hpp`, `libs/engine/src/lux_service.cpp`, `libs/engine/tests/test_lux_service.cpp`, `apps/cs-bench/`, `libs/engine/src/lighting.hpp`, `libs/engine/src/lux.cpp`, `libs/engine/src/path_tracer.cpp` |
| M2-29 | The gallery-50 benchmark scene and a memory check in CI | ci | test | M | agent | M1-28, M1-29, M2-08, M2-27, M2-31, M1-31, M1-46, M1-51, M2-51 | `apps/cs-bench/`, `bench/baselines/`, `.github/workflows/gpu.yml`, `scripts/perf-compare.py`, `scripts/tests/test_perf_compare.py`, `.claude/skills/perf-check/SKILL.md` |
| M2-30 | Journey J1 as an automated test | editor | test | S | agent | M2-02, M2-03, M2-33, M2-15, M2-16, M2-17, M2-21 | `libs/editor/tests/test_journey_j1.cpp`, `libs/editor/tests/data/journeys/` |
| M2-31 | Walls, openings, finishes and placeholders in the render world | world | feature | M | agent | M2-01, M2-06, M1-13, M2-52 | `libs/world/src/compile.cpp`, `libs/world/src/walls.cpp`, `libs/world/tests/test_walls_world.cpp` |
| M2-32 | TIFF import and fuzz targets for every image loader | assets | feature | S | agent | M2-09, M1-41, M1-43 | `libs/assets/src/tiff.cpp`, `libs/assets/tests/test_import_tiff.cpp`, `libs/assets/tests/data/tiff/`, `libs/assets/fuzz/`, `libs/assets/src/asset_file.cpp` |
| M2-33 | Checklist rows to works, with placeholders | editor | feature | M | agent | M2-12, M2-10, M1-25 | `libs/editor/include/cs/editor/checklist.hpp`, `libs/editor/src/checklist.cpp`, `libs/editor/tests/test_checklist.cpp`, `libs/editor/tests/data/checklists/` |
| M2-34 | Wall inspector, doorways and finishes in the app | ui | feature | S | agent | M2-04, M2-03 | `libs/ui/src/features/walls_inspector.cpp`, `libs/ui/src/features/openings_dialog.cpp`, `libs/ui/tests/test_walls_inspector_ui.cpp` |
| M2-35 | Work inspector and the Arrange menu | ui | feature | S | agent | M2-20, M2-17 | `libs/ui/src/features/work_inspector.cpp`, `libs/ui/src/features/arrange_menu.cpp`, `libs/ui/tests/test_work_inspector_ui.cpp` |
| M2-36 | Incremental GPU scene updates | gpu | feature | M | agent | M2-24, M2-27 | `libs/gpu/src/scene.cpp`, `libs/gpu/src/scene_update.cpp`, `libs/gpu/include/cs/gpu/scene.hpp`, `libs/gpu/tests/test_scene_update.cpp` |
| M2-37 | Lux on every work in the app | ui | feature | S | agent | M2-28, M2-13, M1-52, M2-57 | `libs/ui/src/features/lux_bridge.cpp`, `libs/ui/src/features/checklist_panel.cpp`, `libs/ui/src/features/lux_panel.cpp`, `libs/ui/tests/test_lux_ui.cpp`, `docs/product/screens/m2-gallery-50.png` |
| **M2-38** | Read project.json in bounded memory | doc | bug | M | agent | M2-22, M2-63 | `libs/doc/src/project_io.cpp`, `libs/doc/include/cs/doc/project_io.hpp`, `libs/doc/tests/test_project_io_memory.cpp` |
| M2-39 | Automatic exposure in the viewport | gpu | feature | M | agent | M1-22, M1-27 | `libs/gpu/include/cs/gpu/auto_exposure.hpp`, `libs/gpu/src/auto_exposure.cpp`, `libs/gpu/shaders/auto_exposure.slang`, `libs/gpu/tests/test_auto_exposure.cpp`, `libs/ui/src/features/auto_exposure.cpp`, `libs/ui/tests/test_auto_exposure_ui.cpp` |
| M2-40 | Shrink large images to the Standard cap on import | assets | feature | M | agent | M2-32 | `libs/assets/include/cs/assets/downsample.hpp`, `libs/assets/src/downsample.cpp`, `libs/assets/tests/test_downsample.cpp`, `libs/assets/include/cs/assets/import.hpp`, `libs/assets/src/import.cpp`, `libs/assets/src/tiff.cpp`, `libs/assets/include/cs/assets/texture.hpp`, `libs/assets/src/texture.cpp` |
| **M2-41** | Check values on every commit | doc | feature | S | agent | M1-09, M2-38 | `libs/doc/include/cs/doc/project_io.hpp`, `libs/doc/src/project_io.cpp`, `libs/doc/include/cs/doc/history.hpp`, `libs/doc/src/history.cpp`, `libs/doc/tests/test_check_values.cpp` |
| **M2-42** | A centre line for each wall | doc | feature | S | agent | M1-25, M2-06, M1-27, M2-53 | `libs/doc/include/cs/doc/components.hpp`, `libs/doc/src/project_io.cpp`, `libs/doc/tests/test_wall_centre_line.cpp`, `libs/editor/include/cs/editor/commands/hanging.hpp`, `libs/editor/src/commands/hanging.cpp`, `libs/editor/tests/test_commands.cpp` |
| M2-43 | The Standard tier accumulates jittered frames while still | gpu | feature | M | agent | M2-26, M2-27, M2-44, M2-55 | `libs/gpu/include/cs/gpu/standard_tier.hpp`, `libs/gpu/src/standard_tier.cpp`, `libs/gpu/shaders/standard.slang`, `libs/gpu/tests/test_standard_accumulation.cpp`, `apps/cs-render/golden.cpp`, `tests/golden/skeleton-standard/`, `tests/golden/runner_checks.cmake`, `tests/golden/README.md` |
| M2-44 | GraphicsPipeline with descriptor set layouts | gpu | chore | S | agent | M1-44, M2-26 | `libs/gpu/include/cs/gpu/pipeline.hpp`, `libs/gpu/src/pipeline.cpp`, `libs/gpu/src/standard_tier.cpp`, `libs/gpu/src/tonemap.cpp`, `libs/gpu/tests/test_pipeline.cpp` |
| M2-45 | Present fences, and the presenter tested on Windows | gpu | chore | S | agent | M1-23, M1-48 | `libs/gpu/include/cs/gpu/presenter.hpp`, `libs/gpu/src/presenter.cpp`, `libs/gpu/include/cs/gpu/device.hpp`, `libs/gpu/src/device.cpp`, `libs/gpu/tests/test_presenter.cpp` |
| M2-46 | View menu: orbit, walk, plan and wall elevation | ui | feature | S | agent | M2-14, M2-18, M1-27 | `libs/ui/src/features/view_menu.cpp`, `libs/ui/tests/test_view_menu_ui.cpp` |
| M2-47 | The import dialog's sharp distance and shrink note | ui | feature | S | agent | M2-11, M2-40 | `libs/ui/src/features/import_dialog.cpp`, `libs/ui/tests/test_import_resolution_ui.cpp`, `docs/product/screens/m2-import.png` |
| M2-48 | Save and open .curation files, Save As and recent files | ui | feature | S | agent | M2-21, M1-27, M2-54 | `libs/ui/src/features/file_menu.cpp`, `libs/ui/tests/test_file_menu_ui.cpp` |
| M2-49 | curation --screenshot says when no frame was drawn | ui | chore | S | agent | M1-31, M1-27 | `apps/curation/main.cpp`, `.claude/agents/ux-reviewer.md` |
| M2-50 | The app preset's C compiler follows the C++ compiler | build | chore | S | agent | M1-26 | `cmake/CsQt.cmake` |
| M2-51 | perf-compare: no pass when nothing was checked, no fail on noise | build | bug | S | agent | M1-33 | `scripts/perf-compare.py`, `scripts/tests/test_perf_compare.py`, `.claude/skills/perf-check/SKILL.md` |
| **M2-53** | UTF-8 paths on Windows, checked writes, EXR channels counted first | core | bug | S | agent | M1-50, M2-06 | `libs/core/include/cs/core/path_text.hpp`, `libs/core/src/path_text.cpp`, `libs/core/src/image_io.cpp`, `libs/core/src/image.cpp`, `libs/core/tests/test_path_text.cpp`, `libs/core/tests/test_image_io.cpp`, `libs/core/tests/test_image.cpp`, `libs/core/tests/test_photometry.cpp`, `libs/core/tests/data/`, `libs/doc/src/project_io.cpp`, `libs/doc/tests/test_project_paths.cpp`, `libs/assets/src/project_assets.cpp`, `libs/ui/src/project_assets_copy.cpp` |
| M2-54 | The File menu shows file text as plain text and catches every error | ui | bug | S | agent | M1-50 | `libs/ui/src/message_box.hpp`, `libs/ui/src/message_box.cpp`, `libs/ui/src/features/file_menu.cpp`, `libs/ui/tests/test_file_menu.cpp`, `libs/ui/tests/ui_test.hpp` |
| M2-55 | cs-render reports lux without a viewpoint; a missing golden can fail | engine | bug | S | agent | M1-31 | `apps/cs-render/main.cpp`, `apps/cs-render/common.cpp`, `apps/cs-render/common.hpp`, `apps/cs-render/golden.cpp`, `apps/cs-render/golden.hpp`, `apps/cs-render/checks.cmake`, `tests/golden/README.md`, `tests/golden/runner_checks.cmake` |
| M2-57 | Check SPDX lines, include rules and module edges; pin ci.yml's actions | build | chore | M | agent | M2-51, M1-51, M1-50, M2-54, M2-55, M1-52 | `scripts/check-conventions.py`, `scripts/tests/test_check_conventions.py`, `scripts/tests/test_format.py`, `scripts/check-dependencies.py`, `scripts/fetch-samples.py`, `scripts/format.py`, `scripts/github-bootstrap.py`, `scripts/ready-tasks.py`, `scripts/tests/test_check_dependencies.py`, `scripts/tests/test_fetch_samples.py`, `scripts/tests/test_github_bootstrap.py`, `scripts/tests/test_ready_tasks.py`, `.github/workflows/ci.yml`, `cmake/CsOptions.cmake`, `.claude/settings.json`, `libs/ui/tests/test_pointer_lock.cpp`, `libs/ui/src/features/lux_panel.cpp`, `cmake/CsGolden.cmake`, `.claude/skills/look/SKILL.md` |
| M2-58 | AGENTS.md, the README and three ADRs say what is true | build | docs | S | agent | M1-31, M1-39, M1-40 | `AGENTS.md`, `README.md`, `docs/adr/0001-engine.md`, `docs/adr/0007-project-files-undo-exports.md`, `docs/adr/0010-gpu-tests-in-ci.md`, `docs/dependencies.md`, `CLAUDE.md` |
| M2-52 | Compile keeps positions within 1 km and light values within range | world | bug | S | agent | M1-50, M1-42 | `libs/world/include/cs/world/compile.hpp`, `libs/world/src/compile.cpp`, `libs/world/tests/test_problems.cpp`, `libs/world/tests/test_extent.cpp`, `libs/light/include/cs/light/distribution.hpp`, `libs/light/src/generic_spot.cpp`, `libs/light/tests/test_generic_spot.cpp` |
| M2-56 | gpu::Scene keeps texture indices in step and is tested with several | gpu | bug | S | agent | M1-31 | `libs/gpu/src/scene.cpp`, `libs/gpu/include/cs/gpu/scene.hpp`, `libs/gpu/include/cs/gpu/offscreen.hpp`, `libs/gpu/tests/test_scene_textures.cpp`, `tests/integration/test_standard_vs_engine.cpp` |
| M2-59 | Fuzz every parser in CI, with seed corpora and two new targets | ci | chore | M | agent | M1-40, M1-52, M2-58, M2-63 | `cmake/CsModule.cmake`, `CMakePresets.json`, `.github/workflows/fuzz.yml`, `libs/core/fuzz/corpus/`, `libs/editor/fuzz/title_from_file_name.cpp`, `libs/editor/fuzz/corpus/`, `libs/ui/src/sample_manifest.hpp`, `libs/ui/src/sample_manifest.cpp`, `libs/ui/src/features/sample_paintings.cpp`, `libs/ui/fuzz/read_sample_manifest.cpp`, `libs/ui/fuzz/corpus/`, `libs/ui/tests/test_sample_manifest.cpp`, `docs/dependencies.md` |
| M2-60 | Apply ADR 0003's albedo range, 0.02 to 0.90, to paintings' images | assets | bug | S | agent | M1-31, M1-42, M2-08, M2-43, M2-40, M2-62 | `libs/assets/include/cs/assets/texture.hpp`, `libs/assets/src/texture.cpp`, `libs/assets/tests/test_texture.cpp`, `libs/engine/include/cs/engine/textures.hpp`, `libs/material/include/cs/material/painting_material.hpp`, `libs/material/include/cs/material/brdf.hpp`, `tests/golden/skeleton-path/`, `tests/golden/skeleton-standard/`, `tests/integration/test_skeleton_work_lux.cpp` |
| M2-61 | gpu::Scene streams textures through a bounded staging ring | gpu | feature | M | agent | M2-56, M2-44 | `libs/gpu/include/cs/gpu/scene.hpp`, `libs/gpu/src/scene.cpp`, `libs/gpu/src/standard_tier.cpp`, `libs/gpu/tests/test_scene_streaming.cpp` |
| M2-62 | The engine keeps one capped texture level per painting | engine | feature | S | agent | M2-40, M2-55 | `libs/engine/include/cs/engine/textures.hpp`, `libs/engine/src/textures.cpp`, `libs/engine/tests/test_textures.cpp`, `apps/cs-render/main.cpp` |
| **M2-63** | Projects keep copies of the frame styles and finishes they use | doc | feature | M | agent | M2-06, M2-64, M2-22, M1-52, M2-42, M2-53, M1-25, M1-26, M1-27, M1-37, M1-50 | `libs/doc/include/cs/doc/transaction.hpp`, `libs/doc/src/transaction.cpp`, `libs/doc/src/project_io.cpp`, `libs/doc/include/cs/doc/project_io.hpp`, `libs/doc/tests/test_library_refs.cpp`, `libs/doc/tests/data/every_component/project.json`, `libs/doc/tests/test_project_io.cpp`, `libs/editor/include/cs/editor/commands/hanging.hpp`, `libs/editor/src/commands/hanging.cpp`, `tests/scenes/skeleton/project.json`, `libs/ui/src/features/sample_paintings.cpp`, `libs/ui/src/features/skeleton_commands.cpp` |
| M2-64 | The app finds and loads the built-in library at start | ui | feature | S | agent | M2-06, M1-40, M1-26, M1-45, M1-50 | `libs/ui/CMakeLists.txt`, `libs/ui/src/features/library.cpp`, `libs/ui/include/cs/ui/main_window.hpp`, `libs/ui/src/main_window.cpp`, `libs/ui/tests/test_library_ui.cpp` |
| M2-65 | A failed image write leaves the earlier file, not a truncated one | core | bug | S | agent | M2-53 | `libs/core/src/image_io.cpp`, `libs/core/src/image.cpp`, `libs/core/include/cs/core/image_io.hpp`, `libs/core/include/cs/core/image.hpp`, `libs/core/tests/test_image_io.cpp`, `libs/core/tests/test_image.cpp` |
| M2-66 | A wall that ends against the middle of another is joined to it | geom | feature | S | agent | M2-01 | `libs/geom/include/cs/geom/walls.hpp`, `libs/geom/src/walls.cpp`, `libs/geom/tests/test_walls.cpp` |

### Task graph

```mermaid
graph LR
  subgraph E2_1["E2.1 Walls and openings"]
    M2_01["M2-01 Walls with thickness, joined cor..."]
    M2_02["M2-02 Wall tool: draw walls with typed..."]
    M2_03["M2-03 Openings and wall finishes"]
    M2_04["M2-04 Plan view and wall drawing in th..."]
    M2_31["M2-31 Walls, openings, finishes and pl..."]
    M2_34["M2-34 Wall inspector, doorways and fin..."]
    M2_66["M2-66 A wall that ends against the mid..."]
  end
  subgraph E2_2["E2.2 Frames and mats"]
    M2_05["M2-05 Parametric frames from a profile"]
    M2_06["M2-06 Built-in library: frame styles a..."]
    M2_07["M2-07 Mats and glazing panes"]
    M2_08["M2-08 Frames, mats and glazing in the ..."]
    M2_63["M2-63 Projects keep copies of the fram..."]
    M2_64["M2-64 The app finds and loads the buil..."]
  end
  subgraph E2_3["E2.3 Bringing works in"]
    M2_09["M2-09 Colour-managed import: ICC profi..."]
    M2_10["M2-10 Parse dimensions and media from ..."]
    M2_11["M2-11 Import dialog: the four question..."]
    M2_12["M2-12 A fuzzed CSV reader for checklists"]
    M2_13["M2-13 Checklist panel"]
    M2_32["M2-32 TIFF import and fuzz targets for..."]
    M2_33["M2-33 Checklist rows to works, with pl..."]
    M2_40["M2-40 Shrink large images to the Stand..."]
    M2_47["M2-47 The import dialog's sharp distan..."]
  end
  subgraph E2_4["E2.4 Hanging tools"]
    M2_14["M2-14 Picking and walk collision throu..."]
    M2_15["M2-15 Move works along a wall, with ce..."]
    M2_16["M2-16 Snapping to neighbours: equal ga..."]
    M2_17["M2-17 Group commands and overlap warni..."]
    M2_18["M2-18 Plan and wall-elevation cameras"]
    M2_19["M2-19 Viewport overlays: lines, dimens..."]
    M2_20["M2-20 Hanging in the viewport: drag al..."]
    M2_30["M2-30 Journey J1 as an automated test"]
    M2_35["M2-35 Work inspector and the Arrange m..."]
    M2_42["M2-42 A centre line for each wall"]
    M2_46["M2-46 View menu: orbit, walk, plan and..."]
  end
  subgraph E2_5["E2.5 Projects that last"]
    M2_21["M2-21 The .curation file: zip containe..."]
    M2_22["M2-22 Schema versions and migrations"]
    M2_23["M2-23 Autosave journal and crash recov..."]
    M2_25["M2-25 Undo, redo and crash recovery in..."]
    M2_38["M2-38 Read project.json in bounded mem..."]
    M2_41["M2-41 Check values on every commit"]
    M2_48["M2-48 Save and open .curation files, S..."]
  end
  subgraph E2_6["E2.6 A full gallery"]
    M2_24["M2-24 Incremental render-world updates..."]
    M2_26["M2-26 Spotlight shadow maps, cached wh..."]
    M2_27["M2-27 Texture residency by on-screen s..."]
    M2_28["M2-28 Lux on every work, recomputed in..."]
    M2_29["M2-29 The gallery-50 benchmark scene a..."]
    M2_36["M2-36 Incremental GPU scene updates"]
    M2_37["M2-37 Lux on every work in the app"]
    M2_39["M2-39 Automatic exposure in the viewport"]
    M2_43["M2-43 The Standard tier accumulates ji..."]
    M2_44["M2-44 GraphicsPipeline with descriptor..."]
    M2_45["M2-45 Present fences, and the presente..."]
    M2_49["M2-49 curation --screenshot says when ..."]
    M2_50["M2-50 The app preset's C compiler foll..."]
    M2_51["M2-51 perf-compare: no pass when nothi..."]
    M2_53["M2-53 UTF-8 paths on Windows, checked ..."]
    M2_54["M2-54 The File menu shows file text as..."]
    M2_55["M2-55 cs-render reports lux without a ..."]
    M2_57["M2-57 Check SPDX lines, include rules ..."]
    M2_58["M2-58 AGENTS.md, the README and three ..."]
    M2_52["M2-52 Compile keeps positions within 1..."]
    M2_56["M2-56 gpu::Scene keeps texture indices..."]
    M2_59["M2-59 Fuzz every parser in CI, with se..."]
    M2_60["M2-60 Apply ADR 0003's albedo range, 0..."]
    M2_61["M2-61 gpu::Scene streams textures thro..."]
    M2_62["M2-62 The engine keeps one capped text..."]
    M2_65["M2-65 A failed image write leaves the ..."]
  end
  M2_06 --> M2_03
  M2_63 --> M2_03
  M2_02 --> M2_04
  M2_18 --> M2_04
  M2_31 --> M2_04
  M2_05 --> M2_07
  M2_05 --> M2_08
  M2_06 --> M2_08
  M2_07 --> M2_08
  M2_31 --> M2_08
  M2_09 --> M2_11
  M2_10 --> M2_11
  M2_14 --> M2_11
  M2_33 --> M2_13
  M2_11 --> M2_13
  M2_31 --> M2_14
  M2_14 --> M2_15
  M2_42 --> M2_15
  M2_15 --> M2_16
  M2_16 --> M2_17
  M2_15 --> M2_20
  M2_16 --> M2_20
  M2_19 --> M2_20
  M2_46 --> M2_20
  M2_06 --> M2_22
  M2_42 --> M2_22
  M2_21 --> M2_23
  M2_08 --> M2_24
  M2_23 --> M2_25
  M2_41 --> M2_25
  M2_48 --> M2_25
  M2_26 --> M2_27
  M2_56 --> M2_27
  M2_61 --> M2_27
  M2_24 --> M2_28
  M2_29 --> M2_28
  M2_08 --> M2_29
  M2_27 --> M2_29
  M2_31 --> M2_29
  M2_51 --> M2_29
  M2_02 --> M2_30
  M2_03 --> M2_30
  M2_33 --> M2_30
  M2_15 --> M2_30
  M2_16 --> M2_30
  M2_17 --> M2_30
  M2_21 --> M2_30
  M2_01 --> M2_31
  M2_06 --> M2_31
  M2_52 --> M2_31
  M2_09 --> M2_32
  M2_12 --> M2_33
  M2_10 --> M2_33
  M2_04 --> M2_34
  M2_03 --> M2_34
  M2_20 --> M2_35
  M2_17 --> M2_35
  M2_24 --> M2_36
  M2_27 --> M2_36
  M2_28 --> M2_37
  M2_13 --> M2_37
  M2_57 --> M2_37
  M2_22 --> M2_38
  M2_63 --> M2_38
  M2_32 --> M2_40
  M2_38 --> M2_41
  M2_06 --> M2_42
  M2_53 --> M2_42
  M2_26 --> M2_43
  M2_27 --> M2_43
  M2_44 --> M2_43
  M2_55 --> M2_43
  M2_26 --> M2_44
  M2_14 --> M2_46
  M2_18 --> M2_46
  M2_11 --> M2_47
  M2_40 --> M2_47
  M2_21 --> M2_48
  M2_54 --> M2_48
  M2_06 --> M2_53
  M2_51 --> M2_57
  M2_54 --> M2_57
  M2_55 --> M2_57
  M2_58 --> M2_59
  M2_63 --> M2_59
  M2_08 --> M2_60
  M2_43 --> M2_60
  M2_40 --> M2_60
  M2_62 --> M2_60
  M2_56 --> M2_61
  M2_44 --> M2_61
  M2_40 --> M2_62
  M2_55 --> M2_62
  M2_06 --> M2_63
  M2_64 --> M2_63
  M2_22 --> M2_63
  M2_42 --> M2_63
  M2_53 --> M2_63
  M2_06 --> M2_64
  M2_53 --> M2_65
  M2_01 --> M2_66
  classDef crit stroke:#b60205,stroke-width:3px
  class M2_06,M2_53,M2_42,M2_22,M2_63,M2_38,M2_41,M2_25 crit
  linkStyle 25,29,63,65,67,79,95 stroke:#b60205,stroke-width:3px
```

Within M2 the longest chain runs from the frame and finish library through walls in the render
world, picking and selection, moving and snapping, to dragging in the app and the inspector.
Five lanes are open from the start of the milestone: geom (M2-01, M2-05), doc (M2-06, M2-21),
assets (M2-09), editor (M2-10 and M2-12 if not already done during M1), gpu (M2-26).

### Lanes in M2

| Lane | Tasks, in order |
| --- | --- |
| geom | M2-01; M2-05 → M2-07 |
| doc | M2-06 → M2-53 → M2-42 → M2-22 → M2-38; M2-21 → M2-23 |
| assets | M2-09 → M2-32 → M2-40; M2-60 after M2-43 |
| world | M2-52 (after M1-42) → M2-31 → M2-08 → M2-24 |
| editor | M2-10, M2-12 → M2-33; M2-14 → M2-15 → M2-16 → M2-17; M2-02, M2-03, M2-18; M2-30 last |
| gpu | M2-56 (ready now); M2-19; M2-26 → M2-44 → M2-61 → M2-27 → M2-36; M2-39 (after M1-27) |
| engine | M2-55 (ready now) → M2-62 (after M2-40); M2-28 after M2-29 |
| ui | M2-54 (ready now), M2-49 (ready now); M2-48 → M2-25; M2-46 → M2-20 → M2-35; M2-11 → M2-47, M2-13 → M2-37; M2-04 → M2-34 |
| ci | M2-29; M2-59 after M1-40, M1-52 and M2-58 |
| build | M2-51 (ready now) → M2-57 (after M1-51); M2-50 (ready now); M2-58 after M1-39 and M1-40 |

The groom of 25 November 2026 split three of the app's tasks, because M1-26 and M1-27 had each
changed four to six times the 400 lines of non-test code a task should have, and these were cut
the same way. Each split lets part of the work start sooner: the File menu (M2-48) needs only
the container, not the journal and value checks; the View menu (M2-46) needs only picking and the
cameras, not the hanging tools; and the import dialog (M2-11) no longer waits for large images
to be shrunk (M2-40), whose note M2-47 adds afterwards.

The groom of 30 November 2026 added two chores filed by hand from M1-31's review (#204), both
under E2.6 with M2's other follow-ups: M2-49 makes `curation --screenshot` fail when no frame
was drawn, and M2-50 lets the app preset follow the C++ compiler for its C code. M2-37 now waits
for M1-52, which edits the lux panel's empty state.

The review of 1 December 2026 added twelve tasks under E2.6; its triage is in the pull request
that added them. Eight are fixes, labelled priority:high and ordered before the open tasks that share their files: M2-51 (perf-compare), M2-52 (positions
and light values within range), M2-53 (Windows paths, checked writes, EXR channels), M2-54 (the
File menu), M2-55 (cs-render's lux report), M2-56 (gpu::Scene's textures), M2-57 (checks for
the written rules) and M2-58 (AGENTS.md, the README and three ADRs). M2-59 fuzzes every parser in
CI, M2-60 applies ADR 0003's albedo range, and M2-61 and M2-62 bound texture memory in the GPU
scene and the engine, so that gallery-50 fits M2's memory criterion.

## M3 Light it right

**Goal.** Journey J2: light a show with real fixtures and check every work against its limit,
with materials and glazing that look right and stills worth showing.

| Epic | Goal |
| --- | --- |
| E3.1 Real fixtures | IES LM-63 parsing (fuzzed), about ten real museum fixtures plus generic ones, tracks by the CCI rule, aim at a work, dim to target, beam and field cones, colour temperature |
| E3.2 Painting materials and glazing | GGX dielectric and conductor lobes, varnish coat, the twelve presets, glazing kinds, gilt and wood frame finishes, in the engine and the Standard tier |
| E3.3 Bounced light | The engine bakes lightmaps and probes after each edit; the Standard tier uses them |
| E3.4 Conservation | Sensitivity classes and policies, yearly exposure, warnings, lux probes and sensors |
| E3.5 Stills | Path-traced stills from viewpoints, Open Image Denoise, progress and cancel |

**Exit criteria (to be refined when decomposed):** every library fixture's IES file integrates
to its stated lumens within 2%; CPU and GPU BRDFs agree within 1e-4; the simulated gloss meter
reproduces ADR 0003's 60° table within 2 GU; on `gallery-50` the Standard tier's lux grid is
within 5% of the engine on average and 10% at the 95th percentile, mean FLIP at most 0.10;
bake preview at most 2 s and full at most 30 s on the reference CPU (`cs-bench --bake`); a
1080p still at 64 spp with denoising in at most 60 s and a 4K still at 256 spp in at most
15 min on the reference CPU (`cs-bench --still`); lux readings
identical with the denoiser on and off; journey J2 as an automated test.

**Spikes**, filed as tasks on 16 November 2026 so that their records are ready when the
milestone is decomposed, at about 70% of M2: which manufacturers allow their IES files to be
redistributed (M3-01, before E3.1; the owner sends the requests it drafts); lightmaps against
probes for frames and works (M3-02, before E3.3); which CIE 171 test cases can be rebuilt and
checked against Radiance (M3-03). **Owner:** apply for free open-source code signing
(ADR 0009).

**Notes for the decomposition** (review of 1 December 2026, with the physics and GPU reviewers):
- E3.1: the light module owns tabulation. IES (C, γ) data is neither monotonic nor symmetric
  about the axis, so the Standard tier's bisection for the cut-off and its one-dimensional table
  (standard_tier.cpp) stop working; the GPU uploads the grid and interpolation the engine uses,
  tested to 0.5% at random directions and 1% in total lumens. GenericSpot exposes its cut-off.
- E3.2: glazing's thin-dielectric transmittance (0.92 at normal incidence, 0.84 at 60° for
  n = 1.52) applies to direct light and to rays through the pane, replacing M2-08's 'not
  counted'; test: a point light at 60° on a glazed sensor gives E = I · 0.5 / d² · 0.8435
  within 1%.
- E3.3: chart generation for frames and works only if M3-02 picks lightmaps.
- E3.4: lux sensors and probes enter `world::World`, so the sensor task touches libs/world.
- standard_tier.cpp (752 lines) loses its light table to E3.1 and its pipelines to M2-44;
  split what is left by pass.

### Spikes filed

| ID | Title | Area | Type | Size | Owner | Blocked by | Touches |
| --- | --- | --- | --- | --- | --- | --- | --- |
| M3-01 | Spike: which manufacturers' IES files we may ship | light | spike | S | agent | - | `docs/adr/0012-fixture-library-sources.md` |
| M3-02 | Spike: lightmaps against probes for frames and works | engine | spike | M | agent | M1-16, M1-17 | `docs/adr/0013-bounced-light-on-frames-and-works.md` |
| **M3-03** | Spike: CIE 171 test cases and Radiance as a second reference | engine | spike | S | agent | M1-16 | `docs/adr/0014-external-validation.md` |

## M4 Curator alpha

**Goal.** Curators run journeys J1 to J4 on their own machines: the catalogue, installation
documents and builds that install without administrator rights. Tagged v0.1.0.

| Epic | Goal |
| --- | --- |
| E4.1 Catalogue pipeline | `tools/catalogue/`: selection, source adapters for the Met, Cleveland and NGA, the rights check, dimension checks, KTX2, manifest; the 40-work starter set |
| E4.2 Catalogue in the app | Browser with search and filters, hanging from the catalogue, downloads with hash checks, credit lines, reading KTX2 and transcoding to BC7 in `assets` (ADR 0004) |
| E4.3 Installation documents | Hanging list (CSV, PDF), wall elevations and floor plan (PDF, SVG), lighting schedule (CSV), still export |
| E4.4 Builds curators can run | Portable Windows zip and Linux AppImage from tags, licences, starter set, a sample project, crash logs |
| E4.5 Alpha readiness | Preferences, the startup benchmark, budgets met on the 780M and an Iris Xe laptop, a real-gallery lux comparison, fixes from the M2 sessions, relative mouse on every platform with a drag-to-look fallback (ADR 0011, point 9), the tape measure and dimension tool (ADR 0006), project variants by duplication (journey J5) |

**Exit criteria (to be refined):** all 40 starter works pass the rights and dimension checks;
export golden files (SVG compared as text, PDF by page renders) for `gallery-50`; the packaged
app renders a smoke-test scene headless in CI; `gallery-50` p95 at most 16.7 ms on the 780M and
33 ms on Iris Xe, start-up at most 2 s and open at most 3 s; journeys J1 to J4 as automated
tests; v0.1.0 released to the curators.

**Spike:** compare the app's lux with a calibrated lux meter in a real gallery, with a curator
(owner).

## M5 Ray-traced tier

**Goal.** On GPUs with ray tracing, the live view gains ray-traced soft shadows, reflections in
glazing and varnish and dynamic bounced light, and stills render on the GPU.

Epics: E5.1 Ray-traced shadows, E5.2 Reflections in glazing and varnish, E5.3 Dynamic bounced
light and denoising, E5.4 GPU path tracer, E5.5 Upscaling (FSR 3.1).

**Exit criteria (to be refined):** on the RTX 2060 at 1080p, `gallery-50` p95 at most 16.7 ms;
lux within 5% of the engine while moving and 1% once converged; mean FLIP at most 0.05; the GPU
path tracer within 1% lux and FLIP 0.02 of the engine; a 4K still at 256 spp in at most 2 min
on the RTX 2060.

**Spikes:** many-light sampling and the denoiser on the RTX 2060 and the 780M; the GPU path
tracer's structure (ray queries in compute against ray-tracing pipelines).

## M6 Release 1.0

**Goal.** The 1.0 scope of the blueprint. Tagged v1.0.0.

Epics: E6.1 Floor-plan underlay, E6.2 Plinths, benches and vitrines (the first non-painting
exhibits), E6.3 Daylight, E6.4 Walkthroughs and glTF export, E6.5 Catalogue 1.0 and HD textures,
E6.6 Labels and wall texts, E6.7 Release 1.0.

**Spikes:** virtual texturing (software page tables against sparse residency); macOS
feasibility (MoltenVK or KosmicKrisp, Qt, ray tracing); an MP4 encoder whose licence
docs/dependencies.md allows, for walkthrough video (ADR 0007; x264 is GPL).

## Every budget has a benchmark

| Budget (blueprint, section 6) | Benchmark | Measured from |
| --- | --- | --- |
| Frame time, `empty-room` | `cs-bench bench/scenes/empty-room`, compared by `perf-compare.py` | M1-28, M1-33 |
| Frame time, `gallery-50` | `cs-bench` on the generated `gallery-50` | M2-29 |
| GPU and process memory, `gallery-50` | the same run (CI on lavapipe) | M2-29 |
| Open `gallery-50` to first frame | the same run, load time | M2-29 |
| Lux on every work after an edit | `cs-bench --lux` | M2-28 |
| Indirect light after an edit | `cs-bench --bake` | M3 (E3.3) |
| Stills, 1080p and 4K | `cs-bench --still` | M3 (E3.5); GPU in M5 |
| Start the app to first frame | `curation --benchmark-startup` | M4 (E4.5) |
| Ray-traced tier budgets | `cs-bench --tier raytraced` | M5 |

Frame times are checked on real hardware with `/perf-check` (the 780M and the RTX 2060
locally; friends' machines at milestone ends); memory and correctness in CI.

## Spikes

| Spike | When | Decides | Record |
| --- | --- | --- | --- |
| Vulkan tests in CI on lavapipe | M1-03 | How GPU tests and goldens run in CI | ADR 0010 |
| Qt Widgets around a Vulkan viewport | M1-04 | Confirms or replaces the toolkit | ADR 0011 |
| IES file licences | M3-01 | Which real fixtures ship | ADR 0012 |
| Lightmaps against probes for frames and works | M3-02 | How the Standard tier gets bounced light | ADR 0013 |
| CIE 171 cases and Radiance | M3-03 | Which external validation the engine runs | ADR 0014 |
| Real-gallery lux comparison | M4 | Whether shared errors (fixtures as points, photograph albedo) need work | report and ADR |
| Many-light sampling and denoising | M5 | The Ray-traced tier's lighting | ADR |
| GPU path tracer structure | M5 | Megakernel or wavefront; ray queries or pipelines | ADR |
| Virtual texturing | M6 | HD textures | ADR |
| macOS | M6 | Whether 1.x adds macOS | ADR |

Risks without a spike have mitigations in the [blueprint](product/blueprint.md#10-risks).

## Timeline

Estimated from scratch for this way of working:

- **Throughput:** about 15 merged tasks a week. The owner reviews about 10 hours a week; a
  pull request takes 20 to 30 minutes including the occasional second round, and `/groom`,
  curator sessions and spike reading take the rest. Three sessions can produce more than that;
  review is the limit.
- **Critical path:** M1's longest chain is ten tasks; at about one task a day on the chain
  (session, review, merge), M1 takes two to three weeks even with spare throughput.
- **Start:** Monday 16 November 2026, once the three planning pull requests are merged and the
  issues exist.
- **Breaks:** none planned except 24 December to 3 January.

| Milestone | Tasks | Weeks | Window |
| --- | --- | --- | --- |
| M1 | 52 | 4.5 | 11 Nov to 11 Dec 2026 (moved 2 Dec; at risk, see 9 Dec) |
| M2 | 66 | 11, with the break | 16 Nov 2026 to 29 Jan 2027, beside M1 at first (re-estimated 2 Dec, held 9 Dec) |
| M3 | about 32 | 5, and 3 of slack | 1 Feb to 26 Mar 2027 (re-estimated 2 Dec) |
| M4 | about 32 | 5 | 29 Mar to 30 Apr 2027 (curator alpha) |
| M5 | about 28 | 6 | 3 May to 11 Jun 2027 |
| M6 | about 40 | 8 | 14 Jun to 6 Aug 2027 (1.0) |

Later milestones carry more slack: they include spikes whose outcome is unknown and the first
curator feedback. `/groom` recalculates the dates from the measured throughput after M1, and the
milestones on GitHub move with it.

**Re-estimated on 16 November 2026.** Work began on 11 November, and 20 tasks merged in the
first week against the 15 planned. M1's end is set by its lanes more than by review: after the
three pull requests in review, its longest lane (build and CI together) held nine tasks. With
the ci lane split off, M1 should end around 24 November; 27 November leaves slack. M2's 41
tasks take three to four weeks at 15 to 20 a week, and its M tasks have run larger than
planned (S tasks stay within 400 lines of non-test code, M tasks typically about 700), so they
take more review time; 18 December keeps it before the break. M3 to M6 stay as planned until
M1 closes.

**Re-estimated on 25 November 2026.** 20 tasks closed in the week of 9 November (from the 11th)
and 17 in the week of 16 November, but only 11 in the seven days to 24 November: the app's two
tasks, M1-26 and M1-27, changed about 2,350 and 1,790 lines of non-test code, and they ran one
after the other beside the Windows crash hunt (M1-46, M1-48). M1 has 11 tasks left, four in a row
in each of the build and ci lanes, so 27 November cannot hold: M1 should end between 1 and 3
December, and its date moves to 4 December. M2 has 48 tasks after this groom's splits, 59 with
M1's; at 17 to 18 a week that is 17 to 19 December, so 18 December stays. At the last seven
days' rate M2 would end after the break, in mid-January: if the week to 1 December closes fewer
than 15 tasks, the next groom moves M2 to 15 January and M3 to M6 by four weeks.

**Re-estimated on 30 November 2026.** Six tasks closed in the week of 23 November, and five in the
six days since the last groom (M1-33, M1-41, M1-38, M1-50 and M1-31), against the 15 that would have
held 18 December. The app's three large tasks took most of the review: M1-26 and M1-27 (merged on 23
and 24 November, about 2,350 and 1,790 lines of non-test code) and M1-50 (about 900), against a
task's 400. No M2 task started, though 13 were ready from 25 November and M2-06 was labelled to go
first. So, as the last groom set out, M2 moves to 15 January and M3 to M6 by four weeks. The
arithmetic agrees: M1 and M2 hold 57 open tasks; at the last two weeks' 11.5 a week, about 40 close
before the break and the rest by mid-January. M2's longest chain is seven tasks (M2-01 → M2-31 →
M2-14 → M2-15 → M2-16 → M2-17 → M2-30), so review, not the graph, sets its end. M3 could end in late
February if 11.5 a week holds; 12 March keeps three weeks of slack for the swing seen so far (17
tasks one week, 6 the next) and for M tasks that keep running at about twice their planned size. M1
keeps 4 December: seven tasks are left, all S except M1-28, and the only chain is M1-39 → M1-51,
though at last week's rate it would end about 9 December. If the two weeks to 13 December close
fewer than 20 tasks, the next groom moves M2 into February and M3 to M6 with it.

**Re-estimated on 2 December 2026 (review of 1 December).** M1-28 merged on 2 December; six M1
tasks are left, all S, and only M1-39 → M1-51 delivers an exit criterion (11). At last week's
rate they end about 9 December, so M1 moves to 11 December. The review adds twelve tasks to M2
(M2-51 to M2-62, eight of them S), which makes 62, 68 with M1's six; at the last two weeks' 11.5 a
week about 35 close before the break and the rest by late January, so M2 moves to 29 January
and M3 to M6 by two weeks. The fix tasks M2-51 to M2-58 go first: each is S except M2-57. The
check of 13 December still holds: fewer than 20 tasks closed in the two weeks moves M2 into
February. **Owner activities, dated:** send the IES requests M3-01 drafts by 18 December (they
take weeks to answer, so M3-01 is dispatched now, before M3); apply for SignPath code signing
(ADR 0009) by 18 December; the curator call after M1 in the week of 14 December.

**Re-estimated on 9 December 2026.** Twelve tasks closed in the week to 9 December (five in the
week before), nine of them M2's, the milestone's first: M2-06, M2-53, M2-01 and M2-42 opened the
library, path, wall and doc chains. M2 tasks still run larger than planned: M2-01 changed about
1,000 lines of non-test code against an M task's 700, M2-06 about 450. This groom gives IDs to four
follow-ups (M2-63 to M2-66), so M2 has 66 tasks, 57 open, 61 with M1's four. At the last two weeks'
8.5 a week about 20 close before the break and the rest by early February; at the nine days' 11 a
week, by late January. M2 keeps 29 January: the check of 13 December still decides, and 14 tasks
have closed since 30 November, so six more by then hold it. M2's longest chain by size is now the
gpu lane's, from M2-26 (in progress) through M2-44, M2-61, M2-27, M2-29 and M2-28 to M2-37. M1's
four tasks are all S and none has started: dispatched now, in their four lanes, they end by 11
December; otherwise M1 slips to the week of 14 December. **Owner activities, still due by 18
December:** the IES requests M3-01 drafts (M3-01 is ready and not started), SignPath, and the
curator call in the week of 14 December.

## Progress

Updated by `/groom`.

| Milestone | Done | Open | In progress | Notes |
| --- | --- | --- | --- | --- |
| M1 | 48 | 4 | 0 | 9 Dec: M1-28, M1-39 and M1-42 merged; left M1-40, M1-49, M1-51 and M1-52, all S, all ready and none started: dispatch them now to hold 11 December. E1.3 closed with its demo (cs-render's path-traced skeleton and lux report, #153). 30 Nov: M1-33, M1-41, M1-38, M1-50 (eight sample paintings) and M1-31 (the app's UI tests on lavapipe in CI) merged. 25 Nov: the walking skeleton runs in the app (M1-26, M1-27; [screenshot](product/screens/m1-walking-skeleton.png)); E1.4 closed with its demo ([Standard against the engine](product/screens/m1-first-light.png)) |
| M2 | 9 | 56 | 1 | 9 Dec: the first nine merged (M2-01, M2-06, M2-42, M2-51 to M2-56); M2-26 in progress; 16 ready. M2-63 to M2-66 added from the reviews of M2-06, M2-53 and M2-01; M2-63 goes between M2-22 and M2-38, which edit the same file, and M2-03 now waits for it. 30 Nov: none started; 15 ready. 25 Nov: M2-11, M2-20 and M2-25 split into M2-46 to M2-48 |
| M3 | 0 | 3 | 0 | 9 Dec: the three spikes are still not started; M3-01 must go now for the IES requests due 18 December. M3 is decomposed at about 70% of M2 (15% today). 25 Nov: its three spikes are ready |

## The task file

[`roadmap/tasks.toml`](roadmap/tasks.toml) holds labels, milestones, epics and the tasks of the
decomposed milestones. Each task has: `id` (`M2-07`), `epic`, `title`, `area` (a lane label),
`type`, `size`, `owner`, `blocked_by` (task IDs), `touches` (files and directories the task may
change), `goal`, `context`, `acceptance` (checks), `out_of_scope`, `verification` (commands), and
optionally `verification_visual` and, for size L, `design_note`.

- `python3 scripts/github-bootstrap.py --check` validates it: every field present, no cycles,
  spikes naming their record, L tasks with a design note, and tasks that may run in parallel not
  touching the same files.
- `--table M1` and `--graph M1` print the tables and graphs on this page.
- `--show M1-07` prints the issue body exactly as it will be created.
- Status lives on the issues, not in this file: the labels `in-progress`, `blocked` and
  `priority:high` (a ready task that `/dispatch` takes before the others).
- Without flags the script prints a dry run against GitHub; `--apply` creates what is missing.
