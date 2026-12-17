#!/usr/bin/env bash
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
PORT=${PORT:-5502}
WORK=$(mktemp -d)

S=""
W=""

cleanup() {
    if [[ -n "$W" ]]; then
        kill -TERM "$W" 2>/dev/null || true
        wait "$W" 2>/dev/null || true
    fi

    if [[ -n "$S" ]]; then
        kill -TERM "$S" 2>/dev/null || true
        wait "$S" 2>/dev/null || true
    fi

    rm -rf "$WORK"
}

trap cleanup EXIT

cd "$WORK"

c() {
    timeout 3 "$ROOT/client" 127.0.0.1 "$PORT" "$@"
}

assert_equal() {
    if [[ "$1" != "$2" ]]; then
        echo "FAIL: expected '$2', got '$1'"
        exit 1
    fi

    echo "PASS: $2"
}

wait_status() {
    local id="$1"
    local expected="$2"

    for ((i=0; i<150; i++)); do
        if [[ "$(c status "$id")" == "$expected" ]]; then
            echo "PASS: $expected"
            return 0
        fi
        sleep 0.1
    done

    echo "FAIL: $expected"
    exit 1
}

echo "=== Starting server and worker ==="

"$ROOT/server" "$PORT" > server.log 2>&1 &
S=$!
sleep 0.5
kill -0 "$S"

"$ROOT/worker" 127.0.0.1 "$PORT" 1 > worker.log 2>&1 &
W=$!
sleep 0.5

echo "=== Completed job ==="

A=$(c submit 'echo completed-A' 10)

wait_status "$A" "$A DONE 0"
assert_equal "$(c fetch "$A")" "completed-A"

echo "=== Running and queued jobs ==="

B=$(c submit 'sleep 8; echo recovered-B' 30)
wait_status "$B" "$B RUNNING"

C=$(c submit 'echo recovered-C' 10)
assert_equal "$(c status "$C")" "$C QUEUED"

echo "=== Simulating server crash ==="

kill -KILL "$S"
wait "$S" 2>/dev/null || true
S=""

kill -TERM "$W" 2>/dev/null || true
wait "$W" 2>/dev/null || true
W=""

echo "=== Restarting server without worker ==="

"$ROOT/server" "$PORT" >> server.log 2>&1 &
S=$!
sleep 0.5
kill -0 "$S"

echo "=== Checking restored states ==="

assert_equal "$(c status "$A")" "$A DONE 0"
assert_equal "$(c fetch "$A")" "completed-A"
assert_equal "$(c status "$B")" "$B QUEUED"
assert_equal "$(c status "$C")" "$C QUEUED"

echo "=== Restarting worker ==="

"$ROOT/worker" 127.0.0.1 "$PORT" 1 >> worker.log 2>&1 &
W=$!

wait_status "$B" "$B DONE 0"
assert_equal "$(c fetch "$B")" "recovered-B"

wait_status "$C" "$C DONE 0"
assert_equal "$(c fetch "$C")" "recovered-C"

echo "=== Checking ID continuity ==="

D=$(c submit 'echo new-job' 10)

assert_equal "$D" "T1-4"
wait_status "$D" "$D DONE 0"
assert_equal "$(c fetch "$D")" "new-job"

echo "=== Journal contents ==="
cat jobs.log

echo "=== ALL RECOVERY CHECKS PASSED ==="
