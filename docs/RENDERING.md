# Rendering -- the GPU presenter

The game draws its picture as it always has: 8bpp palette indices in the frontbuffer, the HUD in
its own 8bpp layer (platform_sdl.c). Nothing about the simulation, rollback state, replays or
recordings depends on how that picture reaches the screen. This page is about that last step.

## Two presenters

| `[video] renderer` | what presents | notes |
|---|---|---|
| `accel` (default; `gpu` is the same) | the **GPU presenter** (`src/gpu_present.c`, sokol_gfx) | the 8bpp frame, the HUD layer and the palette go up as R8 / 256x1 textures; a shader colours, scales and shifts them |
| `sdl` | SDL's renderer, hardware | the path before the GPU presenter: the frame is converted to RGBA on the CPU (`chunky_to_rgba`) and copied |
| `software` | SDL's software renderer | CPU only |

`accel` falls back to SDL's renderer, said in the log as a `[gpu]` line, when:
- the build has no GPU presenter (iOS, Switch: `SWOS_GPU 0` in `src/sokol_config.h`);
- SDL gives no OpenGL window (SDL's dummy driver, used by every headless rig);
- the context (OpenGL 4.1 core, or GLES 3 / WebGL 2) cannot be made;
- the driver lacks a function sokol needs.

The fallback gets a window of its own: the one made for the presenter (its OpenGL flag, and the
attributes `GpuPresent_ConfigureWindow` set) is closed and a plain one opened with SDL's default
attributes (`platform_sdl.c`). Until 2026-11-21 SDL's renderer took the presenter's window as it
was: on a GLES-only handheld (PortMaster: Mali under KMSDRM, Rocknix and Knulli) its GLES2 context
was refused like the presenter's, its software renderer had no surface, and the game stopped at
start-up ("Couldn't find matching render driver"). Reproduced on a desktop with
`SDL_VIDEO_X11_FORCE_EGL=1 MESA_GL_VERSION_OVERRIDE=3.3 SDL_RENDER_DRIVER=opengles2`: before,
`opengles2` failed and the game fell to software; now it runs on `opengles2`.

Old SWOS.ini files say `renderer=accel`, which is how existing players get the GPU presenter
without changing anything.

## Backends (`src/sokol_config.h`)

| target | backend |
|---|---|
| Windows (Cygwin) | Direct3D 11 (`src/sokol_impl_d3d11.c`; `-ld3d11 -ldxgi -ldxguid`, Windows 10's own DLLs, HLSL compiled by its `d3dcompiler_47.dll`); `make WIN_GL=1` keeps OpenGL 4.1 core |
| Linux | OpenGL 4.1 core; entry points loaded through `SDL_GL_GetProcAddress` (`src/sokol_gl_loader.h`), so no GL library is linked |
| Linux on ARM (arm64, armhf: PortMaster, Raspberry Pi) | GLES 3, loaded the same way (since 2026-11-21: the handhelds and the Pi have GLES, not OpenGL 4.1, so the presenter never started there). `make GPU_GLES=1` gives any Linux build GLES (`GPU_GLES=0` takes it away): checked on a desktop under EGL (`SDL_VIDEO_X11_FORCE_EGL=1`), the presented frames read back |
| macOS | Metal (`src/sokol_impl_metal.m`, Objective-C with ARC; `-framework Metal QuartzCore Foundation`); `make MACOS_GL=1` keeps OpenGL 4.1 core |
| web | WebGL 2 (`-sMAX_WEBGL_VERSION=2`) |
| Android | GLES 3 (`GLESv3` in `packaging/mobile/CMakeLists.txt`) |
| iOS | Metal, as macOS (`src/sokol_impl_metal.m` in `packaging/mobile/CMakeLists.txt`; until 2026-11-08 SDL's renderer) |
| Switch | none yet: SDL's renderer |

The web build compiles it as well (`make WASM=1`): with a 4 MB stack (glslang's parser overran
Emscripten's 64 KB) and the compiler left out of Asyncify (`ASYNCIFY_REMOVE`: instrumented, the
browser's page process died mid-compile with no message; left out, the wasm is 24 -> 15 MB).
Proved in headless Chrome (the Retro TV preset) and on a Pixel 8 (it and crt-lottes-multipass on
Mali GLES), 2026-11-08.

The phone builds compile the shader compiler too: `packaging/mobile/CMakeLists.txt` reads the
Makefile's `SHADERCC_SRCS` list out of the Makefile itself, so the two cannot drift.

`src/sokol_impl.c` compiles sokol's implementation for GL. Metal and Direct3D 11 each have a file
that compiles it for their backend and gives the presenter one native interface
(`src/gpu_native.h`: the device, the window's swapchain, the frame's target, a capture, mipmaps).
`src/sokol_impl_d3d11.c`: a feature level 11.1 (else 11.0) device, a flip-model swapchain on
SDL's window (RGBA8, resized when the window is), `Present` at the frame's end, a capture through
a staging texture, and mipmaps through a helper texture (sokol's images cannot take
`GENERATE_MIPS`). Cygwin's SDL headers are its Unix ones, so the window's `HWND` is read from
`SDL_SysWMinfo`'s union by SDL's ABI. `src/sokol_impl_metal.m`, for Metal: the device, SDL's Metal view and its
`CAMetalLayer` (BGRA8, so the presenter's default colour format is BGRA8 there; vsync is the
layer's `displaySyncEnabled`), an autorelease pool a frame, the drawable for the screen pass
(sokol presents it at the pass's end and commits at `sg_commit`), and a capture: the drawable
blitted into a shared buffer on the frame's own command buffer before the pass ends, read after the
commit completes; mipmaps with a blit encoder. sokol itself is vendored in `third_party/sokol` (see its `OPENSWOS.md`: one
change, a double release when a Metal shader fails to compile).

## Shaders

`src/shaders/present.glsl` holds two programs:
- `present`: the picture and the HUD layer;
- `batch`: textured or coloured triangles for the overlays.

`scripts/gen_shaders.sh` runs sokol-shdc over it to give `src/shaders/present.glsl.h`, which is
committed so that no build needs the tool. The languages are `glsl410:glsl300es:metal_macos:metal_ios:metal_sim:hlsl5`.
sokol-shdc has no glsl330, which is why the desktop context is 4.1.

What the presenter reproduces from SDL's path, to the pixel:
- **the letterbox:** SDL2's logical-size rule (floor, centred), or stretch;
- **smooth scaling:** nearest-neighbour to a whole factor n, then linear resampling, done in one
  pass of four reads of the n-times picture;
- **the sub-pixel scroll:** quantised to 1/n of a source pixel, as `present_frame_copy` does;
- **the HUD layer:** unshifted, index 0 transparent;
- **the arcade's screens:** given as RGBA (ARGB8888 swizzled in the shader).

Checked against `--renderer=sdl` with `SWOS_PRESENT_CAPTURE`:
- at 1x and 3x, identical;
- fullscreen 3440x1440 with smooth scaling, within 1 level of rounding;
- with sharp scaling at a non-integer scale, one row at a texel boundary rounds the other way.

## Overlays: `include/gfx.h`

What is drawn over the picture works on either presenter through `gfx.h`:
- the weather and the flags (mods);
- the CRT mask;
- the phones' touch controls;
- the loading bar.

It offers textures, triangles, rectangles and lines, in two spaces:
- `GFX_SPACE_PICTURE`: the picture's own pixels, letterboxed or stretched as the picture is;
- `GFX_SPACE_OUTPUT`: the window's drawable pixels.

On SDL it maps onto SDL_Renderer; on the GPU presenter onto one streamed vertex buffer
(`GpuGfx_*`). New overlay drawing goes through `gfx.h`, never straight to SDL_Renderer, or it will
not show on the GPU presenter.

## Shaders from files: RetroArch's slang (the Retro TV mod)

The picture can go through a RetroArch **slang** preset (`.slangp`) -- OpenSWOS's own, or any of
libretro's -- on the GPU presenter (SDL's renderer has no shader stage: none there). RetroArch's
way, one file for every backend: `src/slang.c` reads the preset and its passes (`.slang`, Vulkan
GLSL with `#pragma stage` sections), **glslang** compiles each to SPIR-V on the player's machine,
and **SPIRV-Cross** reflects its uniforms and textures and translates it for the backend: GLSL
410, GLSL ES 300, Metal or HLSL (both libraries are submodules built by the Makefile: `SHADERCC`).
`src/gpu_slang.c` runs the passes: the game's picture, its HUD and the mods' picture-space
overlays drawn at the game's own size into `Original`; each pass into its own image (its scale
type, its format; mipmaps when the next asks), the last onto the screen in the picture's place,
then the window's overlays. Each pass gets what it reads -- Original, Source, earlier passes'
output, feedback, history, the preset's textures -- and its uniforms by meaning (MVP, the sizes,
FrameCount, the parameters). A last pass that reads its own last frame (its `PassFeedback`) is
drawn twice: into its image, the picture's size, for the next frame, and onto the screen -- the
same shader and inputs, so the same pixels.

Traps, each met: GL keeps render targets bottom up and slang takes the first row as the top, so
on GL every pass into an image (and Original) is drawn upside down; GL's blocks are real uniform
blocks bound to our own buffers (`SokolGl_*`), since sokol's GL uniforms take one type a block and
no `uint`; sRGB passes need `GL_FRAMEBUFFER_SRGB`; a preset value may carry a `#` comment. Metal
and HLSL bind by slot, not name, so every texture a pass declares needs one: a texture we do not
feed gets a slot past ours (`SLANG_MAX_TEXTURES` on), or SPIRV-Cross puts it at 0 over the one
that is there -- crt-guest-advanced's `OriginalHistory0` did (which is Original, slang's spec says;
now fed). On Metal, Original is drawn in the presenter's format (BGRA8), not RGBA8. Metal and GL
draw crt-royale's 12 passes the same, to 1 in 255 (2026-11-08, Apple M4 Pro); Direct3D 11 and GL
on one Windows machine (AMD 890M) crt-guest-advanced and the Retro TV preset to 1 in 255, royale
but for 8 pixels in 1.6 million (6 in 255: float rounding). A Metal or D3D compiler's warnings are
not logged, its errors are.

Choosing one: the **retrotv** mod (`src/mod_retrotv.c`, off by default) -- `[mod.retrotv] preset`
from its `shaders/` or the player's `Documents\SWOS\shaders` (a preset with its `.slang` files and
textures beside it, as RetroArch keeps them), `curvature` / `ntsc` setting the parameters of those
names. Its default, `openswos-tv.slangp`, is the tube's glass and our own composite-signal model
(no filter's code). For a run: `SWOS_SHADER=<preset>`; `SWOS_SHADER_PASSES=k` stops the chain at
pass k; `--slang-selftest=<preset>` compiles one for every backend. Until 2026-11-08 the curvature
and signal were a built-in pass (`[video] crt_curvature`, `crt_ntsc`): gone, the mod is it. The
mask / vignette / corners overlay (`[video] crt_mask` ...) is unchanged and works on both renderers.

## Captures

With the GPU presenter, F12, `SWOS_SCREENSHOT_INTERVAL` and `SWOS_DUMP_FRAMES` still convert the
frame on the CPU, only on the frames they capture. `SWOS_PRESENT_CAPTURE` reads the drawable back
(`glReadPixels`; on Metal and Direct3D 11, the copies described above).

## The light layer

`src/light_layer.c` (`include/light_layer.h`, SDL builds): a layer of light over the match's
picture, for mods (`ModApi_Light*`, include/mod_api.h) -- shadows, floodlights, a day turning to
night, a cloud passing. Two images the picture's size: SHADE, which the world is multiplied by
(white = as it is), and GLOW, added to it (black = nothing), per channel so light can have a
colour. Smooth, in true colour: no palette between the light and the screen, which is what a
palette table cannot do (256 colours have no darker twin for every green).

- **Where.** On the world only: drawn right after it with the same source rectangle (the sub-pixel
  scroll) and scaling, and under the HUD. On the GPU presenter two draws of the present program
  with a multiplying and an adding blend (`G.lightMul`, `G.lightAdd`) -- before a slang chain,
  which takes the lit picture as its Original, so retrotv and the rest go on top; on SDL's
  renderer two textures with `SDL_BLENDMODE_MOD` / `_ADD`. The captures (screenshots,
  `SWOS_SCREENSHOT_INTERVAL`, frame dumps) get it on the CPU (`Light_ApplyToArgb`), so a test's PNG
  is what the player saw. A pixel-filtered frame is lit too: the layer over it at its own size.
- **When.** Mods write it while a frame's sprites are drawn: `ModHooks_SpritesBegin` blanks it,
  `ModHooks_SpritesEnd` hands it to the presenters (a copy, under its own lock: the timer thread can
  present meanwhile). A frame no mod lit is not lit -- nothing more is drawn, the picture is byte
  for byte what it was. A replay's frame (.SRP, .HIL, the match's own) has no spritesBegin: its
  layer opens at spritesEnd, so what a mod lights there (night, a sky) shows in replays too.
- **Coordinates.** The picture's pixels: spriteDraw's x plus `_menu_draw_x_offset`;
  `ModApi_LightFromWorld` turns a pitch point into them.
- **The ground alone.** `Light_GroundKeep` keeps the pitch as drawn before a frame's first sprite, and
  `Light_SpriteOver` marks each sprite's pixels; while `ModApi_LightGroundOnly(1)` is on, pixels and
  ellipses skip whatever stands on the grass -- a puddle or a shadow is under the men, not over them.
- **The 3D view.** Its tilted pitch covers this picture, layer and all, so the floodlights mod writes
  nothing then and the view asks it for the light instead (`include/floodlights.h`): a small map of
  it over the ground, each figure in the light at his feet, one long shadow a light. Other mods: docs/MODS.md §39.
- **No cost unlit.** The ground is kept (`Light_GroundKeep`) only while a mod has lit a frame lately.
- Drawing only: nothing in it is match state, so online, replays and the rigs are untouched.
- `SWOS_MOD_PROFILE=1` prints what each mod's drawing costs a frame; `SWOS_MOD_MATCH_TEST=sandbox:<scene>`
  (`src/mod_sandbox.c`) photographs one moment of a match.
