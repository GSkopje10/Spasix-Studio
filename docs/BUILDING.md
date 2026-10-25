# Building SpasiX Studio

## Easiest: let GitHub build it

Every push runs `.github/workflows/build.yml`, which builds the Windows app and uploads
`SpasiX-Studio-Windows` as a downloadable artifact. You don't need any tools installed.

## Building on your own Windows PC

1. Install **Visual Studio 2022 Community** with the *Desktop development with C++* workload.
2. Install **CMake** (3.22+) and **Git**.
3. In a terminal:

```bat
git clone https://github.com/GSkopje10/spasix-studio.git
cd spasix-studio
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

The app is at `build\app\SpasiXStudio_artefacts\Release\SpasiX Studio.exe`.
JUCE is downloaded automatically on the first configure.

## ASIO (lowest latency with the Focusrite driver)

The default build uses Windows Audio (WASAPI), which works with the Scarlett 4i4 out of the box.
For the lowest latency, build with ASIO:

1. Download the ASIO SDK from Steinberg's developer site and extract it.
2. Configure with:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DSPASIX_ENABLE_ASIO=ON -DSPASIX_ASIO_SDK_DIR=C:/path/to/asiosdk
```

Check the ASIO SDK's licence terms before distributing a build that includes it.

## Core engine only (any OS, no JUCE)

```sh
cmake -S . -B build -DSPASIX_BUILD_APP=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

## Licensing note

The app uses [JUCE](https://juce.com), which is dual-licensed: AGPLv3 or a commercial licence.
Personal use is fine either way. Before selling or distributing SpasiX Studio as closed-source
software, get a JUCE commercial licence (or publish the source under AGPLv3).
