# webgpu-sdk

<h4 align="center">
  webgpu-sdk is a reusable WebGPU C/C++ SDK bundle for desktop and WASM.
</h4>

## Overview

`webgpu-sdk` packages:

- WebGPU backends under `external/`:
  `external/wgpu-native`, `external/dawn`, `external/emdawnwebgpu`, `external/emscripten`
- `glfw3webgpu` helper library as a first-class target
- Prebuilt release workflows for downstream engine/library consumption

## Features

- Cross-platform build workflows: Windows / Linux / macOS / WASM
- Release prebuilt bundles as GitHub Release assets
- `glfw3webgpu` shipped as independent library target (not inside examples)
- Vendored GLFW source in-repo (no default system GLFW assumption)
- Project layout rule: except `glfw3webgpu` and `examples`, dependencies live in `external/`

## GLFW Policy

Desktop build defaults to vendored GLFW source:

- `external/glfw/`

If you explicitly want system GLFW:

```bash
-DWEBGPU_USE_SYSTEM_GLFW=ON
```

## Build

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DWEBGPU_BACKEND=WGPU \
  -DWEBGPU_BUILD_FROM_SOURCE=OFF \
  -DWEBGPU_LINK_TYPE=STATIC \
  -DWEBGPU_BUILD_GLFW3WEBGPU=ON \
  -DWEBGPU_BUILD_EXAMPLES=ON

