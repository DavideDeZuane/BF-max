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
- `NUM_TEST`: the number of decapsulations for each value of `R` (in scientific notation 1e9).
- `PRIMES_FILE`: a file with one value of `R` per line, an example in `_scripts/common/primes/L1_primes.txt`.
- `NAME=VALUE`: optional compile-time parameters, passed to CMake. Use them to change the maximum number of iterations of a decoder.

Each run write its results to a nwe directory in the root of the repository.

Examples:

```
./_scripts/bench_dfr.sh BFMAX 1e9 _scripts/common/primes/L1_primes.txt ITER_MAX_BFMAX=200
./_scripts/bench_cc.sh BFMAX 1000 _scripts/common/primes/L1_primes.txt ITER_MAX_BFMAX=200

```


### DFR

For each value of `R`, the script builds the decoder, then runs the simulations in parallel with GNU parallel: each value of `R` runs on its own core, pinned with `taskset`.

```
./_scripts/bench_dfr.sh <DECODER> <NUM_TESTS> <PRIMES_FILE> [options] [NAME=VALUE ...]
```

Options (after `PRIMES_FILE`, in any order):

- `-c CORES`: number of cores used for the simulations (default: all but one).
- `-o OFFSET`: first core to use (default: `0`). The instance uses the cores from `OFFSET` to `OFFSET + CORES - 1`.

The output directory contains:

- `dfr.csv`: one line per value of `R` with the columns `dfr, R, tests, failures, dfr`, sorted by `R`;
- `params.txt`:  decoder, number of tests, primes file, parameters and cores of the run;
- `log.txt`: the GNU parallel job log (exit code and run time of each `R`);
- `builds/`: the build directories and their logs.

#### Running several simulatoins at the same time

When machines with an high numbers of cores available we can run several instances side by side,  give each one its own block of cores with `-c` and `-o`, so that the blocks do not overlap:

```
./_scripts/bench_dfr.sh BFMAX 1e9 _scripts/common/primes/L1_primes.txt -c 64 -o 0
./_scripts/bench_dfr.sh BGF   1e9 _scripts/common/primes/L1_primes.txt -c 64 -o 64
```

Some utils are available:

- `./_scripts/free_cores.sh` lists the free cores and suggests the `-c` and `-o`
values of the longest free block.
- if some simulations end up sharing a core, `./_scripts/rebalance_cpus.sh` finds them and moves them to free cores without stopping them: `--apply` moves them.


### Clock Cycles

For each value of `R`, the script builds the decoder and measure the average number of clock cycles of a decapsulation over `NUM_TESTS` runs.

The results are in `cc.csv` in the output directory.
