#!/usr/bin/env bash
# bench_all.sh — banc complet epoll / io_uring avec perf, résultats dans un fichier.
#
# Usage (à lancer en root pour perf et ulimit) :
#   sudo ./bench_all.sh <label> [binaire]
#   ex : sudo ./bench_all.sh epoll ./server
#        sudo ./bench_all.sh io_uring ./server
#
# Variables réglables :
#   RUNS=3        nombre de passes par test
#   N=1000000     requêtes par test redis-benchmark
#   TIME=30       durée (s) des tests memtier
#   KEYS=100000   nombre de clés (r100k et memtier)
#   SERVER_CPU=0  cœur du serveur
#   CLIENT_CPU=1-3 cœurs du client
#   PORT=1234
#   PERF=perf     chemin de perf

set -u

LABEL="${1:?usage: sudo $0 <label> [binaire]}"
BIN="${2:-./server}"
RUNS="${RUNS:-3}"
N="${N:-1000000}"
TIME="${TIME:-30}"
KEYS="${KEYS:-100000}"
SERVER_CPU="${SERVER_CPU:-0}"
CLIENT_CPU="${CLIENT_CPU:-1-3}"
PORT="${PORT:-1234}"
PERF="${PERF:-perf}"

STAMP=$(date +%Y%m%d_%H%M%S)
OUT="bench_${LABEL}_${STAMP}.txt"
TMP=$(mktemp -d)
EVENTS="task-clock,context-switches,cpu-migrations,page-faults,cycles,instructions"
SERVER_PID=""

# ---------- vérifications ----------
[ "$(id -u)" -eq 0 ] || { echo "Lance ce script avec sudo (perf + ulimit)."; exit 1; }
for t in "$PERF" redis-benchmark memtier_benchmark taskset; do
    command -v "$t" >/dev/null || { echo "Outil manquant : $t"; exit 1; }
done
[ -x "$BIN" ] || { echo "Binaire introuvable : $BIN"; exit 1; }
ulimit -n 65536 2>/dev/null || ulimit -n "$(ulimit -Hn)"

cleanup() { [ -n "$SERVER_PID" ] && kill "$SERVER_PID" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT

log() { echo "$*" | tee -a "$OUT"; }

start_server() {
    taskset -c "$SERVER_CPU" "$BIN" >/dev/null 2>"$TMP/server.err" &
    SERVER_PID=$!
    for _ in $(seq 50); do  # attend que le port réponde (5 s max)
        redis-cli -p "$PORT" PING >/dev/null 2>&1 && return 0
        sleep 0.1
    done
    echo "Le serveur ne démarre pas :"; cat "$TMP/server.err"; exit 1
}

stop_server() {
    kill "$SERVER_PID" 2>/dev/null; wait "$SERVER_PID" 2>/dev/null; SERVER_PID=""
    sleep 1  # laisse le port se libérer
}

# perf CSV -> "cpu_ms ctx migr faults cycles instr"
perf_values() {
    awk -F, '
        $3 ~ /^task-clock/       {cpu=$1}
        $3 ~ /^context-switches/ {cs=$1}
        $3 ~ /^cpu-migrations/   {mig=$1}
        $3 ~ /^page-faults/      {pf=$1}
        $3 ~ /^cycles/           {cyc=$1}
        $3 ~ /^instructions/     {ins=$1}
        END {printf "%s %s %s %s %s %s", cpu, cs, mig, pf, cyc, ins}' "$1"
}

# Ligne de résultat : test, débit, latences, coût par requête
report() {  # $1 test  $2 ops/s  $3 p50  $4 p99  $5 total_req  $6 fichier perf
    read -r cpu cs mig pf cyc ins <<<"$(perf_values "$6")"
    awk -v t="$1" -v ops="$2" -v p50="$3" -v p99="$4" -v n="$5" \
        -v cpu="$cpu" -v cs="$cs" -v mig="$mig" -v pf="$pf" -v cyc="$cyc" -v ins="$ins" 'BEGIN{
        us  = (n > 0 && cpu != "") ? cpu * 1000 / n : 0
        ipr = (n > 0 && ins ~ /^[0-9]/) ? ins / n : 0
        cpr = (n > 0 && cyc ~ /^[0-9]/) ? cyc / n : 0
        ipc = (cyc ~ /^[0-9]/ && cyc > 0 && ins ~ /^[0-9]/) ? ins / cyc : 0
        printf "%-22s %12.0f %9s %9s %10.2f %10.0f %10.0f %6.2f %10s %6s %7s\n",
               t, ops, p50, p99, us, ipr, cpr, ipc, cs, mig, pf }' | tee -a "$OUT"
}

