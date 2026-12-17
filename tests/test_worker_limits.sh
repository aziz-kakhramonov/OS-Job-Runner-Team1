#!/usr/bin/env bash
set -u

root=$(cd "$(dirname "$0")/.." && pwd)
team=${TEAM:-1}
work=$(mktemp -d) || exit 1
port=${PORT:-$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1]); s.close()')}
S=
W=
fails=0
total=6

cleanup() {
    if [[ -n "$W" ]]; then
        kill -TERM "$W" 2>/dev/null || true
        wait "$W" 2>/dev/null || true
    fi
    if [[ -n "$S" ]]; then
        kill -TERM "$S" 2>/dev/null || true
        wait "$S" 2>/dev/null || true
    fi
    rm -rf "$work"
}
trap cleanup EXIT

C() {
    "$root/client" 127.0.0.1 "$port" "$@"
}

status_is() {
    [[ $(C status "$1") == "$1 $2" ]]
}

wait_status() {
    local id=$1 expected=$2 limit=$3
    local end=$((SECONDS + limit))

    while (( SECONDS <= end )); do
        status_is "$id" "$expected" && return 0
        sleep 0.1
    done
    return 1
}

row() {
    local name=$1
    shift
    if "$@"; then
        echo "PASS: $name"
    else
        echo "FAIL: $name"
        fails=$((fails + 1))
    fi
}

start_services() {
    cd "$work" || return 1

    "$root/server" "$port" >server.log 2>&1 &
    S=$!

    for _ in {1..50}; do
        grep -q "server: listening on port $port" server.log && break
        kill -0 "$S" 2>/dev/null || return 1
        sleep 0.1
    done

    grep -q "server: listening on port $port" server.log || return 1

    "$root/worker" 127.0.0.1 "$port" 2 >worker.log 2>&1 &
    W=$!

    for _ in {1..50}; do
        grep -q "worker: connected" worker.log && break
        kill -0 "$W" 2>/dev/null || return 1
        sleep 0.1
    done

    grep -q "worker: connected" worker.log
}

test_startup() {
    grep -q "server: listening on port $port" server.log &&
    grep -q "worker: connected.*K=2" worker.log
}

test_exit_and_streams() {
    local a b

    a=$(C submit 'exit 3' 10) || return 1
    wait_status "$a" 'DONE 3' 4 || return 1

    b=$(C submit 'printf out; printf err >&2' 10) || return 1
    wait_status "$b" 'DONE 0' 4 || return 1

    [[ $(C fetch "$b") == outerr ]]
}

test_output_limit() {
    local id bytes

    id=$(C submit 'head -c 70000 /dev/zero' 10) || return 1
    wait_status "$id" 'DONE 0' 5 || return 1

    C fetch "$id" > "$work/output.bin" || return 1
    bytes=$(wc -c < "$work/output.bin")

    [[ "$bytes" -eq 65536 ]]
}

test_timeout() {
    local id

    id=$(C submit 'sleep 30' 2) || return 1
    wait_status "$id" 'KILLED TIMEOUT' 8 || return 1

    ! pgrep -f '^sleep 30$' >/dev/null
}

test_cancel() {
    local id result

    id=$(C submit 'sleep 30' 60) || return 1
    wait_status "$id" RUNNING 4 || return 1

    result=$(C cancel "$id") || return 1
    [[ "$result" == "$id CANCELLED" ]] || return 1
    status_is "$id" CANCELLED || return 1

    ! pgrep -f '^sleep 30$' >/dev/null
}

test_concurrency() {
    local ids=() i end count
    local running queued all

    for i in 1 2 3; do
        ids[$i]=$(C submit "sleep 20; echo parallel-$i" 60) || return 1
    done

    end=$((SECONDS + 5))
    running=0
    queued=0

    while (( SECONDS <= end )); do
        running=0
        queued=0

        for i in 1 2 3; do
            case "$(C status "${ids[$i]}")" in
                "${ids[$i]} RUNNING") running=$((running + 1)) ;;
                "${ids[$i]} QUEUED") queued=$((queued + 1)) ;;
            esac
        done

        if (( running == 2 && queued == 1 )); then
            break
        fi
        sleep 0.1
    done

    (( running == 2 && queued == 1 )) || return 1

    # Give both running jobs time to exec their sleep commands.
    end=$((SECONDS + 3))
    count=0

    while (( SECONDS <= end )); do
        count=$(pgrep -fc '^sleep 20$' || true)
        (( count == 2 )) && break
        sleep 0.1
    done

    [[ "$count" -eq 2 ]] || return 1

    for i in 1 2 3; do
        wait_status "${ids[$i]}" 'DONE 0' 30 || return 1
        [[ $(C fetch "${ids[$i]}") == "parallel-$i" ]] || return 1
    done

    ! pgrep -f '^sleep 20$' >/dev/null
}

echo "Building project..."
make -C "$root" TEAM="$team" >/dev/null || exit 1

echo "Starting isolated server and worker (K=2)..."
start_services || {
    echo "ERROR: could not start server/worker"
    echo "--- server.log ---"
    cat "$work/server.log" 2>/dev/null || true
    echo "--- worker.log ---"
    cat "$work/worker.log" 2>/dev/null || true
    exit 1
}

echo
echo "Running Worker & Limits tests..."
row "Server and worker startup, K=2" test_startup
row "Exit code and stdout/stderr" test_exit_and_streams
row "Output limit: exactly 65536 bytes" test_output_limit
row "Timeout and process cleanup" test_timeout
row "Cancellation and process cleanup" test_cancel
row "K=2 concurrency and queued job" test_concurrency

echo
echo "$((total - fails))/$total tests passed"
(( fails == 0 ))
