# VectorLab — SIMD & Parallel Image Processing

VectorLab is a browser-based image-processing lab for comparing scalar WebAssembly, WebAssembly SIMD128, and parallel Web Workers. A companion native CLI adds scalar, AVX2, and OpenMP comparisons for selected filters. Processing is local; uploaded images are not sent to a server.

## Features

- React + Vite interface with image upload, original/processed previews, and PNG download.
- Seven operations: grayscale, inversion, brightness, Gaussian blur, Sobel edges, median filtering, and histogram equalization.
- Four browser strategies: scalar WASM, SIMD128 WASM, parallel scalar workers, and parallel SIMD workers.
- Output verification, filter halos across worker partitions, adjustable workloads, and transparent timing methodology.
- Benchmark Lab with configurable algorithms, sizes, kernels, worker counts, noise, repeat profiles, cancellation, resume, scaling charts, and CSV/JSON/HTML exports.
- Native C++ CLI for grayscale and brightness, comparing scalar, AVX2, OpenMP scalar, and OpenMP + AVX2. Native outputs are checked against the scalar result and exported to CSV.

## Run the web app

Requires Node.js 20.19+ or 22.12+.

```bash
npm install
npm run dev
```

Open the local URL printed by Vite. Try the built-in demo image or upload a JPG, PNG, WebP, or another browser-supported image. The Studio limits the longest image edge to 1800 pixels.

## Run the native benchmark

Requires x86 GCC or Clang with C++17 and OpenMP support. AVX2 is detected at runtime; x86 systems without AVX2 still run scalar and OpenMP scalar strategies.

Build:

```powershell
.\native\build.ps1
```

Or on x86-64 Linux/macOS with GCC and OpenMP installed:

```bash
bash native/build.sh
```

The CLI accepts binary PPM (P6, max channel value 255) images:

```powershell
.\native\vectorlab-native.exe --input image.ppm --output results.csv --threads 4 --samples 7 --brightness 40
```

Options are `--input` (required), `--output`, `--threads` (1–256), `--samples` (1–1000), and `--brightness` (-100–100). The CSV records each strategy's median/min/max latency, speedup, checksum, compiler, and available CPU features. Grayscale uses the same integer luminance weights as the browser implementation. Native and browser CSVs are separate because their execution environments and timing scopes differ.

## Test and build

```bash
npm test
node ./node_modules/@playwright/test/cli.js install chromium
npm run test:e2e
npm run build
npm run preview
```

The Node test suite covers WASM filters, benchmark calculations, worker partitioning, and the native CLI (the native test skips if `g++` is unavailable). Playwright smoke tests cover image upload, processing, cancellation, PNG download, and a benchmark CSV export.

## Deploy

Deploy to Vercel as a standard Vite project with `npm run build` and `dist` as the output directory. `public/filters.wasm` is already built and committed, so deployment does not require a C/Clang toolchain.

To rebuild WebAssembly locally on Linux/macOS with Clang 17+ and a `wasm32` linker:

```bash
bash scripts/build-wasm.sh
```

## Benchmark methodology

- Browser benchmark jobs use identical image pixels and filter parameters across strategies. A scalar calibration supplies a correctness reference and is excluded from timed samples.
- Each timed round uses a deterministic, job-specific shuffled strategy order to reduce fixed-order bias. Actual order and calibration time are recorded in the results.
- Kernel timings exclude worker warm-ups; first-round wall-clock timing includes warm-up overhead, dispatch, and transfers. Quick/Balanced/Thorough profiles use up to 1/3/5 timed samples; adaptive limits may result in fewer samples, which are recorded.
- Single-worker kernel time excludes message transfer. Parallel kernel time is the slowest worker's kernel duration (or the sum of stage maxima for histogram equalization). Wall time includes dispatch, transfer, compute, and result collection. Worker initialization and image resizing are reported/excluded separately.
- Parallel workers each use a WASM instance and their own transferred image slices; this is not shared-memory WASM threading. Neighborhood filters receive halo rows to preserve output at chunk boundaries.
- Browser SIMD is WebAssembly SIMD128, not native x86 AVX2. Native CLI timing covers only native kernel execution after input decoding and warm-up. Compare results within a backend and treat cross-backend ratios cautiously.
- Timings depend on the machine, browser/compiler, workload, thermal state, and system load. Small images may be slower in parallel because coordination dominates. CSVs and reports include methodology and environment details to support reproducibility, not identical timings.
