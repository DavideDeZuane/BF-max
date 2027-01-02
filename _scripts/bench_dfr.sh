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
#   ./_scripts/bench_dfr.sh HYBRID 1e6 _scripts/common/primes/L1_primes.txt -c 32 -o 0 -k 1000 \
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
DEFAULT_KEYS_EVERY=1000
DEFAULT_MAX_FAILURES=0

usage() {
    cat >&2 <<EOF
Usage: $(basename "$0") <DECODER> <TESTS> <PRIMES_FILE> [opzioni] [NAME=VALUE ...]
       $(basename "$0") --status <OUTPUT_DIR>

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
  -d OUTPUT_DIR       cartella dei risultati (path relativo alla cwd o
                       assoluto; viene creata, se esiste deve essere vuota).
                       Default: dfr_<data>/ nella radice del repository
  -f MAX_FAILURES     ferma ogni R appena raggiunge MAX_FAILURES fallimenti
                       (default $DEFAULT_MAX_FAILURES = nessun limite). Nel csv
                       finiscono i test fatti davvero, quindi la DFR resta
                       corretta; con 1000 l'errore relativo e' circa il 3%
  -k KEYS_EVERY       nuova coppia di chiavi ogni KEYS_EVERY test (default
                       $DEFAULT_KEYS_EVERY; 0 = una sola chiave per R, come
                       nella versione originale)

Stato di una simulazione (anche da un altro terminale, mentre gira):
  $(basename "$0") --status <OUTPUT_DIR>
  watch -n 10 $(basename "$0") --status <OUTPUT_DIR>

Esempi:
  $(basename "$0") BGF 1e6 _scripts/common/primes/L1_primes.txt
  $(basename "$0") BGF 1e9 _scripts/common/primes/L1_primes.txt -d results/dfr-bgf
  $(basename "$0") BFMAX 1e9 _scripts/common/primes/L1_primes.txt -f 1000 -d results/dfr-bfmax
  $(basename "$0") BFMAX 1e9 _scripts/common/primes/L1_primes.txt -c 16 -o 0 \\
      ITER_MAX_BFMAX=200
  $(basename "$0") HYBRID 1e6 _scripts/common/primes/L1_primes.txt \\
      ITER_MAX_HYBRID_BFMAX=200 ITER_MAX_HYBRID_BF=50
EOF
    exit 1
}

# --------------------------------------------------------------------------
# --status: progress of every R, from the files written by the simulations
# --------------------------------------------------------------------------
show_status() {
    local dir="$1"
    [[ -d "$dir" ]] || die "cartella '$dir' non trovata"
    local files=("$dir"/R-*.progress)
    local bins=("$dir"/R-*.out)
    [[ -e "${bins[0]}" ]] || die "'$dir' non sembra una cartella di bench_dfr.sh (nessun R-*.out)"
    [[ -f "$dir/params.txt" ]] && grep -E '^(decoder|tests|keys_every|max_failures)=' "$dir/params.txt" | tr '\n' ' ' && echo
    {
        for b in "${bins[@]}"; do
            r="${b##*/R-}"; r="${r%.out}"
            f="$dir/R-$r.progress"
            if [[ -f "$f" ]]; then
                awk -F= '{ v[$1] = $2 } END {
                    printf "%s %s %s %s %s %s %s %s %s\n", v["r"], v["trials"], v["target"], v["failures"],
                           v["max_failures"], v["keys"], v["started"], v["updated"], v["state"] }' "$f"
            else
                echo "$r - - - - - - - queued"
            fi
        done
    } | sort -n | awk -v now="$(date +%s)" '
        function fmt(s,   d, h, m) {
            if (s < 0) return "-"
            d = int(s / 86400); h = int((s % 86400) / 3600); m = int((s % 3600) / 60)
            if (d > 0) return sprintf("%dg%02dh", d, h)
            if (h > 0) return sprintf("%dh%02dm", h, m)
            return sprintf("%dm%02ds", m, int(s % 60))
        }
        BEGIN {
            printf "%7s %15s %7s %10s %11s %10s %9s  %s\n", "R", "test fatti", "%", "fallim.", "DFR", "test/s", "ETA", "stato"
        }
        $9 == "queued" { printf "%7s %15s %7s %10s %11s %10s %9s  %s\n", $1, "-", "-", "-", "-", "-", "-", "in coda"; q++; next }
        {
            r = $1; n = $2; tgt = $3; k = $4; mf = $5; st = $7; up = $8; state = $9
            el = up - st
            pct = (tgt > 0) ? n / tgt : 0
            if (mf > 0 && k / mf > pct) pct = k / mf
            if (state == "done") pct = 1
            rate = (el > 0) ? n / el : 0
            eta = -1
            if (state == "running" && rate > 0) {
                eta = (tgt - n) / rate
                if (mf > 0 && k > 0) { e2 = (mf - k) * el / k; if (e2 < eta) eta = e2 }
                eta -= (now - up)
                if (eta < 0) eta = 0
            }
            lab = state
            if (state == "running") { lab = "in corso"; run++ }
            else if (state == "done") { lab = "finito"; fin++ }
            else if (state == "interrupted") { lab = "interrotto"; stop++ }
            if (state == "running" && now - up > 120) { lab = "fermo? (nessun aggiornamento da " fmt(now - up) ")"; stale++ }
            dfr = (n > 0) ? sprintf("%.3e", k / n) : "-"
            printf "%7s %15s %6.1f%% %10s %11s %10.0f %9s  %s\n", r, n, 100 * pct, k, dfr, rate, fmt(eta), lab
        }
        END {
            printf "\nfiniti: %d   in corso: %d   in coda: %d", fin, run, q
            if (stop) printf "   interrotti: %d", stop
            if (stale) printf "   senza aggiornamenti: %d", stale
            printf "\n"
        }'
}

