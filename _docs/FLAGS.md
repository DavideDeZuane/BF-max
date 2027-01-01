## Added Flags

Compilation flags added to the CMake build of the reference implementation.
Pass them to CMake as `-D<FLAG>=<VALUE>`.

| Flag | Values | Default | Purpose |
|---|---|---|---|
| `DECODER` | `BGF`, `BIKEFLIP`, `OOP`, `BFMAX`, `HYBRID`, `EXOTIC`, `PICKYFIX` | `BFMAX` | decoder to build |
| `R_BITS` | a prime with inversion constants (see below) | `10499` | circulant size |
| `PORTABLE` | `ON` / `OFF` | `OFF` | plain C code only, no SIMD kernels |
| `BFMAX_NAIVE` | `ON` / `OFF` | `OFF` | portable BFmax without the autocorrelation table |
| `MARCH` | any `-march` target | empty | target CPU for the compiler |
| `USE_AVX512` | `ON` / `OFF` | `OFF` | hand-written AVX512 kernels of gf2x and sampling |
| `BUILD_DFR_TEST`, `BUILD_CC_TEST` | `ON` / `OFF` | `OFF` | build the benchmark executables |
| `COMPILER_DEFINE_<NAME>` | any value | — | define the C macro `<NAME>` |

