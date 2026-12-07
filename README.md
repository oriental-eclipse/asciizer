# asciizer

A cross-platform ISO C11 command-line engine for converting static images and animated media into colored ASCII art, storing them in a structured binary container (`.asca`), rasterizing them to `.bmp` and `.gif`, and playing them back in native Linux and Windows terminals.

Most terminal ASCII converters couple image processing directly to `stdout`, making it impossible to archive colored animations, re-export frames without the original source media, or run cleanly across Linux and Windows without wrapper scripts. `asciizer` separates media decoding, image processing, ASCII/color quantization, binary serialization, software font rasterization, and terminal playback into isolated modules with strict error propagation and deterministic resource cleanup.

This project was originally inspired by [ascii-view](https://github.com/gouwsxander/ascii-view) by Xander Gouws, which demonstrated how clean area-averaging, HSV color separation, and Sobel edge glyph substitution can look in C. `asciizer` builds on those core ideas while re-architecting the entire pipeline for strict memory safety, cross-platform Linux/Windows portability, constant-memory video streaming, pure-C11 raster exports, and decoupled terminal playback.

---

## Table of Contents

1. [Capabilities](#capabilities)
2. [Architecture and Pipeline](#architecture-and-pipeline)
3. [How Each Stage Works](#how-each-stage-works)
   - [Media Ingestion and Streaming](#1-media-ingestion-and-streaming)
   - [Image Processing and ASCII Conversion](#2-image-processing-and-ascii-conversion)
   - [The .asca Container](#3-the-asca-container)
   - [Software Rasterizer and Visual Exporters](#4-software-rasterizer-and-visual-exporters)
   - [Terminal Player and OS Abstraction Layer](#5-terminal-player-and-os-abstraction-layer)
4. [Command-Line Reference](#command-line-reference)
5. [Building](#building)
6. [Usage Examples](#usage-examples)
7. [Testing, Profiling, and Benchmarks](#testing-profiling-and-benchmarks)
8. [Comparison With Similar Tools](#comparison-with-similar-tools)
9. [Project Structure](#project-structure)

---

## Capabilities

- **Supported Inputs:** `.jpg`, `.jpeg`, `.png`, animated `.gif`, `.mp4`, and previously generated `.asca` files.
- **Supported Outputs:** `.asca` (static or animated), uncompressed 24-bit `.bmp`, and animated GIF89a `.gif`.
- **Decoupled Transcoding:** Export `.bmp` (single frame or `--frame <N>`) or `.gif` directly from an `.asca` file without needing the original image or video.
- **Color Modes:** 24-bit RGB888 truecolor or 8-bit xterm-256 indexed quantization.
- **Edge-Aware Glyphs:** Optional 3x3 Sobel convolution that replaces density characters with directional strokes (`|`, `/`, `_`, `\`) along high-gradient edges.
- **Terminal Playback (`-d`):** Auto-detects static vs. animated `.asca`, spawns an auto-sized dedicated console window on Windows and GUI Linux (with automatic inline fallback), and plays animations with delta-color ANSI buffering and drift-compensated frame timing.
- **Zero-Install Portability:** All non-MP4 features compile into a single ~250 KB native binary with zero runtime dependencies. For `.mp4` inputs, `asciizer` checks its own executable directory for `ffmpeg` before falling back to `PATH`.
- **Minimal External Code:** Only a single public-domain header (`stb_image.h`) is vendored for JPEG/PNG/GIF decoding. Everything else, CLI parser, downscaler, Sobel filter, HSV/xterm-256 math, `.asca` codec, 8x16 bitmap font rasterizer, 24-bit BMP writer, GIF89a LZW encoder, terminal player, and Win32/POSIX OS layer, is written from scratch in ISO C11.

---

## Architecture and Pipeline

`asciizer` operates in three mutually exclusive top-level modes: **Convert** (`-i` / `-o`), **Display** (`-d`), and **Inspect** (`--inspect`).

```text
[Input: JPG / PNG / GIF / MP4]
        |
        v
[1. Media Streamer (media_io.c)]
        |  Yields one RGB24 frame + delay_ms at a time (reused buffer)
        v
[2. Image Processor (image.c)]
        |  Alpha composite -> Area-avg downscale -> Rec. 709 luma -> 3x3 Sobel
        v
[3. ASCII & Color Engine (ascii.c)]
        |  HSV value separation -> Density/edge glyph -> RGB888 or xterm-256
        |  Produces unified AsciiFrame (width x height cells)
        v
[4. Output Router (main.c)] <-------------- [Existing .asca Reader (asca_format.c)]
        |
        +---> .asca Binary Writer (streaming, fseek header backpatch on finish)
        |
        +---> 8x16 Software Rasterizer (rasterizer.c + font8x16.h)
        |        +---> 24-bit Uncompressed BMP Writer (bmp_writer.c)
        |        +---> Pure-C11 GIF89a LZW + Dirty-Rect Writer (gif_writer.c)
        |
        +---> Terminal Player (-d mode, player.c + platform_posix.c / platform_win32.c)
                 Auto-sized window -> Delta-ANSI encoder -> Drift-compensated loop
```

### Memory and Error Discipline

- Every module returns an explicit `AppStatus` enum code rather than silently continuing after partial failures.
- All dynamic allocations flow through single-exit `goto cleanup;` blocks with idempotent teardown helpers (`imageFreeRgb`, `asciiFreeFrame`, `ascaWriterAbort`, `gifWriterAbort`, `mediaStreamClose`).
- Every width/height multiplication and byte-stride calculation is overflow-checked against `SIZE_MAX`, `UINT32_MAX`, and `MAX_GRID_DIM` (`4096`) before allocation.
- Third-party `stb_image.h` is isolated in `src/third_party_impl.c` so the entire first-party codebase compiles cleanly under `-std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`.

---

## How Each Stage Works

### 1. Media Ingestion and Streaming

All raster inputs share a single pull-based `MediaStream` interface (`include/media_io.h`, `src/media_io.c`) that yields one `RgbImage` frame and its millisecond delay per call while reusing the same heap buffer across frames.

- **Static Images (`.jpg`, `.jpeg`, `.png`):** Decoded via `stbi_load()`. Inputs with 1, 2, 3, or 4 channels are normalized immediately to tightly packed 3-channel RGB24. Transparent or semi-transparent pixels (2-channel gray+alpha or 4-channel RGBA) are alpha-composited against `--bg` using exact rounded integer arithmetic before any luminance or color calculation:

```c
blended = (src * alpha + bg * (255 - alpha) + 127) / 255;
```

- **Animated GIFs (`.gif`):** Loaded into memory and decoded with `stbi_load_gif_from_memory()`, which handles GIF disposal methods and yields full RGBA frames alongside per-frame delays. If `-r <fps>` is omitted, original per-frame GIF timings are preserved (normalizing invalid `<= 0 ms` delays to `100 ms`). If `-r <fps>` is explicitly passed, the decoder resamples along the GIF's cumulative timeline at fixed `1000.0 / fps` steps.
- **MP4 Video (`.mp4`):** Rather than linking heavy `libav*` DLL chains that break portable Windows cross-builds, `asciizer` drives `ffmpeg` directly through shell-free OS pipes (`fork` + `execvp` + `pipe` on Linux; `CreateProcessW` + `CreatePipe` with proper Windows command-line argument quoting and `CREATE_NO_WINDOW` on Windows).
  - **Executable-Directory-First Lookup:** `platformFindFfmpeg()` checks for `ffmpeg` / `ffmpeg.exe` beside the running `asciizer` binary first, then falls back to `PATH`. Dropping `ffmpeg.exe` next to `asciizer.exe` makes `.mp4` work with zero system setup.
  - **No `ffprobe` Needed:** Before decoding, `asciizer` runs `ffmpeg -hide_banner -i <input>`, captures `stderr`, and parses the primary `Stream #...: Video:` line to extract source `WxH` dimensions.
  - **Constant-Memory Raw Pipe:** Spawns `ffmpeg -v error -i <input> -vf fps=<rate> -f rawvideo -pix_fmt rgb24 pipe:1`. FFmpeg handles codec decoding (H.264, HEVC, VP9, AV1), B-frame reordering, and variable-framerate resampling; `asciizer` reads exactly `srcW * srcH * 3` bytes per frame into one pre-allocated `RgbImage` buffer and overwrites it on the next iteration.

---

### 2. Image Processing and ASCII Conversion

#### Target Grid Sizing and Aspect Correction

Terminal and bitmap glyphs are taller than they are wide (the embedded `8x16` font has a `2:1` height-to-width ratio). Ignoring this stretches output vertically by 2x. `imageComputeTargetSize()` accounts for `--char-ratio` (`c`, default `2.0`):

- **`-w` only (default `80`):**
  `dstH = round(dstW * (srcH / srcW) / charRatio)`
- **`-h` only:**
  `dstW = round(dstH * (srcW / srcH) * charRatio)`
- **Both `-w` and `-h`:**
  Used verbatim (exact target dimensions).
- **`-s <factor>` (mutually exclusive with `-w` / `-h`):**
  `dstW = round(srcW * scale)`, `dstH = round((srcH * scale) / charRatio)`

All computed dimensions are clamped to `[1, 4096]` so extreme aspect ratios (e.g., `1000x2` banners or `1x1` images) never truncate to zero.

#### Box-Filter Area-Averaging Downscaler

Nearest-neighbor sampling introduces severe moire and loses thin lines when shrinking 1080p or 4K inputs down to an 80-column grid. `imageResizeArea()` partitions the source image into exact rectangular spans for every destination cell `(dx, dy)`:

```text
x0 = floor(dx * srcW / dstW)
x1 = max(x0 + 1, floor((dx + 1) * srcW / dstW))
y0 = floor(dy * srcH / dstH)
y1 = max(y0 + 1, floor((dy + 1) * srcH / dstH))
```

Every pixel inside `[x0, x1) x [y0, y1)` is summed into 64-bit integer accumulators (`uint64_t sumR, sumG, sumB`) and rounded to the nearest byte via `(sum + count / 2) / count`. Integer math keeps the loop fast and eliminates floating-point accumulation drift.

#### Rec. 709 Grayscale Luminance

Each downscaled cell's perceptual brightness is computed in single-precision `float` using ITU-R BT.709 coefficients normalized to `[0.0, 1.0]`:

```text
Y = (0.2126 * R + 0.7152 * G + 0.0722 * B) / 255.0
```

#### 3x3 Sobel Edge Detection

When `-e <threshold>` is below `4.0` (the default `4.0` skips the Sobel pass entirely), `imageComputeSobel()` convolves every interior cell `(1 <= x < W - 1, 1 <= y < H - 1)` using signed `int` coordinates with the horizontal and vertical 3x3 Sobel kernels:

```text
      [ -1   0  +1 ]            [ -1  -2  -1 ]
Gx =  [ -2   0  +2 ]      Gy =  [  0   0   0 ]
      [ -1   0  +1 ]            [ +1  +2  +1 ]
```

Instead of calling `sqrtf()` on every cell, the engine compares squared magnitude directly:

```text
M^2 = Gx^2 + Gy^2 >= threshold^2
```

Only cells passing the threshold evaluate `theta = atan2f(Gy, Gx) * (180 / pi)`, normalized into `[0, 180)` degrees, and substitute a directional stroke aligned perpendicular to the gradient vector:

| Gradient Angle `theta` | Edge Orientation | Substituted Glyph |
| :--- | :--- | :---: |
| `[0, 22.5)` or `[157.5, 180)` | Vertical edge (horizontal gradient) | `\|` |
| `[22.5, 67.5)` | Diagonal edge | `/` |
| `[67.5, 112.5)` | Horizontal edge (vertical gradient) | `_` |
| `[112.5, 157.5)` | Anti-diagonal edge | `\` |

#### Character Ramp Mapping and HSV Color Separation

For non-edge cells, luminance `Y` indexes directly into the brightness-ordered character ramp (default `" .-=+*x#$&X@"`, customizable via `--charset`):

```c
idx = clamp(round(Y * (rampLen - 1)), 0, rampLen - 1);
```

To prevent dark regions from becoming unreadable on dark backgrounds, `asciiConvertFrame()` separates luminance from color via HSV conversion:

1. Convert the downscaled cell's RGB to `(H, S, V)`.
2. Let the ASCII character density carry the brightness information (`Y`).
3. Normalize `V = 1.0` (while keeping `H` and `S` intact, or zeroing pure black `V == 0`) and convert back to RGB.

This keeps dim reds, blues, and greens visually distinct instead of crushing them into near-black glyphs.

#### 24-Bit Truecolor vs. 8-Bit xterm-256 Quantization

- **24-bit mode (`-b 24`):** Stores the full `(R, G, B)` triple per cell.
- **8-bit mode (`-b 8`):** Maps `(R, G, B)` in O(1) time to the closest index in the standard xterm-256 palette by evaluating two candidates and picking the smaller squared Euclidean error (`dR^2 + dG^2 + dB^2`):
  1. The 6x6x6 color cube (indices `16..231`, channel steps `{0, 95, 135, 175, 215, 255}`).
  2. The 24-step neutral grayscale ramp (indices `232..255`, intensity `8 + 10 * k`).

Including the 24-step grayscale ramp avoids the muddy greenish/magenta tint that naive RGB332 quantization produces on monochrome shadows.

---

### 3. The `.asca` Container

`.asca` (ASCII Art Container, version 1) is the native binary format used by `asciizer` to archive static ASCII art and multi-frame ASCII animations without losing color fidelity, grid geometry, or per-frame timing.

At a high level, an `.asca` file consists of:

- A fixed little-endian binary header encoding magic bytes (`ASCA`), format version, static/animated and color-depth flags, grid dimensions, frame count, target FPS, background RGB, and font aspect hint.
- An optional 256-entry RGB palette block when custom 8-bit palettes are used.
- A sequence of fixed-stride frames, each carrying a per-frame millisecond delay and tightly packed row-major ASCII cells (2 bytes/cell in 8-bit mode, 4 bytes/cell in 24-bit mode).

Because every frame has a constant byte stride, `asca_format.c` supports O(1) random frame seeking (used by `--frame <N>` extraction and `--loop` playback), streaming unknown-length MP4 encodes by backpatching `frameCount` at offset `0` on close, and strict file-size integrity checks in `--inspect`.

The complete binary layout, byte-packing rules, and compatibility notes will be published separately:
**[ASCA Format Specification Repository](https://example.com/)**

---

### 4. Software Rasterizer and Visual Exporters

ASCII grids cannot be viewed directly in standard image viewers or shared on platforms without monospace ANSI support. `asciizer` includes a self-contained software text rasterizer (`include/font8x16.h`, `src/rasterizer.c`) with zero FreeType or system-font dependencies.

#### Embedded 8x16 Bitmap Font and Rasterizer

- `include/font8x16.h` embeds all 95 printable ASCII glyphs (`0x20` to `0x7E`) as `8x16` monochrome bitmasks (1 byte per scanline, MSB = leftmost pixel, ~1.5 KB total).
- Directional Sobel glyphs (`|`, `/`, `_`, `\`) span the full glyph cell so adjacent edge strokes connect visually across rows and columns.
- Each grid of `W x H` cells renders into an RGB24 pixel canvas of `(W * 8) x (H * 16)` pixels. Foreground bits take the cell's RGB color (expanded from the xterm-256 or custom palette if the source was 8-bit); background bits take `--bg` (or the `.asca` header's `bgRgb`).
- For animated exports, `rasterizeAllocCanvas()` allocates the pixel canvas once and `rasterizeFrameInto()` rewrites it in place every frame.

#### 24-Bit Uncompressed BMP Writer (`src/bmp_writer.c`)

- Writes a standard 14-byte `BITMAPFILEHEADER` and 40-byte `BITMAPINFOHEADER` using explicit little-endian byte packing (zero struct-padding assumptions).
- Converts RGB scanlines to bottom-up BGR order, zero-pads each row to a 4-byte multiple (`(width * 3 + 3) & ~3`), and enforces BMP's 32-bit file-size limit before opening the output file.

#### Pure ISO C11 GIF89a Exporter (`src/gif_writer.c`)

Rather than relying on C++-only header libraries, `asciizer` implements its own strict-C11 GIF89a encoder:

- **Global Color Table:** Reserves palette index `0` for the exact `--bg` color and populates indices `1..255` from the xterm-256 table so backgrounds match pixel-for-pixel without quantization noise.
- **Infinite Looping:** Emits the 19-byte `NETSCAPE2.0` Application Extension block with loop count `0` so exported GIFs loop continuously in browsers and viewers.
- **Dirty-Rectangle Delta Framing:** Keeps two indexed frame buffers (`currIdx` and `prevIdx`), computes the tightest bounding box `(rectX, rectY, rectW, rectH)` of pixels that changed since the previous frame, and encodes only that sub-rectangle with GIF disposal method `1` (keep previous canvas). Static regions between frames cost near-zero bytes.
- **Variable-Width LZW Compression:** Encodes each dirty rectangle with an open-addressed 8,192-slot hash table using generation counters for O(1) dictionary resets (`LZW_CLEAR_CODE` when hitting the 12-bit / 4,096-code limit), dynamically widening emitted codes from 9 through 12 bits and packing output into 255-byte GIF sub-blocks.

---

### 5. Terminal Player and OS Abstraction Layer

Terminal rendering, process spawning, high-resolution clocks, and signal handling are isolated behind `include/platform.h` with two clean backends (`src/platform_posix.c` and `src/platform_win32.c`).

#### Single-Buffer Delta-Color ANSI Encoding (`src/player.c`)

Printing cell-by-cell with `printf()` causes heavy syscall overhead and visible tearing at 15-30 FPS. Instead, `player.c` pre-allocates one frame-sized byte buffer:

- Tracks the previously emitted color (`lastR, lastG, lastB` in 24-bit mode or `lastIdx` in 8-bit mode) and omits redundant `\x1b[38;2;R;G;Bm` or `\x1b[38;5;Nm` sequences across runs of identical colors.
- Formats channel integers (`0..255`) with an inline ASCII digit emitter instead of `snprintf()` inside the inner loop.
- Flushes each complete frame to `stdout` in a single `fwrite()` call prefixed by cursor-home (`\x1b[H`).

#### Auto-Sized Dedicated Display Window

When invoked interactively with `-d <file.asca>`, `asciizer` opens a dedicated terminal window sized to fit the `.asca` grid instead of mangling the caller's shell scrollback:

- **Windows (`platform_win32.c`):** Relaunches itself under `conhost.exe` with `ASCIIZER_WINDOW_CHILD=1` (explicitly targeting `conhost` so Win32 resize and font APIs work reliably even when Windows Terminal is the system default, while enabling `ENABLE_VIRTUAL_TERMINAL_PROCESSING` and UTF-8 for full 24-bit color). It steps the `Consolas` font height (`16 -> 14 -> 12 -> 10 -> 8 -> 6` px) until the grid fits inside `GetLargestConsoleWindowSize()`, sets the screen buffer and window to exact `cols x rows` (capped at `320x120`, zero scrollbars), and holds the final static/finite frame until any key is pressed.
- **Linux (`platform_posix.c`):** When `DISPLAY` or `WAYLAND_DISPLAY` is active, detects the first available terminal emulator (`kitty`, `alacritty`, `gnome-terminal`, `xfce4-terminal`, or `xterm` with `-bg black -fg white`) and launches it at `<cols>x<rows>` (capped at `240x80`). In headless SSH or non-GUI environments, it falls back seamlessly to inline rendering in the current terminal.
- **Inline Override and Clipping:** Setting `ASCIIZER_INLINE=1` (or redirecting/piping `stdout`) skips spawning a popup window. Whenever a grid still exceeds the terminal viewport, `player.c` clips rows and columns cleanly rather than letting lines wrap.

#### Drift-Compensated Timing and Clean Teardown

- **Timing:** Measures actual frame decode + ANSI build + `fwrite()` duration (`clock_gettime(CLOCK_MONOTONIC)` on POSIX; `QueryPerformanceCounter` + `timeBeginPeriod(1)` on Windows to override Windows' default 15.6 ms `Sleep()` tick) and sleeps only for the remaining budget `delayMs - elapsed`.
- **Signal Safety:** Installs `SIGINT`/`SIGTERM` handlers (`sigaction` on POSIX, `SetConsoleCtrlHandler` on Windows) that flip a `volatile sig_atomic_t` stop flag. Interrupting an infinite `--loop 0` animation exits cleanly through `cleanup:`, restoring the cursor (`\x1b[?25h`), text attributes (`\x1b[0m`), alternate screen buffer (`\x1b[?1049l`), timer period, and original Win32 console mode before returning exit code `5`.

---

## Command-Line Reference

```text
asciizer -i <input> -o <output> [OPTIONS]   Convert media -> .asca/.bmp/.gif OR .asca -> .bmp/.gif
asciizer -d <file.asca> [DISPLAY OPTIONS]   Display/play an .asca file (auto-detects static/animated)
asciizer --inspect <file.asca>              Validate header & byte integrity and print metadata
asciizer --help | -?                        Print usage summary and exit 0
```

*Note: `-h` is reserved for grid height; help is always `--help` or `-?`.*

### Options

| Short | Long | Type / Default | Mode | Description |
| :--- | :--- | :--- | :--- | :--- |
| `-i` | `--input` | `path` | Convert | Source file (`.jpg`, `.jpeg`, `.png`, `.gif`, `.mp4`, or `.asca`). |
| `-o` | `--output` | `path` | Convert | Destination file (`.asca`, `.bmp`, or `.gif`). Format is inferred from extension unless `-f` is given. |
| `-f` | `--format` | `asca\|bmp\|gif` | Convert | Explicit output format override. |
| `-w` | `--width` | `uint16` (`80`) | Convert | Target grid width in ASCII columns (`1..4096`). Mutually exclusive with `-s`. |
| `-h` | `--height` | `uint16` (auto) | Convert | Target grid height in ASCII rows (`1..4096`). Auto aspect-locked if omitted. |
| `-s` | `--scale` | `float` | Convert | Fractional downscale factor (e.g., `0.25`), mutually exclusive with `-w` / `-h`. |
| `-r` | `--fps` | `float` (`15.0`) | Convert / Display | Target FPS for `.mp4` / resampled `.gif` inputs; overrides playback FPS in `-d` mode. |
| `-b` | `--bpp` | `8\|24` (`24`) | Convert | Color depth: `8` (xterm-256 indexed) or `24` (RGB888 truecolor). |
| `-e` | `--edge` | `float` (`4.0`) | Convert | Sobel edge threshold in `[0.0, 4.0]`; `4.0` disables edge detection. |
| `-c` | `--char-ratio` | `float` (`2.0`) | Convert | Font height-to-width ratio correction (`2.0` for 8x16, `1.0` for 8x8). |
| — | `--bg`, `--background` | `RRGGBB` (`000000`) | Convert | Hex background color for alpha compositing and `.bmp` / `.gif` rasterization. |
| — | `--charset`, `--ramp` | `string` | Convert | Custom dark-to-bright ASCII ramp (at least 2 printable chars; default `" .-=+*x#$&X@"`). |
| — | `--frame` | `uint32` (`0`) | Convert | Required frame index when exporting an animated `.asca`, `.gif`, or `.mp4` to static `.bmp`. |
| `-d` | `--display` | `path` | Display | Renders a static or animated `.asca` file to the terminal. |
| — | `--loop` | `int` (`0`) | Display | Loop count for animated `-d` playback (`0` = infinite until `Ctrl+C`; `N > 0` plays `N` times). |
| — | `--inspect` | `path` | Inspect | Checks header validity and exact byte length of an `.asca` file and prints metadata. |

### Environment Variables

- `ASCIIZER_INLINE=1`: Forces `-d` to render directly inside the current terminal without launching a separate resized window.

### Standardized Exit Codes

Every CLI parsing error, corrupt file, allocation failure, subprocess error, and user interrupt maps to a deterministic exit code:

| Exit Code | Enum | Meaning |
| :---: | :--- | :--- |
| `0` | `APP_OK` | Operation completed cleanly. |
| `1` | `APP_ERR_CLI` | Invalid arguments, conflicting flags, out-of-range parameters, or missing `--frame` on animated-to-BMP export. |
| `2` | `APP_ERR_IO` | Missing file, permission error, malformed JPG/PNG/GIF, or corrupt/truncated `.asca` header or payload. |
| `3` | `APP_ERR_MEM` | Heap allocation failure or dimension/buffer size overflow. |
| `4` | `APP_ERR_FFMPEG` | `ffmpeg` executable missing/unrunnable, no video stream found (e.g., audio-only MP4), or broken decode pipe. |
| `5` | `APP_ERR_INTERRUPT` | Playback cleanly interrupted via `SIGINT` / `SIGTERM` / console close event. |

---

## Building

### Prerequisites

- **Linux / WSL2:** GCC or Clang (C11), CMake `>= 3.16`, Make or Ninja.
- **Optional (Windows cross-build from Linux/WSL2):** `mingw-w64` (`x86_64-w64-mingw32-gcc`).
- **Optional (testing & MP4 inputs):** `ffmpeg`, `valgrind`, `python3`, `time`.

On Ubuntu / Debian / WSL2:

```bash
sudo apt update && sudo apt install -y \
  build-essential cmake mingw-w64 ffmpeg valgrind time python3
```

### Linux Builds

```bash
# Debug build with AddressSanitizer + UndefinedBehaviorSanitizer
cmake -B build-linux -DCMAKE_BUILD_TYPE=Debug
cmake --build build-linux -j

# Optimized Release build (-O3 -DNDEBUG)
cmake -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j

# Valgrind / Profiling build (-O2 -g, without ASan shadow memory conflict)
cmake -B build-valgrind -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-valgrind -j
```

### Windows x86_64 Cross-Build (from Linux / WSL2)

```bash
cmake -B build-win \
  -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-win -j
```

This produces a standalone `build-win/asciizer.exe` linked only against standard Win32 system libraries (`kernel32`, `winmm`).

### Native Windows Build (MSVC or MinGW)

```powershell
cmake -B build-win -DCMAKE_BUILD_TYPE=Release
cmake --build build-win --config Release
```

---

## Usage Examples

### Static Image Workflows

```bash
# Convert a photo to 24-bit truecolor .asca (120 columns wide, Sobel edges enabled)
./build-release/asciizer -i photo.jpg -o photo.asca -w 120 -e 1.5 -b 24

# Convert a transparent PNG directly to a 24-bit ASCII BMP on a dark slate background
./build-release/asciizer -i logo.png -o logo_ascii.bmp -w 100 --bg 1A1B26 -b 24

# Convert to 8-bit xterm-256 with a custom minimal ramp
./build-release/asciizer -i portrait.png -o portrait8.asca -w 80 -b 8 --charset " .:-=+*#%@"
```

### Animated GIF and MP4 Workflows

```bash
# Stream an MP4 at 15 FPS into an animated 24-bit .asca (handles spaces in filenames safely)
./build-release/asciizer -i "my clip (1).mp4" -o clip.asca -w 100 -r 15 -e 1.5 -b 24

# Export an animated .asca to a looping GIF89a (no original MP4 required)
./build-release/asciizer -i clip.asca -o clip_ascii.gif

# Resample an animated GIF directly into an 8-bit ASCII GIF at 12 FPS
./build-release/asciizer -i anim.gif -o anim_ascii.gif -w 80 -r 12 -b 8

# Extract frame #10 from an animated .asca or .mp4 directly to a static .bmp
./build-release/asciizer -i clip.asca -o frame10.bmp --frame 10
```

### Terminal Playback and Inspection

```bash
# Inspect header metadata and verify exact byte integrity of an .asca file
./build-release/asciizer --inspect clip.asca

# Play static or animated .asca in an auto-sized window (loops infinitely by default)
./build-release/asciizer -d clip.asca

# Play exactly 2 loops at an overridden playback rate of 24 FPS
./build-release/asciizer -d clip.asca --loop 2 -r 24

# Force inline playback inside the current terminal
ASCIIZER_INLINE=1 ./build-release/asciizer -d photo.asca
```

---

## Testing, Profiling, and Benchmarks

Two automated scripts verify correctness, malformed-input resilience, memory safety, and runtime performance:

```bash
./tests/run_tests.sh
./tests/run_stress_profile.sh
```

### Automated Regression and Memory Safety Suite (`tests/run_tests.sh`)

97 automated test cases verified with **97 passed, 0 failed**:

- **Valid Pipelines & Cross-Platform Interop (16 cases):** `1x1` PNG, extreme `1000x2` aspect ratio PNG, semi-transparent RGBA PNG with custom `--bg`, JPG, resampled animated GIF, MP4 with spaces/parentheses in the filename, `.asca -> .gif`, `--frame` extraction, piped `-d`, and cross-verification where `asciizer.exe` (Windows) inspects and exports `.asca` files created on Linux.
- **CLI Validation ,  Exit Code `1` (18 cases):** Missing arguments, unknown flags, conflicting `-w`/`-s`, out-of-bounds width/bpp/edge/fps, invalid hex `--bg`, 1-char `--charset`, `.asca -> .asca` rejection, missing `--frame` on animated-to-BMP, and out-of-range `--frame`.
- **Malformed Media & Fuzz Fixtures ,  Exit Code `2` (48 cases):** Empty, truncated, text-stuffed, and scan-corrupted `.jpg`, `.png`, and `.gif` files; `.mp3` files passed raw or disguised as `.jpg`/`.gif`/`.asca`; and 14 mutated `.asca` binaries (bad magic, unsupported version, unknown flags, custom-palette + truecolor flag conflict, zero/oversized dimensions, zero frames, static multi-frame mismatch, invalid font hint, truncated payload, trailing garbage bytes, and invalid frame flags).
- **FFmpeg & Stream Errors ,  Exit Code `4` (3 cases):** Empty `PATH` (missing `ffmpeg`), audio-only `.mp4` with no video stream, and `.mp3` disguised as `.mp4`.
- **OOM & Signal Handling ,  Exit Codes `3` and `5` (2 cases):** Virtual memory limit (`ulimit -v`) triggering clean `APP_ERR_MEM` exit `3`, and `SIGINT` during infinite `-d` playback exiting cleanly with `5`.
- **Valgrind Memcheck Sweep (11 cases):** Full `--leak-check=full --show-leak-kinds=definite,indirect,possible --track-origins=yes` across static PNG, animated GIF, MP4 streaming, GIF89a export, `--inspect`, `-d` playback, and error/cleanup paths (truncated JPG, malformed GIF, corrupt `.asca` frame flags, audio-only MP4). Result: **0 leaks, 0 invalid reads/writes, 0 uninitialized value errors**.

### Release (`-O3`) Stress Benchmarks

Measured on WSL2 Ubuntu (`x86_64`, Release `-O3` build):

| Workload | Grid / Output | Elapsed Time | Throughput | Peak RSS |
| :--- | :--- | :---: | :---: | :---: |
| 4K PNG (`3840x2160`) -> `.bmp` (Sobel ON, 24-bit) | `240x68` (`1920x1088` px) | `0.11 s` | — | `55.6 MB` |
| 10s 1080p MP4 -> animated `.asca` (15 FPS, Sobel ON) | `120x34`, 150 frames (`2.4 MB`) | `1.05 s` | ~143 FPS | `335.9 MB`* |
| 150-frame `.asca` -> GIF89a (LZW + dirty-rect) | `960x544` px, 150 frames (`4.0 MB`) | `0.61 s` | ~246 FPS | `4.3 MB` |

*\*`/usr/bin/time` aggregates child-process usage on Linux, so the MP4 benchmark's RSS and CPU reflect the parallel multi-threaded `ffmpeg` H.264 decoder alongside `asciizer`.*

### Constant-Memory Video Streaming Proof (`valgrind --tool=massif`)

Profiling `asciizer` directly during 1080p MP4 streaming confirms a completely flat heap plateau from frame 1 through completion, no decoded frames accumulate in RAM regardless of video duration:

```text
    MB
6.002^   #   @  @   @  @   @      @   :  :   :   :  :      :   :      :   :  @
     |@@@#:::@::@:::@::@:::@::::::@:::::::::::::::::@:::::::::::::::::@::::::@
     |@  #   @  @   @  @:  @   :  @   :  ::  :   :  @   :  ::  :   :  @   :  @
     ...
   0 +----------------------------------------------------------------------->Mi
     0                                                                   398.2

Peak heap: 6,246,016 B (~6.00 MB)
  -> 99.60% (6,220,800 B): single reused 1920x1080x3 RGB24 frame buffer (ensureRgbBuffer)
```

---

## Comparison With Similar Tools

| Feature | `asciizer` | `ascii-view` | `ascii-image-converter` | `chafa` | `jp2a` |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Language** | ISO C11 | C99 | Go | C (GLib) | C |
| **Primary Focus** | Headless ASCII media engine + binary archive + exporters + player | Fast terminal ASCII image viewer | Cross-platform terminal ASCII/braille converter | High-control terminal graphics (symbols, Sixel, Kitty, iTerm2) | Lightweight JPEG/PNG to ASCII/HTML CLI |
| **Static Inputs** | JPG, PNG | JPG, PNG, BMP, etc. (`stb_image`) | JPG, PNG, BMP, WebP, TIFF | Wide (via loaders/ImageMagick) | JPEG, PNG |
| **Animated Inputs** | GIF, MP4 (constant-RAM streaming) | No | GIF | GIF, animated WebP | No |
| **Sobel Directional Edges (`\|/_\`)** | Yes (configurable threshold) | Yes (original inspiration) | No | No | No |
| **HSV Value Separation** | Yes | Yes | No | Perceptual color space matching | No |
| **Dedicated Binary Format** | Yes (`.asca` v1, O(1) frame seek) | No | No | No | No |
| **Raster Image / GIF Export** | Native 24-bit `.bmp` + pure-C11 GIF89a `.gif` (embedded 8x16 font) | No | `.png` and `.txt` export | Terminal output only | Plain text and HTML |
| **Re-export Without Source Media** | Yes (`.asca` -> `.bmp` / `.gif`) | No | No | No | No |
| **Terminal Playback** | Dedicated auto-sized popup window + delta-ANSI + drift-compensated `-d` | Direct `stdout` print | Direct `stdout` print | Direct `stdout` / terminal protocols | Direct `stdout` print |
| **Unicode Braille / Sixel / Kitty** | Pure 7-bit ASCII only | Pure ASCII | ASCII + Unicode Braille | Symbols + Braille + Sixel/Kitty/iTerm2 | ASCII |

**When to use something else:** If you want Unicode Braille dot art, Sixel/Kitty pixel graphics inside a terminal, or HTML export, `chafa`, `ascii-image-converter`, or `jp2a` are better fits. `asciizer` is built specifically for strict 7-bit ASCII art with Sobel edge strokes, archivable animated `.asca` files, constant-memory video pipelines, and zero-dependency `.bmp`/`.gif` raster rendering on both Linux and Windows.

---

## Project Structure

```text
asciizer/
├── CMakeLists.txt               # Strict C11 build config (Debug ASan/UBSan, Release -O3, Win32/POSIX)
├── cmake/
│   └── mingw-w64-x86_64.cmake   # WSL2/Linux -> Windows x86_64 cross-compilation toolchain
├── include/
│   ├── asca_format.h            # .asca v1 header, streaming writer, O(1)-seek reader, --inspect
│   ├── ascii.h                  # AsciiFrame/AsciiCell, HSV separation, xterm-256 quantization
│   ├── bmp_writer.h             # 24-bit uncompressed BMP exporter
│   ├── cli.h                    # CliConfig, AppStatus codes, strict argument parser
│   ├── font8x16.h               # Embedded 95-glyph 8x16 monochrome bitmap font
│   ├── gif_writer.h             # Pure-C11 GIF89a LZW + dirty-rect exporter
│   ├── image.h                  # RGB24/grayscale/Sobel structures and image transforms
│   ├── media_io.h               # Unified static/GIF/MP4 frame streaming interface
│   ├── platform.h               # Cross-platform OS HAL interface (pipes, term, clocks, signals)
│   └── player.h                 # Terminal renderer and animation player (-d)
├── src/
│   ├── main.c                   # Top-level mode dispatcher and pipeline router
│   ├── cli.c                    # Strict strtoll/strtod CLI parser and validator
│   ├── image.c                  # Alpha compositing, area downscaler, Rec. 709, Sobel convolution
│   ├── ascii.c                  # HSV color separation, ramp/edge mapper, xterm-256 LUT
│   ├── asca_format.c            # Endian-safe .asca codec and byte-integrity inspector
│   ├── rasterizer.c             # 8x16 bitmap glyph blitter to reusable RGB24 canvas
│   ├── bmp_writer.c             # Bottom-up BGR24 BMP serializer
│   ├── gif_writer.c             # Variable-width LZW + dirty-rect GIF89a encoder
│   ├── media_io.c               # Static loader, GIF timeline resampler, ffmpeg RGB24 streamer
│   ├── player.c                 # Delta-ANSI single-buffer renderer and drift-compensated loop
│   ├── platform_posix.c         # Linux/POSIX HAL (fork/execvp, termios, ioctl, xterm/kitty popup)
│   ├── platform_win32.c         # Windows HAL (CreateProcessW, conhost font-fit popup, winmm)
│   └── third_party_impl.c       # Isolated compilation unit for stb_image.h
├── third_party/
│   └── stb_image.h              # Single-header public-domain JPEG/PNG/GIF decoder
└── tests/
    ├── run_tests.sh             # 97-case regression, malformed-media, exit-code & Valgrind suite
    └── run_stress_profile.sh    # 4K/1080p -O3 stress benchmarks, Massif heap & Callgrind profiling
```
