#!/usr/bin/env bash
#
# Finds the logical CPUs with more than one pinned process and moves the
# extra simulation processes onto free CPUs (taskset -cp on the live
# process: no restart, results are not affected).
#
# Usage:
#   ./_scripts/rebalance_cpus.sh [--apply] [--watch SECONDS] [--pattern REGEX]
#                                [--max-busy PCT] [--cpus LIST]
#
#   (default)        only shows what it would do
#   --apply          really moves the processes
#   --watch SECONDS  repeat every SECONDS (with --apply: keeps fixing the
#                    overlaps that GNU parallel recreates when it starts the
#                    next job of a slot on the old CPU). Stop with Ctrl-C
#   --pattern REGEX  process names that may be moved (default: R-<n>.out and
#                    bike-dfr-test, the DFR binaries; e.g.
#                    'R-[0-9]+\.out|cc-test'). Other pinned processes are
#                    never moved, but they do occupy their CPU
#   --max-busy PCT   a CPU is free if nothing is pinned on it, it is not
#                    reserved by run_pinned.sh and it was busy less than
#                    PCT% during 1 s (default 20)
#   --cpus LIST      move only onto these CPUs (e.g. 0-95,192-287)
#
# Processes started through run_pinned.sh (resumable bench_dfr.sh) hold a
# lock on their CPU and are never moved: the lock would point to the wrong
# CPU. Only your own processes can be moved (or all of them as root).
#
set -euo pipefail

APPLY=0
WATCH=0
PATTERN='R-[0-9]+(_[0-9]+)?\.out|bike-dfr-test'
MAX_BUSY=20
ONLY_CPUS=""
LOCK_DIR="${BIKE_CPU_LOCK_DIR:-/tmp/bike-cpu-locks-$(id -u)}"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --apply)    APPLY=1; shift ;;
        --watch)    WATCH="${2:?--watch vuole i secondi}"; shift 2 ;;
        --pattern)  PATTERN="${2:?--pattern vuole una regex}"; shift 2 ;;
        --max-busy) MAX_BUSY="${2:?--max-busy vuole una percentuale}"; shift 2 ;;
        --cpus)     ONLY_CPUS="${2:?--cpus vuole una lista}"; shift 2 ;;
        -h|--help)  sed -n '2,29p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *)          echo "opzione sconosciuta: $1 (vedi --help)" >&2; exit 1 ;;
    esac
done
[[ "$WATCH" =~ ^[0-9]+$ ]] || { echo "--watch vuole un numero intero di secondi" >&2; exit 1; }
[[ "$MAX_BUSY" =~ ^[0-9]+$ ]] || { echo "--max-busy vuole un intero" >&2; exit 1; }

# "0-3,8" -> one CPU per line
expand() { tr ',' '\n' <<< "$1" | while IFS=- read -r a b; do [[ -n "$a" ]] && seq "$a" "${b:-$a}"; done; }

read_stat() {
    awk '/^cpu[0-9]+ / { idle = $5 + $6; t = 0; for (i = 2; i <= NF; i++) t += $i; print substr($1, 4), idle, t }' /proc/stat
}