# ---------- redis-benchmark ----------
run_rb() {  # $1 nom  $2.. args redis-benchmark
    local name=$1; shift
    for r in $(seq "$RUNS"); do
        start_server
        "$PERF" stat -x, -e "$EVENTS" -o "$TMP/perf.csv" -p "$SERVER_PID" -- \
            taskset -c "$CLIENT_CPU" redis-benchmark -h 127.0.0.1 -p "$PORT" \
            -t set,get -n "$N" --csv "$@" > "$TMP/rb.csv" 2>/dev/null
        stop_server
        # une ligne par commande (SET, GET) ; le perf couvre les deux
        local tot=$((N * 2))
        local ops p50 p99
        ops=$(awk -F'"' 'NR>1 && $2!="" {s+=$4; c++} END{if(c) printf "%.0f", s/c}' "$TMP/rb.csv")
        p50=$(awk -F'"' 'NR>1 && $2!="" {s+=$10; c++} END{if(c) printf "%.3f", s/c}' "$TMP/rb.csv")
        p99=$(awk -F'"' 'NR>1 && $2!="" {s+=$14; c++} END{if(c) printf "%.3f", s/c}' "$TMP/rb.csv")
        report "rb_${name}#${r}" "${ops:-0}" "${p50:--}" "${p99:--}" "$tot" "$TMP/perf.csv"
        sed "s/^/    /" "$TMP/rb.csv" >> "$OUT"
    done
}

# ---------- memtier ----------
MT_BASE=(-s 127.0.0.1 -p "$PORT" --protocol=redis --hide-histogram)

prefill() {
    memtier_benchmark "${MT_BASE[@]}" --ratio=1:0 --key-pattern=P:P \
        --key-maximum="$KEYS" --requests=allkeys -t 2 -c 10 --data-size=32 >/dev/null 2>&1
}

run_mt() {  # $1 nom  $2.. args memtier
    local name=$1; shift
    for r in $(seq "$RUNS"); do
        start_server
        prefill
        "$PERF" stat -x, -e "$EVENTS" -o "$TMP/perf.csv" -p "$SERVER_PID" -- \
            taskset -c "$CLIENT_CPU" memtier_benchmark "${MT_BASE[@]}" \
            -t 3 -c 17 --test-time="$TIME" --ratio=1:10 \
            --key-maximum="$KEYS" --key-pattern=R:R --data-size=32 \
            --distinct-client-seed --randomize "$@" > "$TMP/mt.txt" 2>&1
        stop_server
        # Totals : Ops/sec Hits Misses Avg p50 p99 p99.9 KB/sec
        local line ops p50 p99 tot
        line=$(tr '\r' '\n' < "$TMP/mt.txt" | grep '^Totals' | tail -1)
        ops=$(echo "$line" | awk '{print $2}')
        p50=$(echo "$line" | awk '{print $6}')
        p99=$(echo "$line" | awk '{print $7}')
        tot=$(awk -v o="${ops:-0}" -v t="$TIME" 'BEGIN{printf "%.0f", o*t}')
        report "mt_${name}#${r}" "${ops:-0}" "${p50:--}" "${p99:--}" "$tot" "$TMP/perf.csv"
        tr '\r' '\n' < "$TMP/mt.txt" | grep -E '^(Sets|Gets|Totals)|warning' | sed "s/^/    /" >> "$OUT"
    done
}

# ---------- en-tête ----------
{
    echo "=== Banc $LABEL — $(date) ==="
    echo "binaire  : $BIN"
    echo "git      : $(git rev-parse --abbrev-ref HEAD 2>/dev/null) $(git rev-parse --short HEAD 2>/dev/null)"
    echo "kernel   : $(uname -r)"
    echo "cpu      : $(grep -m1 'model name' /proc/cpuinfo | cut -d: -f2 | xargs) ($(nproc) cœurs vus)"
    echo "réglages : RUNS=$RUNS N=$N TIME=${TIME}s KEYS=$KEYS serveur=CPU$SERVER_CPU client=CPU$CLIENT_CPU"
    echo
    printf "%-22s %12s %9s %9s %10s %10s %10s %6s %10s %6s %7s\n" \
        test "ops/s" "p50(ms)" "p99(ms)" "µs/req" "instr/req" "cycl/req" "IPC" "ctx-sw" "migr" "pgfault"
} | tee "$OUT"

# ---------- les tests ----------
run_rb pipeline -P 16 -c 50
run_rb c2000    -c 2000
run_rb r100k    -P 16 -c 50 -r "$KEYS"
run_mt c51
run_mt c51_P16  --pipeline=16

log ""
log "µs/req = CPU du serveur par requête (task-clock / nb requêtes) — à comparer entre versions."
log "Résultats : $OUT"
