# Benchmarks

e reference implementation of the BIKE team comes with functional tests
(`bike-test`, the known-answer tests and the sanitizer checks in `tests/`).
To measure the decoders we added two test programs. They are built only on
request, with their CMake option:

| Program | Source | CMake option | What it measures |
|---|---|---|---|
| `bike-dfr-test` | `tests/test_dfr.c` | `BUILD_DFR_TEST=ON` | the decoding failure rate: runs `N` encapsulations and decapsulations and counts the failures |
| `cc-test` | `tests/test_cc.c` | `BUILD_CC_TEST=ON` | the clock cycles of a decapsulation, measured with libcpucycles, with a new key pair for every run |


Two scripts automate the whole benchmarking process.
Both take the same positional arguments:

```
./_scripts/bench_dfr.sh <DECODER> <NUM_TESTS> <PRIMES_FILE> [options] [NAME=VALUE ...]
./_scripts/bench_cc.sh  <DECODER> <NUM_TESTS> <PRIMES_FILE> [NAME=VALUE ...]
```

- `DECODER`: the decoder to build; the accepted values are listed in `_scripts/common/decoders.txt`.
- `NUM_TESTS`: the number of decapsulations for each value of `R` (`bench_dfr.sh` also accepts scientific notation, e.g. `1e9`).
- `PRIMES_FILE`: a file with one value of `R` per line, e.g. `_scripts/common/primes/L1_primes.txt`.
- `NAME=VALUE`: optional compile-time parameters, passed to CMake. Use them to change the maximum number of iterations of a decoder.

Each run writes its results to a new directory in the root of the repository.

Examples:

```
./_scripts/bench_dfr.sh BFMAX 1e9 _scripts/common/primes/L1_primes.txt ITER_MAX_BFMAX=200
./_scripts/bench_cc.sh  BFMAX 1000 _scripts/common/primes/L1_primes.txt ITER_MAX_BFMAX=200
```

## DFR

For each value of `R`, the script builds the decoder, then runs the simulations in parallel with GNU parallel: each value of `R` runs on its own core, pinned with `taskset`.

```
./_scripts/bench_dfr.sh <DECODER> <NUM_TESTS> <PRIMES_FILE> [options] [NAME=VALUE ...]
```

Options (after `PRIMES_FILE`, in any order):

- `-c CORES`: number of cores used for the simulations (default: all but one).
- `-o OFFSET`: first core to use (default: `0`). The instance uses the cores from `OFFSET` to `OFFSET + CORES - 1`.
- `-f MAX_FAILURES`: stop each value of `R` after `MAX_FAILURES` failures (default: no limit); `dfr.csv` reports the tests actually done.
- `-k KEYS_EVERY`: new key pair every `KEYS_EVERY` tests (default `1000`; `0`: one key pair for each `R`).
- `-d OUTPUT_DIR`: output directory (created if missing, must be empty; default: `dfr_<date>/` in the root of the repository).

```
./_scripts/bench_dfr.sh BFMAX 1e9 _scripts/common/primes/L1_primes.txt -k 100 -f 1000 -d results/dfr-bfmax
```

The output directory contains:

- `dfr.csv`: one line per value of `R`, with the columns `dfr, R, tests, failures, dfr`, sorted by `R`;
- `params.txt`: decoder, number of tests, primes file, parameters and cores of the run;
- `log.txt`: the GNU parallel job log (exit code and run time of each `R`);
- `builds/`: the build directories and their logs.

### Check Progress

```
./_scripts/bench_dfr.sh --status results/dfr-bfmax              # una volta
watch -n 10 ./_scripts/bench_dfr.sh --status results/dfr-bfmax  # si aggiorna ogni 10 s
```

### Running several simulations at the same time

On machines with many cores you can run several instances side by side: give each one its own block of cores with `-c` and `-o`, so that the blocks do not overlap:

```
./_scripts/bench_dfr.sh BFMAX 1e9 _scripts/common/primes/L1_primes.txt -c 64 -o 0
./_scripts/bench_dfr.sh BGF   1e9 _scripts/common/primes/L1_primes.txt -c 64 -o 64
```

Two helper scripts are available:

- `./_scripts/free_cores.sh` lists the free cores and suggests the `-c` and `-o` values of the longest free block.
- If some simulations end up sharing a core, `./_scripts/rebalance_cpus.sh` finds them and moves them to free cores without stopping them (`--apply` moves them).

## Clock Cycles

For each value of `R`, the script builds the decoder and measures the average number of clock cycles of a decapsulation over `NUM_TESTS` runs.

The results are in `cc.csv` in the output directory.

### Notifications with ntfy.sh

Simulations can take days. To keep one running after you log out and receive a notification on [ntfy.sh](https://ntfy.sh) when it ends, wrap the command like this:

```
nohup bash -c '
LABEL="BFMAX 1e9"
TOPIC="bike-bfmax"
START=$(date +%s)
<COMMAND>
STATUS=$?
ELAPSED=$(( $(date +%s) - START ))
TIME_FMT=$(printf "%02dh:%02dm:%02ds" $((ELAPSED/3600)) $((ELAPSED%3600/60)) $((ELAPSED%60)))
[ "$STATUS" -eq 0 ] && MSG="$LABEL done in $TIME_FMT" || MSG="$LABEL FAILED (exit code $STATUS) after $TIME_FMT"
curl -s -d "$MSG" "https://ntfy.sh/$TOPIC" > /dev/null
' > run.log 2>&1 &
```

Replace `<COMMAND>` with the benchmark command, `LABEL` with the text of the notification and `TOPIC` with your topic. To receive the notifications, subscribe to the topic in the ntfy app or at `https://ntfy.sh/<TOPIC>`. The output of the command goes to `run.log`.

Anyone who knows the topic name can read its messages: pick a name that is hard to guess.
