QC-MDPC Decoders
------------------------------------------------------------------

This repo ia s fork of [aws/bike-kem](https://github.com/awslabs/bike-kem/tree/master) the main differences are the following directories:

- `_docs`: contains descriptions of all the modifications done.
- `_scripts`: contains helper scripts for build BIKE with different decoder and to run benchmark


## BF-max 

### Implementation

Three version of the decoder:

1. `naive`: all the optimization are delegated to the compiler;
2. `portable`: update with correlation matrix, but whithout any explicit intrisics;
3. `avx2`: update with the correlation matrix and explicit intrisics.

```
1. ./_scripts/build.sh BFMAX --naive --march native
2. ./_scripts/build.sh BFMAX --portable --march native
3. ./_scripts/build.sh BFMAX 
```

### Code layout

Same structure as the BGF decoder of the reference implementation:

- `include/internal/decode_bfmax_internal.h`: decoder state and the `bfmax_decode_ctx` method table (`compute_upc`, `max`, `find`, `update`), filled at run time by `bfmax_decode_ctx_init()`.
- `src/decode/decode_bfmax.c`: the algorithm (architecture agnostic).
- `src/decode/decode_bfmax_portable.c`: plain C kernels, plus `bfmax_update_port_naive()`.
- `src/decode/decode_bfmax_avx2.c`: AVX2 kernels.


## Benchmarks

Two scripts automate the whole benchmarking process.  
Both take the same positional arguments:

```
./_scripts/bench_dfr.sh <DECODER> <NUM_TESTS> <PRIMES_FILE> [options] [NAME=VALUE ...]
./_scripts/bench_cc.sh  <DECODER> <NUM_TESTS> <PRIMES_FILE> [NAME=VALUE ...]
```

- `DECODER`: the decoder to build, the accepted values are listed in `_scripts/common/decoders.txt`.
- `NUM_TEST`: the number of decapsulations for each value of `R` (expressed ad 1e9).
- `PRIMES_FILE`: a file with one value of `R` per line, an example in `_scripts/common/primes/L1_primes.txt`.
- `NAME=VALUE`: optional compile-time parameters, passed to CMake. Use them to change the maximum number of iterations of a decoder.

Each run write its results to a nwe directory in the root of the repository.


### DFR

Compile the decoder with a specific value of prime and pin to a cpu
To run dfr benchmarks:

```
./_scripts/bench_dfr.sh <DECODER> <NUM_TEST> <FILE_PRIMES>
```

To run multiple decode at the same time you can use two flags

- `-c` which define the number of core required
- `-o` offset 


If you have some problem with arranging simulation you can use the script `rebalance_cpus.sh`


### Clock Cycles