one_pass() {
    # ------------------------------------------------------------------------
    # Pinned processes (affinity = one CPU), kernel threads excluded (no Vm*
    # lines in their status): pid name cpu
    # ------------------------------------------------------------------------
    local -A ON=()          # cpu -> "pid pid ..."  (every pinned process)
    local -A NAME=()        # pid -> name
    local -A MOVABLE=()     # pid -> 1 if it matches PATTERN and has no lock
    local pid name cpu
    while read -r pid name cpu; do
        ON[$cpu]="${ON[$cpu]:-}${ON[$cpu]:+ }$pid"
        NAME[$pid]="$name"
        if [[ "$name" =~ ^($PATTERN)$ ]] &&
           ! ls -l "/proc/$pid/fd" 2>/dev/null | grep -q 'bike-cpu-locks'; then
            MOVABLE[$pid]=1
        fi
    done < <(awk '
        FNR == 1 { if (prev != "" && vm && cpu ~ /^[0-9]+$/) print pid, name, cpu
                   prev = FILENAME; vm = 0; cpu = ""; name = "?"; pid = "" }
        /^Name:/               { name = $2 }
        /^Pid:/                { pid = $2 }
        /^VmSize:/             { vm = 1 }
        /^Cpus_allowed_list:/  { cpu = $2 }
        END { if (prev != "" && vm && cpu ~ /^[0-9]+$/) print pid, name, cpu }
    ' /proc/[0-9]*/status 2>/dev/null || true)

    # CPUs reserved by run_pinned.sh
    local -A LOCKED=()
    local f c
    if [[ -d "$LOCK_DIR" ]]; then
        for f in "$LOCK_DIR"/cpu-*.lock; do
            [[ -e "$f" ]] || continue
            c="${f##*/cpu-}"; c="${c%.lock}"
            flock -n "$f" true 2>/dev/null || LOCKED[$c]=1
        done
    fi

    # ------------------------------------------------------------------------
    # Load over 1 s
    # ------------------------------------------------------------------------
    local -A I0=() T0=() BUSY=()
    local i t dt di
    while read -r c i t; do I0[$c]=$i; T0[$c]=$t; done < <(read_stat)
    sleep 1
    while read -r c i t; do
        dt=$(( t - ${T0[$c]:-0} )); di=$(( i - ${I0[$c]:-0} ))
        BUSY[$c]=$(( dt > 0 ? 100 * (dt - di) / dt : 100 ))
    done < <(read_stat)

    # Free CPUs, least loaded first, among those this shell may use
    local allowed
    allowed="${ONLY_CPUS:-$(taskset -cp $$ | awk -F': ' '{print $2}')}"
    local free=()
    while read -r c; do
        [[ -z "${ON[$c]:-}" && -z "${LOCKED[$c]:-}" ]] || continue
        (( ${BUSY[$c]:-100} < MAX_BUSY )) || continue
        free+=("$c")
    done < <(for c in $(expand "$allowed"); do echo "${BUSY[$c]:-100} $c"; done | sort -n | awk '{print $2}')

    # ------------------------------------------------------------------------
    # On every CPU with more than one process: keep one (a process that may
    # not be moved, if there is one), move the movable others
    # ------------------------------------------------------------------------
    local shared=0 moves=0 missing=0 stuck=0 next=0 dst cmd keep
    local pids others
    for cpu in $(printf '%s\n' "${!ON[@]}" | sort -n); do
        read -r -a pids <<< "${ON[$cpu]}"
        (( ${#pids[@]} > 1 )) || continue
        shared=$((shared + 1))
        keep=""
        for pid in "${pids[@]}"; do
            [[ -z "${MOVABLE[$pid]:-}" ]] && { keep="$pid"; break; }
        done
        [[ -n "$keep" ]] || keep="${pids[0]}"
        echo "CPU $cpu: ${#pids[@]} processi ($(for p in "${pids[@]}"; do printf '%s(%s) ' "${NAME[$p]}" "$p"; done | sed 's/ $//')), resta $keep"
        for pid in "${pids[@]}"; do
            [[ "$pid" == "$keep" ]] && continue
            if [[ -z "${MOVABLE[$pid]:-}" ]]; then
                echo "  PID $pid (${NAME[$pid]}): non spostabile (non corrisponde a --pattern o e' prenotato)"
                stuck=$((stuck + 1))
                continue
            fi
            if (( next >= ${#free[@]} )); then
                echo "  PID $pid: nessuna CPU libera disponibile"
                missing=$((missing + 1))
                continue
            fi
            dst="${free[$next]}"; next=$((next + 1))
            cmd="$(tr '\0' ' ' < "/proc/$pid/cmdline" 2>/dev/null | cut -c1-70)"
            if (( APPLY )); then
                if taskset -cp "$dst" "$pid" > /dev/null 2>&1; then
                    echo "  PID $pid -> CPU $dst  ($cmd)"
                    moves=$((moves + 1))
                else
                    echo "  PID $pid: spostamento fallito (processo di un altro utente o gia' terminato)"
                    stuck=$((stuck + 1))
                fi
            else
                echo "  PID $pid -> CPU $dst  ($cmd)  [simulazione]"
                moves=$((moves + 1))
            fi
        done
    done

    if (( shared == 0 )); then
        echo "$(date +%H:%M:%S) nessuna CPU condivisa (${#free[@]} CPU libere)"
    elif (( APPLY )); then
        echo "$(date +%H:%M:%S) $shared CPU condivise, $moves processi spostati"
    else
        echo "$(date +%H:%M:%S) $shared CPU condivise, $moves spostamenti proposti; rilancia con --apply per eseguirli"
    fi
    (( missing == 0 )) || echo "  $missing processi senza CPU libera (prova --max-busy piu' alto o libera delle CPU)"
    (( stuck == 0 )) || echo "  $stuck processi non spostati"
    return 0
}

if (( WATCH > 0 )); then
    trap 'echo; exit 0' INT TERM
    while :; do
        one_pass
        sleep "$WATCH"
    done
else
    one_pass
fi
