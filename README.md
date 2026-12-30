QC-MDPC Decoders
------------------------------------------------------------------

This repo ia s fork of [aws/bike-kem](https://github.com/awslabs/bike-kem/tree/master) the main differences are the following directories:

- `_docs`: contains descriptions of all the modifications done.
- `_scripts`: contains helper scripts for build BIKE with different decoder and to run benchmark


## BF-max implementation

Three version of the decoder:

1. `native`: plain implementation of the decoder whithout any explicit intrinsics, all optimization delegated to the compiler;
2. `portable`: implementation of the decoder with the correlation matrix, but whithout any explicit intrisics;
3. `avx2`: implementation of the decoder with the correlation matrix and explicit intrisics.


```
1. ./_scripts/build.sh BFMAX --naive --march native
2. ./_scripts/build.sh BFMAX --portable --march native
3. ./_scripts/build.sh BFMAX 
```



## Build options

| CMake option | Default | Effect |
|---|---|---|
| `DECODER` | `BFMAX` | `BGF`, `BFMAX`, `OOP`, `HYBRID`, `EXOTIC`, `PICKYFIX`, `BIKEFLIP` |
| `PORTABLE` | `OFF` | Forces the portable C code of every run-time dispatcher (gf2x, sampling, BGF and BFmax decoders). Only `BGF` and `BFMAX` have a portable implementation. CSV results get a `-PORT` suffix in the decoder column. |
| `BFMAX_NAIVE` | `OFF` | Portable BFmax **without** the autocorrelation table: every flip updates the counters directly (N0·D·D byte updates), then scans for the maximum. Same output as the other versions; it is there to measure the benefit of the table. Requires `DECODER=BFMAX` and `PORTABLE=ON`; CSV label `BFMAX-PORT-NAIVE`. |
| `MARCH` | empty | Value for `-march=` (e.g. `x86-64`, `x86-64-v3`, `x86-64-v4`, `native`). It only controls what the compiler may emit while optimizing: with `x86-64-v4`/`native` it may auto-vectorize with AVX512. Add `-mprefer-vector-width=512` to `CMAKE_C_FLAGS` to make GCC/Clang prefer 512-bit vectors. |
| `USE_AVX512` | `OFF` | Hand-written AVX512 kernels of the reference gf2x/sampling code. The decoders never use AVX512 intrinsics. |

The hand-written decoder code uses at most AVX2 intrinsics (`*_avx2.c` files are compiled with `-mavx2`).

```sh
# AVX2 build (run-time dispatch picks AVX2 when available)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSTANDALONE_IMPL=1 -DDECODER=BFMAX -DMARCH=x86-64-v3
# portable build, for the experiments on the portable code
cmake -S . -B build-port -DCMAKE_BUILD_TYPE=Release -DSTANDALONE_IMPL=1 -DDECODER=BFMAX -DPORTABLE=ON
# same with the helper scripts
./_scripts/build.sh BFMAX --portable
# portable without the autocorrelation table (--naive implies --portable)
./_scripts/build.sh BFMAX --naive
BIKE_PORTABLE=ON BIKE_BFMAX_NAIVE=ON ./_scripts/bench_cc.sh BFMAX 1000 _docs/primes/test_primes.txt
BIKE_PORTABLE=ON ./_scripts/bench_cc.sh BFMAX 1000 _docs/primes/test_primes.txt
```

## BFmax code layout

Same structure as the BGF decoder of the reference implementation:

- `include/internal/decode_bfmax_internal.h`: decoder state and the `bfmax_decode_ctx` method table (`compute_upc`, `max`, `find`, `update`), filled at run time by `bfmax_decode_ctx_init()` like `decode_ctx_init()` for BGF.
- `src/decode/decode_bfmax.c`: the algorithm (architecture agnostic).
- `src/decode/decode_bfmax_portable.c`: plain C kernels, plus `bfmax_update_port_naive()` (no autocorrelation table, selected by `BFMAX_NAIVE`).
- `src/decode/decode_bfmax_avx2.c`: AVX2 kernels.

The portable and the AVX2 kernels implement the same algorithm with the same tie-breaking, so they return the same error vector bit by bit.
