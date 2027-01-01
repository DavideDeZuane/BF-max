#!/usr/bin/env bash
#
# For each prime in a list, build the cryptosystem and measure the decoding
# failure rate, saving the results to a csv file. Same arguments as
# bench_cc.sh, plus the options for the cores.
#
# Usage:
#   ./_scripts/bench_dfr.sh <DECODER> <TESTS> <PRIMES_FILE> [options] [NAME=VALUE ...]
#
# Examples:
#   ./_scripts/bench_dfr.sh BFMAX 1e6 _scripts/common/primes/L1_primes.txt ITER_MAX_BFMAX=200
#   ./_scripts/bench_dfr.sh HYBRID 1e6 _scripts/common/primes/L1_primes.txt -c 32 -o 0 \
#       ITER_MAX_HYBRID_BFMAX=200 ITER_MAX_HYBRID_BF=50
#
# exit on error
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "${SCRIPT_DIR}/common/common.sh"

TOTAL_CORES=$(nproc)
DEFAULT_FREE_CORES=1
DEFAULT_CORES=$(( TOTAL_CORES - DEFAULT_FREE_CORES ))
(( DEFAULT_CORES < 1 )) && DEFAULT_CORES=1
DEFAULT_OFFSET=0
DEFAULT_CMAKE_JOBS=1

