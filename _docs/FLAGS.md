# Added Flags

Compilation flags added to the CMake build extra to the one inside bike repos.
Pass them to CMake as `-D<FLAG>=<VALUE>`.

| Flag | Values | Default | Purpose |
|---|---|---|---|
| `DECODER` | `BGF`, `BIKEFLIP`, `OOP`, `BFMAX`, `HYBRID`, `EXOTIC`, `PICKYFIX` | `BFMAX` | decoder to build |
| `R_BITS` | a prime with inversion constants (see below) | `10499` | circulant size |
| `MARCH` | any `-march` target | empty | target CPU for the compiler |
| `USE_AVX512` | `ON` / `OFF` | `OFF` | hand-written AVX512 kernels of gf2x and sampling |
| `COMPILER_DEFINE_<NAME>` | any value | — | define the C macro `<NAME>` |

## `DECODER`

Selects the decoder: `-DDECODER=<TYPE>`, where `<TYPE>` is one of:

- `BGF`: the standard BIKE decoder;
- `BIKEFLIP`: the decoder of the latest BIKE specification;
- `OOP`: an optimized implementation of the OOP decoder;
- `BFMAX`: the new decoder (default);
- `HYBRID`: a new decoding approach that combines BFmax with bit-flipping iterations;
- `EXOTIC`: the hybrid decoder with restart;
- `PICKYFIX`: an optimized PickyFix decoder.

The maximum number of iterations of each decoder is set by the `ITER_MAX_*` macros in `include/internal/` and can be changed with `COMPILER_DEFINE_` (see below).

## `USE_AVX512`

The BFmax decoder uses only AVX2 instructions, while the reference code also has hand-written AVX512 kernels. 
For a fair comparison, these kernels are disabled by default: `-DUSE_AVX512=<ON|OFF>`.

- `ON`: use the AVX512 kernels of gf2x and sampling;
- `OFF`: disable them (default).

The decoders never use AVX512 intrinsics, with either value. To make sure the compiler does not generate AVX512 instructions either, build with `-DMARCH=x86-64-v3`: AVX512 is not part of that CPU level.


## `R_BITS`

Sets the circulant size at compile time, overriding the default defined in `include/internal/bike_defs.h`: `-DR_BITS=<VALUE>`.
The override works only with the default security and reliability levels (`LEVEL=1`, `RELIABILITY_LEVEL=5`).

The inversion algorithm needs precomputed constants for each value of `R_BITS`. They are in `include/internal/gf2x_inv_params.h`, which contains the constants of all the primes used in our experiments (they were moved there from `src/gf2x/gf2x_inv.c`). 

> If a value has no constants, the build fails.

To add a new value:

1. write it in a file named `missing_primes.txt` (one prime per line);
2. run `python3 _scripts/gen_gf2x_inv.py` in the same directory: it prints one
   `#elif (R_BITS == ...)` block per prime;
3. paste the blocks in `include/internal/gf2x_inv_params.h`.

The lists of the values of `R_BITS` we tested are in `_docs/primes/`
(e.g. `L1_primes.txt`, `All_primes.txt`); the benchmark scripts use
`_scripts/common/primes/L1_primes.txt`.

## `COMPILER_DEFINE_<NAME>`

Any CMake variable named `COMPILER_DEFINE_<NAME>` defines the C macro
`<NAME>`, e.g. `-DCOMPILER_DEFINE_ITER_MAX_BFMAX=200` compiles the code with
`ITER_MAX_BFMAX=200`. The benchmark scripts use it for their `NAME=VALUE`
arguments.


## Building

Default commands to build and run the project:

```
rm -rf build
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSTANDALONE_IMPL=1 -DRDTSC=1 -DRELIABILITY_LEVEL=5
cmake --build build -j
./build/bike-test
```

`_scripts/build.sh` wraps these steps and uses `-march=x86-64-v3` by default:

```
./_scripts/build.sh BFMAX                       # AVX2 build
./_scripts/build.sh BFMAX --portable            # PORTABLE=ON
./_scripts/build.sh BFMAX --naive               # BFMAX_NAIVE=ON
./_scripts/build.sh BGF --r-bits 12323          # another value of R_BITS
./_scripts/build.sh BFMAX --march native        # let the compiler use AVX512
```

Run `./_scripts/build.sh --help` for all the options.


