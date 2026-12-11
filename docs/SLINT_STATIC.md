# The static Slint for OpenSWOS Setup on Windows

`openswos-setup.exe` (tools/swosdata) links Slint
**statically**: one .exe, no `slint_cpp.dll`, no VC++ redistributable. Slint's prebuilt Windows
SDK is a DLL, so the static one is built once from Slint's source and kept on the build machine
(`SLINT_STATIC_ROOT`). (Ported from SWOS United, 2026-12-11, where its DLC Manager links the same one.)

**Patch it first.** Slint 1.17 imports `SystemParametersInfoForDpi`, which Windows has only from
Windows 10 1607 on. Windows then refuses to start the setup on anything older ("The procedure entry
point SystemParametersInfoForDpi could not be located", reported on Windows 10 1511).
`tools/swosdata/patches/slint-1.17.1-windows-1511.patch` makes Slint look the function up at run
time instead, and keep its own default font size where it is missing. A static Slint built
without the patch builds a setup that only starts on Windows 10 1607 or later.

## The quick way

In an "x64 Native Tools Command Prompt for VS", in the OpenSWOS checkout, once:

```bat
scripts\build_slint_static.bat D:\dev\slint-static
```

It clones Slint 1.17.1 beside the install folder (`D:\dev\slint-static-src`; a second argument
names another, or an existing checkout at v1.17.1), applies the patch, configures, builds and
installs. Running it again is safe. Then set `SLINT_STATIC_ROOT` to the install folder, delete
`tools\swosdata\build_win_static` once, and build the setup as always.

The setup's build checks its .exe itself (`scripts\check_slint_imports.bat`): one that still
imports `SystemParametersInfoForDpi` is deleted and the build fails, saying what to do.

The rest of this page is what the script does, step by step.

## What you need (once)

- **Visual Studio** (2022 or 2026) with the "Desktop development with C++" workload.
- **CMake** 3.21 or later (Visual Studio's own is fine).
- **Rust** from https://rustup.rs, the default `stable-x86_64-pc-windows-msvc` toolchain.
- **Git**.

## Build it

In a "Developer Command Prompt for VS" (or "x64 Native Tools Command Prompt"). The paths are
examples; any folder works.

```bat
rem 1. Slint 1.17.1's source
git clone https://github.com/slint-ui/slint D:\dev\slint
cd /d D:\dev\slint
git checkout v1.17.1

rem 2. the patch (from the OpenSWOS checkout; --ignore-whitespace: git may have given the
rem    source Windows line ends, the patch has Unix ones)
git apply --ignore-whitespace C:\path\to\OpenSWOS\tools\swosdata\patches\slint-1.17.1-windows-1511.patch
git diff --stat
rem    -> internal/backends/winit/lib.rs changed

rem 3. configure: static, only what the setup uses
cmake -S . -B build-static -G "Visual Studio 17 2022" -A x64 ^
  -DBUILD_SHARED_LIBS=OFF ^
  -DSLINT_FEATURE_BACKEND_WINIT=ON -DSLINT_FEATURE_BACKEND_QT=OFF ^
  -DSLINT_FEATURE_RENDERER_FEMTOVG=ON -DSLINT_FEATURE_RENDERER_SOFTWARE=ON ^
  -DSLINT_FEATURE_RENDERER_SKIA=OFF ^
  -DSLINT_FEATURE_COMPILER=ON -DSLINT_FEATURE_INTERPRETER=OFF ^
  -DSLINT_FEATURE_ACCESSIBILITY=ON

rem 4. build (Rust compiles all of Slint: the first time takes a while)
cmake --build build-static --config Release

rem 5. install where the setup looks for it
cmake --install build-static --config Release --prefix D:\dev\slint-static
```

With Visual Studio 2026 the generator is `"Visual Studio 18 2026"`.

`D:\dev\slint-static\lib\slint_cpp.lib` must exist now.

## Build the setup with it

```bat
set SLINT_STATIC_ROOT=D:\dev\slint-static
tools\swosdata\build.bat static
```

(`scripts/build_dist.sh` / `build_installer.sh` run it the same way; `SLINT_STATIC_ROOT` must
be set for them too. Without it, build.bat looks in
`D:\Projects\GitHub\slint\install\windows-x64-static`.)
The setup's build tree (`build_win_static`)
remembers where Slint was: if `SLINT_STATIC_ROOT` points somewhere new, delete
`tools\swosdata\build_win_static` once.

## Check it

```bat
dumpbin /imports tools\swosdata\build_win_static\bin\Release\openswos-setup.exe | findstr ForDpi
```

It must not print `SystemParametersInfoForDpi`. (On Linux/WSL: `objdump -p <exe> | grep ForDpi`.)

## Already have a static Slint?

If your Slint checkout already has its `build-static` tree, apply the patch (step 2), then only
steps 4 and 5 are needed: the build tree's settings stay.

## A new Slint version

The patch is made for 1.17.1. A later Slint may not take it (or may no longer need it: check
`internal/backends/winit/lib.rs` for `SystemParametersInfoForDpi`). Update
`tools/swosdata/cmake/FetchSlint.cmake`'s `SD_SLINT_VERSION` and `scripts\build_slint_static.bat`'s
`SLINT_VERSION` with it, so the Linux and macOS builds use the same version.