usage() {
    cat >&2 <<EOF
Usage: $(basename "$0") <DECODER> <TESTS> <PRIMES_FILE> [opzioni] [NAME=VALUE ...]

  DECODER              decoder da usare per tutte le build (case-insensitive)
                        valori ammessi: $(decoder_list_str)
  TESTS                numero di decodifiche per ogni valore di R
                        (intero, anche in notazione 1e9)
  PRIMES_FILE          file con un valore R per riga (path relativo alla cwd
                        o assoluto; righe vuote e che iniziano con # ignorate)
  NAME=VALUE ...       parametri di compile-time opzionali, passati come
                        -DCOMPILER_DEFINE_NAME=VALUE (es. le iterazioni
                        massime: ITER_MAX_BFMAX=200)

Opzioni (in qualsiasi posizione dopo PRIMES_FILE):
  -c CORES            numero di core che questa istanza puo' usare per il
                       run finale con gnu parallel
                       (default: $DEFAULT_CORES, cioe' nproc-$DEFAULT_FREE_CORES)
  -o OFFSET           id del primo core da cui partire (default $DEFAULT_OFFSET).
                       Usalo per lanciare piu' istanze dello script in
                       parallelo senza che si sovrappongano sugli stessi
                       core, es: istanza1 -c 8 -o 0, istanza2 -c 8 -o 8
  -p PARALLEL_BUILDS  quante build cmake in parallelo nella fase di build
                       (default: min(CORES,4))
  -j CMAKE_JOBS       job interni a ogni singola build cmake (default $DEFAULT_CMAKE_JOBS)

Esempi:
  $(basename "$0") BGF 1e6 _scripts/common/primes/L1_primes.txt
  $(basename "$0") BFMAX 1e9 _scripts/common/primes/L1_primes.txt -c 16 -o 0 \\
      ITER_MAX_BFMAX=200
  $(basename "$0") HYBRID 1e6 _scripts/common/primes/L1_primes.txt \\
      ITER_MAX_HYBRID_BFMAX=200 ITER_MAX_HYBRID_BF=50
EOF
    exit 1
}

# --------------------------------------------------------------------------
# Argument parsing
# --------------------------------------------------------------------------
if [[ $# -ge 1 && ( "$1" == "-h" || "$1" == "--help" ) ]]; then
    load_valid_decoders
    usage
fi

if [[ $# -lt 3 ]]; then
    load_valid_decoders
    usage
fi

load_valid_decoders
DECODER="$(validate_decoder "$1")"
TESTS="$2"
TESTS_RAW="$2"
PRIMES="$3"
shift 3

# 1e9 -> 1000000000 (the test binary reads the number with strtoull, which
# would stop at the 'e')
if [[ "$TESTS" =~ ^([0-9]+)[eE]([0-9]+)$ ]]; then
    TESTS="${BASH_REMATCH[1]}$(printf '%*s' "${BASH_REMATCH[2]}" '' | tr ' ' '0')"
fi
[[ "$TESTS" =~ ^[0-9]+$ && "$TESTS" -gt 0 ]] \
    || die "TESTS deve essere un intero positivo (es. 1000000 o 1e6), ricevuto '$TESTS_RAW'"
[[ -f "$PRIMES" ]] || die "file '$PRIMES' non esiste"
PRIMES="$(cd "$(dirname "$PRIMES")" && pwd)/$(basename "$PRIMES")"

CORES="$DEFAULT_CORES"
OFFSET="$DEFAULT_OFFSET"
PARALLEL_BUILDS=""
CMAKE_JOBS="$DEFAULT_CMAKE_JOBS"
PARAMS=()

need_value() {
    [[ $# -ge 2 && -n "$2" ]] || die "l'opzione $1 richiede un valore"
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        -c) need_value "$@"; CORES="$2"; shift 2 ;;
        -o) need_value "$@"; OFFSET="$2"; shift 2 ;;
        -p) need_value "$@"; PARALLEL_BUILDS="$2"; shift 2 ;;
        -j) need_value "$@"; CMAKE_JOBS="$2"; shift 2 ;;
        -h|--help) usage ;;
        -*) die "opzione sconosciuta '$1'" ;;
        *)
            if [[ ! "$1" =~ ^[A-Za-z_][A-Za-z0-9_]*=[^=]+$ ]]; then
                die "parametro non valido '$1'. Deve essere nel formato NAME=VALUE"
            fi
            PARAMS+=("$1")
            shift
            ;;
    esac
done

for v in CORES OFFSET CMAKE_JOBS; do
    [[ "${!v}" =~ ^[0-9]+$ ]] || die "$v deve essere un intero, ricevuto '${!v}'"
done
(( CORES >= 1 )) || die "CORES deve essere almeno 1"

if (( OFFSET + CORES > TOTAL_CORES )); then
    die "OFFSET ($OFFSET) + CORES ($CORES) supera i core disponibili ($TOTAL_CORES)"
fi

if [ -z "$PARALLEL_BUILDS" ]; then
    PARALLEL_BUILDS=$(( CORES < 4 ? CORES : 4 ))
fi
[[ "$PARALLEL_BUILDS" =~ ^[0-9]+$ && "$PARALLEL_BUILDS" -ge 1 ]] \
    || die "PARALLEL_BUILDS deve essere un intero >= 1, ricevuto '$PARALLEL_BUILDS'"

command -v parallel >/dev/null 2>&1 || die "GNU parallel non trovato"

# --------------------------------------------------------------------------
# Config
# --------------------------------------------------------------------------
SRC_DIR="${ROOT_DIR}"

BUILD_FLAGS=(
    -DCMAKE_BUILD_TYPE=Release
    -DSTANDALONE_IMPL=1
    -DRDTSC=1
    -DRELIABILITY_LEVEL=5
    -DCMAKE_POLICY_VERSION_MINIMUM=3.11
    -DUSE_AVX512=OFF
    -DBUILD_DFR_TEST=ON
    -Wno-dev
)
for param in "${PARAMS[@]+"${PARAMS[@]}"}"; do
    BUILD_FLAGS+=("-DCOMPILER_DEFINE_$param")
done

RVALUES=()
while IFS= read -r line || [[ -n "$line" ]]; do
    line="$(echo "$line" | tr -d '[:space:]')"
    [[ -z "$line" || "$line" == \#* ]] && continue
    [[ "$line" =~ ^[0-9]+$ ]] || die "valore di R non valido in '$PRIMES': '$line'"
    RVALUES+=("$line")
done < "$PRIMES"
(( ${#RVALUES[@]} > 0 )) || die "nessun valore di R in '$PRIMES'"

OUTPUT="$(make_output_dir dfr)"
BUILD_ROOT="$OUTPUT/builds"
mkdir -p "$BUILD_ROOT"

# parametri della run, per sapere in seguito con cosa e' stato prodotto il csv
{
    echo "date=$(date +"%Y-%m-%d-%H-%M-%S")"
    echo "decoder=$DECODER"
    echo "tests=$TESTS"
    echo "primes=$PRIMES"
    echo "params=${PARAMS[*]+"${PARAMS[*]}"}"
    echo "cores=$CORES"
    echo "offset=$OFFSET"
} > "$OUTPUT/params.txt"

################################################################################
info "start $(date +"%Y-%m-%d-%H-%M-%S")"
info "decoder: $DECODER, tests: $TESTS, primes: $PRIMES (${#RVALUES[@]} valori di R)"
info "parametri: ${PARAMS[*]:-(nessuno, default del codice)}"
info "configuring + building (parallel, one build dir per R)"
info "using $CORES cores starting at offset $OFFSET (of $TOTAL_CORES total)"

build_one() {
    local r="$1"
    local build_dir="$BUILD_ROOT/R-$r"
    local log="$BUILD_ROOT/R-$r.log"
    cmake -S "$SRC_DIR" -B "$build_dir" \
          "${BUILD_FLAGS[@]}" \
          -DDECODER="$DECODER" \
          -DR_BITS="$r" \
          > "$log" 2>&1 || return 1
    cmake --build "$build_dir" --target bike-dfr-test -j "$CMAKE_JOBS" \
          >> "$log" 2>&1 || return 1
    cp "$build_dir/tests/bike-dfr-test" "$OUTPUT/R-$r.out"
}

# build in batches of PARALLEL_BUILDS; a failed build stops the script
# before the (long) measurement phase
FAILED=()
pids=()
rs=()
wait_batch() {
    local k
    for k in "${!pids[@]}"; do
        if ! wait "${pids[$k]}"; then
            FAILED+=("${rs[$k]}")
        fi
    done
    pids=()
    rs=()
}

for r in "${RVALUES[@]}"; do
    build_one "$r" &
    pids+=("$!")
    rs+=("$r")
    if (( ${#pids[@]} >= PARALLEL_BUILDS )); then
        wait_batch
    fi
done
wait_batch

if (( ${#FAILED[@]} > 0 )); then
    for r in "${FAILED[@]}"; do
        echo "  build fallita per R=$r, log: $BUILD_ROOT/R-$r.log" >&2
    done
    die "${#FAILED[@]} build fallite su ${#RVALUES[@]}"
fi

################################################################################
info "measuring decoding failure rate (parallel)"

# one job per R, each parallel slot is pinned to its own core
# (a failed R does not stop the others: it is reported at the end)
RUN_FAILED=0
printf '%s\n' "${RVALUES[@]}" | sed "s|^|$OUTPUT/R-|; s|\$|.out|" | \
   parallel -j "$CORES" --joblog "$OUTPUT/log.txt" \
   "taskset -c \$(( $OFFSET + (({%} - 1) % $CORES) )) {}" "$TESTS" >> "$OUTPUT/dfr.csv" \
   || RUN_FAILED=$?

sort -t, -k2,2n "$OUTPUT/dfr.csv" -o "$OUTPUT/dfr.csv"

################################################################################
if (( RUN_FAILED > 0 )); then
    echo -e "${CROSS} ${RED}$RUN_FAILED run fallite${RESET}, vedi la colonna Exitval in $OUTPUT/log.txt" >&2
fi
info "results saved to:"
echo "$OUTPUT/dfr.csv"
info "end $(date +"%Y-%m-%d-%H-%M-%S")"
