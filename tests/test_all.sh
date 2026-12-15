#!/usr/bin/env bash
# Use an isolated directory; the recovery test deletes jobs.log.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
team=${TEAM:-1}
make -C "$root" TEAM="$team" >/dev/null || exit 1
work=$(mktemp -d); cd "$work" || exit 1
port=${PORT:-5000}; S= W= silent=; fails=0
cleanup(){ for p in "$silent" "$W" "$S"; do if [[ -n $p ]]; then kill -TERM "$p" 2>/dev/null || :; wait "$p" 2>/dev/null || :; fi; done; if [[ -n ${LOG_DIR:-} ]]; then mkdir -p "$LOG_DIR"; cp -a "$work"/*.log "$LOG_DIR/" 2>/dev/null || :; fi; rm -rf "$work"; }
trap cleanup EXIT
C(){ "$root/client" 127.0.0.1 "$port" "$@"; }
start_server(){ "$root/server" "$port" >>server.log 2>&1 & S=$!; sleep .2; }
start_worker(){ "$root/worker" 127.0.0.1 "$port" "${1:-1}" >>worker.log 2>&1 & W=$!; sleep .2; }
stop_worker(){ kill -TERM "$W"; wait "$W"; W=; }
stop_server(){ kill -TERM "$S"; wait "$S"; S=; }
status_is(){ [[ $(C status "$1") == "$1 $2" ]]; }
wait_status(){ local id=$1 expected=$2 limit=$3; local end=$((SECONDS+limit)); while (( SECONDS<=end )); do status_is "$id" "$expected" && return 0; sleep .1; done; return 1; }
row(){ if "$@"; then echo "PASS row $i"; else echo "FAIL row $i"; fails=$((fails+1)); fi; }
r1(){ start_server; start_worker; [[ -x $root/server && -x $root/client && -x $root/worker ]] && grep -q "server: listening on port $port" server.log && grep -q "worker: connected to 127.0.0.1:$port, K=1" worker.log; }
r2(){ local a; a=$(C submit 'echo hello' 10) && [[ $a == T"$team"-1 ]] && sleep 2 && status_is "$a" 'DONE 0' && [[ $(C fetch "$a") == hello ]]; }
r3(){ local a b; a=$(C submit 'exit 3' 10) && b=$(C submit 'ls /nonexistent' 10) && wait_status "$a" 'DONE 3' 3 && wait_status "$b" 'DONE 2' 3 && [[ $(C fetch "$b") == *'No such file'* ]]; }
r4(){ local a; a=$(C submit 'sleep 100' 2) && sleep 4 && status_is "$a" 'KILLED TIMEOUT' && ! pgrep -xf 'sleep 100' >/dev/null; }
r5(){ local a; a=$(C submit 'sleep 30' 60) && sleep 1 && status_is "$a" RUNNING && [[ $(C cancel "$a") == "$a CANCELLED" ]] && status_is "$a" CANCELLED && ! pgrep -xf 'sleep 30' >/dev/null; }
r6(){ local ids=() a end=$((SECONDS+12)) count all; for a in 1 2 3; do ids+=("$(C submit 'sleep 3' 10)"); done; while ((SECONDS<=end)); do count=$(pgrep -xfc 'sleep 3' || :); ((count<=1))||return 1; all=1; for a in "${ids[@]}"; do status_is "$a" 'DONE 0' || all=0; done; ((all))&&return 0; sleep .5; done; return 1; }
r7(){ local pids=() a start=$SECONDS; for a in {1..8}; do C submit 'sleep 2' 10 >"id$a" & pids+=("$!"); done; for a in "${pids[@]}"; do wait "$a" || return 1; done; ((SECONDS-start<=2))||return 1; [[ $(sort -u id[1-8] | wc -l) == 8 ]]||return 1; for a in {1..8}; do wait_status "$(cat "id$a")" 'DONE 0' "$((25-SECONDS+start))"||return 1; done; }
r8(){ (exec 9<>"/dev/tcp/127.0.0.1/$port"; exec sleep 10) & silent=$!; sleep .1; local a; a=$(timeout 2 "$root/client" 127.0.0.1 "$port" submit 'echo x' 10)||return 1; kill "$silent" 2>/dev/null || :; wait "$silent" 2>/dev/null || :; silent=; wait_status "$a" 'DONE 0' 3; }
r9(){ local out rc id="T${team}-99999"; out=$(C status "$id"); rc=$?; [[ $rc == 2 && $out == "$id UNKNOWN" ]]; }
r10(){ ! ps -o stat= --ppid "$W" | grep -q '^Z'; }
r11(){ local before_s before_w a id; before_s=$(ls "/proc/$S/fd" | wc -l); before_w=$(ls "/proc/$W/fd" | wc -l); for a in {1..100}; do id=$(C submit 'echo hi' 10)||return 1; wait_status "$id" 'DONE 0' 3||return 1; done; sleep .2; local after_s after_w; after_s=$(ls "/proc/$S/fd" | wc -l); after_w=$(ls "/proc/$W/fd" | wc -l); echo "FD counts: server $before_s -> $after_s; worker $before_w -> $after_w"; [[ $before_s == "$after_s" && $before_w == "$after_w" ]]; }
r12(){ local a; a=$(C submit 'sleep 30' 60) && sleep 1 && stop_worker && sleep 2 && status_is "$a" 'KILLED SIGNAL 9' && ! pgrep -xf 'sleep 30' >/dev/null && stop_server && start_server && kill -0 "$S"; }
r13(){ stop_server; rm -f jobs.log; start_server; start_worker; local a b c d; a=$(C submit 'echo a' 10) && sleep 2 && b=$(C submit 'sleep 4' 20) && c=$(C submit 'echo c' 10) && sleep 1 || return 1; status_is "$b" RUNNING && status_is "$c" QUEUED || return 1; kill -KILL "$S"; wait "$S" 2>/dev/null || :; S=; stop_worker; start_server; start_worker; sleep 12; status_is "$a" 'DONE 0' && status_is "$b" 'DONE 0' && status_is "$c" 'DONE 0' && [[ $(C fetch "$a") == a && $(C fetch "$c") == c ]] || return 1; d=$(C submit 'echo d' 10) && [[ $d != "$a" && $d != "$b" && $d != "$c" ]]; }
for i in {1..13}; do row "r$i"; done
echo "$((13-fails))/13 passed"; ((fails==0))