cmake --build build --config Release
```

### wgpu-native from source (patched)

With `-DWEBGPU_BACKEND=WGPU -DWEBGPU_BUILD_FROM_SOURCE=ON`, wgpu-native is built from source instead of downloaded.
The configure step does the following:

1. Fetches the wgpu-native tag `WGPU_VERSION` and the gfx-rs/wgpu tag it pins
   (`external/wgpu-native/wgpu-git-tag.txt`).
2. Applies the patches in `external/wgpu-native/patch/` to wgpu.
3. Builds with `cargo` using the Rust version in `external/wgpu-native/rust-toolchain.txt`.

Requirements: git, rustup with that toolchain installed, and libclang (for bindgen).

The build fails if any of these happens:
- a patch no longer applies;
- the wgpu-native tag pins another wgpu;
- cargo does not use the patched crates.

The release packages are built this way, so they carry the patches; the upstream wgpu-native release does not.

Each patch file starts with what it fixes and how it is checked. `tests/wgpu-native/` holds the regression checks,
built with `-DWEBGPU_BUILD_TESTS=ON` and run on WARP in CI.

When upgrading wgpu-native:
1. Update `WGPU_VERSION`, `wgpu-git-tag.txt` and, if needed, `rust-toolchain.txt` together.
2. Rebase every patch, or delete it once upstream has fixed the defect.
3. Keep its regression check passing.

### Dawn from source

With `-DWEBGPU_BACKEND=DAWN -DWEBGPU_BUILD_FROM_SOURCE=ON -DWEBGPU_LINK_TYPE=STATIC`, the configure step builds
[Dawn](https://dawn.googlesource.com/dawn) from source as one static library (`cmake/build_dawn.cmake`) and imports it
as the `webgpu` target. Dawn has no precompiled path, and no shared-library build.

- **Commit:** `external/dawn/dawn-commit.txt` pins `dfc836b2dea35488fd0488302b27cd47f0ffcec1`, the Dawn of Emscripten
  7.0.1's emdawnwebgpu port (Dawn release `v20261105.214757`, branch `chromium/8147`). Native and browser WebGPU thus
  share one generation, including immediates (`wgpuRenderPassEncoderSetImmediates`,
  `WGPUPipelineLayoutDescriptor.immediateSize`) and Tint's `requires immediate_address_space`.
- **Sources:** a shallow fetch of that commit, then of the eight dependencies this build uses, each at the commit
  Dawn pins as a submodule: abseil-cpp, SPIRV-Headers, SPIRV-Tools, Vulkan-Headers, Vulkan-Utility-Libraries and
  webgpu-headers, plus Jinja2 and MarkupSafe for Dawn's code generator. Dawn's own `tools/fetch_dawn_dependencies.py`
  would also clone DXC, protobuf, glslang, googletest and others, which this build does not use.
- **Backends:**
  - Windows: D3D12 and Vulkan;
  - Linux: Vulkan, with X11 and Wayland surfaces;
  - macOS: Metal.
  - D3D11, OpenGL, OpenGL ES and the Null backend are off.
- **D3D12 shaders** are compiled with FXC (`d3dcompiler_47.dll`). DXC is not built, so `ShaderF16` and the other
  features that need it are unavailable on D3D12.
- **Toolchain:** the source build uses the parent project's compiler (except with Visual Studio generators, which pass
  the toolset `-T` instead) and C/C++ flags, and its toolchain file and sysroot settings when set. The parent's flags,
  such as `-Werror`, also apply to Dawn. Changing any of them rebuilds Dawn.
- **Requirements:** git, Python 3 (Dawn generates its API sources with it), CMake 3.22+, and a C++20 compiler (MSVC
  19.41 / Visual Studio 2022 17.11 or later).
- **Build time:** on a 32-thread i9-13950HX with Ninja, about 8.5 minutes for the `/MT` library and 10 minutes for the
  `/MTd` one.

Options:

- `WEBGPU_DAWN_MSVC_DEBUG_RUNTIME` (MSVC, default `OFF`): also builds `webgpu_dawnd.lib` for programs on the `/MTd`
  runtime, besides `webgpu_dawn.lib` for `/MT`.
  - It is a Debug configuration with `/O2` and Dawn's assertions on, without debug information.
  - A Release configuration with `/MTd` is not possible. `ABSL_MSVC_STATIC_RUNTIME` picks the runtime by
    configuration (`MultiThreaded$<$<CONFIG:Debug>:Debug>`, abseil-cpp `CMakeLists.txt:64-65`), so abseil would get
    `/MT` inside an `/MTd` library.
- `DAWN_DIST_DIR`: where the result is placed. A configure with the same commit, script and options reuses it.

Settings that differ from Dawn's defaults, and why:

- **`ABSL_MSVC_STATIC_RUNTIME=ON`.** abseil sets its own MSVC runtime, `MultiThreadedDLL` unless this is on
  (abseil-cpp `CMakeLists.txt:61-67`). Without it, abseil's objects are `/MD` inside a `/MT` library, and every `/MT`
  link fails with LNK2038.
- **`DAWN_FORCE_SYSTEM_COMPONENT_LOAD=ON`.** Dawn then loads `d3dcompiler_47.dll` and `vulkan-1.dll` from System32.
  - Without it, Dawn loads them with `LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR`, from next to the program and from an empty
    path (Dawn `src/dawn/common/DynamicLib.cpp:90-97`, `src/dawn/native/Instance.cpp:333-341`). Windows rejects the
    empty path with error 87, so the system `vulkan-1.dll` is never found.
  - Without it, the build also copies the Windows SDK's `d3dcompiler_47.dll` next to the library, for the program to
    ship (Dawn `src/dawn/native/CMakeLists.txt:1108`).
  - Risk: Dawn notes that the system FXC "contains functionality and heap corruption bugs on older Windows versions"
    (Dawn `src/dawn/native/d3d/PlatformFunctions.cpp:106-110`).
- **Threads.** The library is imported directly, not through the `DawnConfig.cmake` Dawn installs. That file names
  `Threads::Threads` in the library's link interface without finding the Threads package, so a consumer that does
  not call `find_package(Threads)` first fails to configure. `external/dawn/CMakeLists.txt` finds Threads itself.
  This is a local correction of Dawn's output; Dawn is not patched.

Programs that link the library:

- **Windows:** need Windows 10 or later. Dawn links `onecore_apiset`, whose imports go through the
  `api-ms-win-core-*` API sets. Also link `user32` and `dxguid`, and use the `/MT` or `/MTd` runtime that matches
  `webgpu_dawn.lib` or `webgpu_dawnd.lib`.
  - The release library is built on the `windows-2022` image with MSVC 19.44.35230 (Visual Studio 2022 17.14), which
    CI checks. A static library links only with an MSVC no older than the one that built it, so programs need
    Visual Studio 2022 17.14 or later. v0.2.0's library was built with MSVC 19.52 (Visual Studio 2026) and needs that
    or later.
- **Linux:** link `pthread` and `dl`. The release library is built on Ubuntu 22.04 and needs glibc 2.35 or later.
- **macOS:** link the Cocoa, IOKit, Foundation, IOSurface, QuartzCore and Metal frameworks.
  - The release libraries are built on the `macos-15` (arm64) and `macos-15-intel` (x86_64) images and need
    macOS 15.0 or later, which CI checks on every object. The build does not set a deployment target, so the minimum
    follows the image's SDK. v0.2.0's arm64 library was built on macOS 26 and needs macOS 26.0 or later.
- **Everywhere:** `d3d12.dll`, `dxgi.dll`, `d3dcompiler_47.dll`, `vulkan-1.dll` and `libvulkan.so.1` are loaded at
  run time and are not linked.

The package carries:
- `include/` (with `webgpu/webgpu.h`);
- `lib/webgpu_dawn.lib` and `lib/webgpu_dawnd.lib`, or `lib/libwebgpu_dawn.a`;
- `licenses/dawn/`: the license of Dawn and of every dependency compiled into the library, plus `SOURCES.txt` with
  each repository and commit.

`tests/dawn/smoke.cpp` checks the build on each named backend: a compute shader with a dynamically offset uniform,
and a vertex + fragment pipeline, both read back.

To upgrade Dawn:
1. Change `dawn-commit.txt`. The dependency commits follow from Dawn's submodules.
2. Check that the list in `cmake/build_dawn.cmake` still covers every dependency the build uses, with its license
   file.
3. Keep `tests/dawn/smoke.cpp` passing.

### wgpu-native and Dawn

The wgpu-native option stays during the move of VRI's desktop WebGPU to Dawn. Once VRI on Dawn is verified and
released on Windows, Linux and macOS, the next webgpu-sdk release removes the wgpu-native option.

## Workflows

Per-platform CI build workflows:

- `.github/workflows/build_windows.yaml`
- `.github/workflows/build_linux.yaml`
- `.github/workflows/build_macos.yaml`
- `.github/workflows/build_wasm.yaml`

Patched wgpu-native source build: builds it on Windows, Linux (in manylinux_2_28) and macOS. Checks that the
patched library passes the regression checks on WARP while the upstream release fails them, and that it exports the
same `wgpu*` symbols as the upstream release:

- `.github/workflows/build_wgpu_native_source.yaml`

Dawn source build: builds Dawn on Windows (`/MT` and `/MTd`), Linux and macOS (arm64 and x86_64), and runs
`tests/dawn/smoke.cpp` on each runner's adapter, none of them a hardware GPU:
- Windows: D3D12 on WARP (`Microsoft Basic Render Driver`);
- Linux: Vulkan on Mesa's lavapipe (`llvmpipe`);
- macOS: Metal on the virtual machine's `Apple Paravirtual device`.

- `.github/workflows/build_dawn.yaml`

The release publishes the Dawn packages as `webgpu-sdk-dawn-prebuilt-<version>-<platform>.zip`, beside the
wgpu-native ones (`webgpu-sdk-prebuilt-<version>-<platform>.zip`).

The WASM workflows pin emsdk to 7.0.0, the Emscripten VRI and Vultra build their web targets with. Changing it
is a deliberate upgrade. Before raising it, fix the vendored `external/emscripten-glfw3`: its
`src/cpp/emscripten/glfw3/Window.cpp` uses `std::round` and `std::floor` without including `<cmath>`, which newer
Emscripten rejects.

Prebuilt release workflow:

- `.github/workflows/release_prebuilt.yaml`

## Acknowledgements

- [WebGPU-distribution](https://github.com/eliemichel/WebGPU-distribution)

## License

MIT