# --------------------------------------------------------------------------
# Argument parsing
# --------------------------------------------------------------------------
if [[ $# -ge 1 && "$1" == "--status" ]]; then
    [[ $# -eq 2 ]] || die "uso: $(basename "$0") --status <OUTPUT_DIR>"
    show_status "$2"
    exit 0
fi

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
KEYS_EVERY="$DEFAULT_KEYS_EVERY"
OUTPUT_DIR=""
MAX_FAILURES="$DEFAULT_MAX_FAILURES"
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
        -k) need_value "$@"; KEYS_EVERY="$2"; shift 2 ;;
        -d) need_value "$@"; OUTPUT_DIR="$2"; shift 2 ;;
        -f) need_value "$@"; MAX_FAILURES="$2"; shift 2 ;;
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

for v in CORES OFFSET CMAKE_JOBS KEYS_EVERY MAX_FAILURES; do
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

if [[ -n "$OUTPUT_DIR" ]]; then
    if [[ -e "$OUTPUT_DIR" && ! -d "$OUTPUT_DIR" ]]; then
        die "'$OUTPUT_DIR' esiste e non e' una cartella"
    fi
    if [[ -d "$OUTPUT_DIR" && -n "$(ls -A "$OUTPUT_DIR")" ]]; then
        die "la cartella '$OUTPUT_DIR' esiste gia' e non e' vuota: scegline un'altra per non mescolare i risultati"
    fi
    mkdir -p "$OUTPUT_DIR" || die "impossibile creare la cartella '$OUTPUT_DIR'"
    OUTPUT="$(cd "$OUTPUT_DIR" && pwd)"
else
    OUTPUT="$(make_output_dir dfr)"
fi
BUILD_ROOT="$OUTPUT/builds"
mkdir -p "$BUILD_ROOT"

# parametri della run, per sapere in seguito con cosa e' stato prodotto il csv
{
    echo "date=$(date +"%Y-%m-%d-%H-%M-%S")"
    echo "decoder=$DECODER"
    echo "tests=$TESTS"
    echo "keys_every=$KEYS_EVERY"
    echo "max_failures=$MAX_FAILURES"
    echo "primes=$PRIMES"
    echo "params=${PARAMS[*]+"${PARAMS[*]}"}"
    echo "cores=$CORES"
    echo "offset=$OFFSET"
} > "$OUTPUT/params.txt"

################################################################################
info "start $(date +"%Y-%m-%d-%H-%M-%S")"
info "decoder: $DECODER, tests: $TESTS, primes: $PRIMES (${#RVALUES[@]} valori di R)"
info "parametri: ${PARAMS[*]:-(nessuno, default del codice)}"
if (( KEYS_EVERY > 0 )); then
    info "nuova coppia di chiavi ogni $KEYS_EVERY test"
else
    info "una sola coppia di chiavi per ogni R"
fi
if (( MAX_FAILURES > 0 )); then
    info "ogni R si ferma a $MAX_FAILURES fallimenti (o a $TESTS test)"
fi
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
info "stato: $(basename "$0") --status $OUTPUT"

# one job per R, each parallel slot is pinned to its own core
# (a failed R does not stop the others: it is reported at the end)
RUN_FAILED=0
printf '%s\n' "${RVALUES[@]}" | sed "s|^|$OUTPUT/R-|; s|\$|.out|" | \
   parallel -j "$CORES" --joblog "$OUTPUT/log.txt" \
   "taskset -c \$(( $OFFSET + (({%} - 1) % $CORES) )) {}" "$TESTS" --keys-every "$KEYS_EVERY" --max-failures "$MAX_FAILURES" --progress "{.}.progress" >> "$OUTPUT/dfr.csv" \
   || RUN_FAILED=$?

sort -t, -k2,2n "$OUTPUT/dfr.csv" -o "$OUTPUT/dfr.csv"

################################################################################
if (( RUN_FAILED > 0 )); then
    echo -e "${CROSS} ${RED}$RUN_FAILED run fallite${RESET}, vedi la colonna Exitval in $OUTPUT/log.txt" >&2
fi
info "results saved to:"
echo "$OUTPUT/dfr.csv"
info "end $(date +"%Y-%m-%d-%H-%M-%S")"
