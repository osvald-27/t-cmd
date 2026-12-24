#!/usr/bin/env bash
# Integration tests for t-cmd. Run from the repo root with: make test
set -uo pipefail

BIN="./build/t-cmd"
MOCK_PORT=15023
PASS=0
FAIL=0
LISTENER_PID=""
MOCK_PID=""

cleanup() {
    [ -n "$LISTENER_PID" ] && kill -INT "$LISTENER_PID" 2>/dev/null
    [ -n "$MOCK_PID" ] && kill "$MOCK_PID" 2>/dev/null
    wait 2>/dev/null
}
trap cleanup EXIT

ok()   { echo "[PASS] $1"; PASS=$((PASS + 1)); }
bad()  { echo "[FAIL] $1"; FAIL=$((FAIL + 1)); }

expect_rc() {   # name expected actual
    if [ "$3" -eq "$2" ]; then ok "$1"; else bad "$1 (wanted exit $2, got $3)"; fi
}

if [ ! -x "$BIN" ]; then
    echo "Build first with: make"
    exit 1
fi

echo "=== t-cmd tests ==="

# 1. Command line checks
$BIN >/dev/null 2>&1;                          expect_rc "no arguments is an error" 2 $?
$BIN tests/sample_local.txt -n abc >/dev/null 2>&1; expect_rc "bad port is an error" 2 $?
$BIN tests/sample_local.txt -d -5 >/dev/null 2>&1;  expect_rc "bad delay is an error" 2 $?
$BIN --help >/dev/null 2>&1;                   expect_rc "help exits cleanly" 0 $?
$BIN --version >/dev/null 2>&1;                expect_rc "version exits cleanly" 0 $?
OUTPUT=$($BIN -V 2>/dev/null); RC=$?
expect_rc "short version flag exits cleanly" 0 $RC
echo "$OUTPUT" | grep -q "^t-cmd " && ok "version output starts with t-cmd" || bad "version output is wrong"
$BIN --listen tests/sample_local.txt >/dev/null 2>&1; expect_rc "listen with a file is an error" 2 $?
$BIN /nonexistent_file.txt >/dev/null 2>&1;    expect_rc "missing file is an IO error" 3 $?

# 2. Dispatch with no worker running
$BIN tests/sample_local.txt >/dev/null 2>&1;   expect_rc "no worker gives an IPC error" 4 $?

# 3. Local terminal to terminal
$BIN --listen > /tmp/tcmd_listener_test.log 2>&1 &
LISTENER_PID=$!
sleep 0.4

OUTPUT=$($BIN tests/sample_local.txt 2>&1); RC=$?
expect_rc "batch with a failing line exits 1" 1 $RC
echo "$OUTPUT" | grep -q "Step 3: continued after the failure" && ok "batch carried on after the failure" || bad "batch stopped after the failure"
echo "$OUTPUT" | grep -q "Total: 3 | Succeeded: 2 | Failed: 1" && ok "summary counts are right" || bad "summary counts are wrong"
grep -q "Step 3" /tmp/tcmd_listener_test.log && ok "worker terminal also showed the output" || bad "worker terminal missed the output"

OUTPUT=$($BIN tests/sample_crlf.txt 2>&1); RC=$?
expect_rc "CRLF file runs clean" 0 $RC
echo "$OUTPUT" | grep -q "Total: 2 | Succeeded: 2 | Failed: 0" && ok "CRLF file, blanks and comments skipped" || bad "CRLF file parsed wrongly"
echo "$OUTPUT" | grep -q $'\r' && bad "a stray CR reached the output" || ok "no stray CR in the output"

$BIN --listen >/dev/null 2>&1;                 expect_rc "second worker is refused" 4 $?

SOCK="/tmp/t-cmd-$(id -u).sock"
kill -INT "$LISTENER_PID"; wait "$LISTENER_PID" 2>/dev/null; LISTENER_PID=""
[ ! -e "$SOCK" ] && ok "Ctrl+C removed the socket" || bad "socket was left behind"

# 4. Stub protocols
$BIN tests/sample_vyos.txt -n 8443 -p https >/dev/null 2>&1;  expect_rc "https stub gives code 7" 7 $?
$BIN tests/sample_vyos.txt -n 8080 -p gopher >/dev/null 2>&1; expect_rc "unknown protocol gives code 7" 7 $?

# 5. Telnet against the mock console (needs python3)
if command -v python3 >/dev/null 2>&1; then
    python3 tools/mock_vyos.py "$MOCK_PORT" >/dev/null 2>&1 &
    MOCK_PID=$!
    sleep 0.6

    OUTPUT=$($BIN tests/sample_telnet.txt -n "$MOCK_PORT" -p telnet -d 20 2>&1); RC=$?
    expect_rc "telnet batch with a bad line exits 1" 1 $RC
    echo "$OUTPUT" | grep -q "logged in as 'vyos'" && ok "telnet login worked" || bad "telnet login failed"
    echo "$OUTPUT" | grep -q "Total: 3 | Clean: 2 | Flagged: 1" && ok "telnet summary is right" || bad "telnet summary is wrong"
    echo "$OUTPUT" | grep -q "show interfaces" && ok "telnet carried on after the flagged line" || bad "telnet stopped early"

    OUTPUT=$($BIN tests/sample_telnet.txt --ip 127.0.0.1 -n "$MOCK_PORT" -d 20 2>&1); RC=$?
    expect_rc "--ip together with -n works" 1 $RC

    OUTPUT=$($BIN tests/sample_telnet.txt -ip 127.0.0.1 -n "$MOCK_PORT" -d 20 2>&1); RC=$?
    expect_rc "-ip with a single dash works like --ip" 1 $RC
    echo "$OUTPUT" | grep -q "logged in as 'vyos'" && ok "-ip reached the right host" || bad "-ip did not reach 127.0.0.1"

    $BIN tests/sample_telnet.txt -i 127.0.0.1 -n "$MOCK_PORT" -d 20 >/dev/null 2>&1
    expect_rc "-i still works" 1 $?

    $BIN tests/sample_telnet.txt -n "$MOCK_PORT" -u -ip -d 20 >/dev/null 2>&1
    expect_rc "-ip as the value of -u is left alone" 6 $?

    $BIN tests/sample_telnet.txt -n "$MOCK_PORT" -u wrong -w wrong >/dev/null 2>&1
    expect_rc "wrong login gives code 6" 6 $?

    # The same console with every control sequence cut across two reads
    SPLIT_PORT=$((MOCK_PORT + 1))
    python3 tools/mock_vyos.py "$SPLIT_PORT" --split > /tmp/tcmd_mock_split.log 2>&1 &
    SPLIT_PID=$!
    sleep 0.6

    OUTPUT=$($BIN tests/sample_telnet.txt -n "$SPLIT_PORT" -p telnet -d 20 2>&1); RC=$?
    kill "$SPLIT_PID" 2>/dev/null; wait "$SPLIT_PID" 2>/dev/null
    expect_rc "split telnet batch with a bad line exits 1" 1 $RC
    echo "$OUTPUT" | grep -q "Total: 3 | Clean: 2 | Flagged: 1" && ok "split telnet summary is right" || bad "split telnet summary is wrong"
    STRAY=$(printf '%s' "$OUTPUT" | LC_ALL=C tr -cd '\360-\376' | wc -c)
    [ "$STRAY" -eq 0 ] && ok "no stray control bytes from split sequences" || bad "$STRAY stray control bytes in the output"
    echo "$OUTPUT" | grep -q "leak" && bad "split subnegotiation leaked into the output" || ok "split subnegotiation was dropped"
    BYTE_LINES=$(echo "$OUTPUT" | LC_ALL=C grep -cF $'byte [\xff] sub [] end')
    [ "$BYTE_LINES" -eq 3 ] && ok "split IAC IAC came through as one 0xFF byte" || bad "split IAC IAC was lost or doubled"
    if grep -q "refused: DONT 1" /tmp/tcmd_mock_split.log && grep -q "refused: WONT 24" /tmp/tcmd_mock_split.log; then
        ok "split option offers were refused"
    else
        bad "split option offers went unanswered"
    fi
    [ "$(grep -c "refused: WONT 31" /tmp/tcmd_mock_split.log)" -eq 3 ] && ok "offer split across two commands was refused" || bad "offer split across two commands went unanswered"
else
    echo "[SKIP] python3 not found, telnet tests skipped"
fi

$BIN tests/sample_vyos.txt -n 1 -p telnet >/dev/null 2>&1; expect_rc "closed port gives code 5" 5 $?

# 6. HTTP against the mock server (needs python3)
if command -v python3 >/dev/null 2>&1; then
    HTTP_PORT=$((MOCK_PORT + 10))
    python3 tools/mock_http.py "$HTTP_PORT" >/dev/null 2>&1 &
    HTTP_PID=$!
    sleep 0.5

    TMP_HTTP_BATCH=$(mktemp)
    cat <<'EOF' > "$TMP_HTTP_BATCH"
configure
set system banner pre-login "Hello 'world' & $USER \ test"
set bogus option
commit
EOF

    OUTPUT=$($BIN "$TMP_HTTP_BATCH" -n "$HTTP_PORT" -p http -d 10 2>&1); RC=$?
    expect_rc "http batch with a bad line exits 1" 1 $RC
    echo "$OUTPUT" | grep -q "Total: 4 | Clean: 3 | Flagged: 1" && ok "http summary is right" || bad "http summary is wrong"
    echo "$OUTPUT" | grep -Fq 'set system banner pre-login "Hello '\''world'\'' & $USER \ test"' && ok "http quotes and special chars arrived intact" || bad "http mangled quotes or special chars"
    echo "$OUTPUT" | grep -q "commit" && ok "http carried on after the 400 error" || bad "http stopped early"

    kill "$HTTP_PID" 2>/dev/null; wait "$HTTP_PID" 2>/dev/null

    # Chunked Transfer-Encoding + Bearer token auth
    CHUNK_PORT=$((HTTP_PORT + 1))
    python3 tools/mock_http.py "$CHUNK_PORT" --chunked --token secret-key >/dev/null 2>&1 &
    CHUNK_PID=$!
    sleep 0.5

    OUTPUT=$($BIN tests/sample_vyos.txt -n "$CHUNK_PORT" -p http -w secret-key -d 10 2>&1); RC=$?
    expect_rc "http chunked response with valid token exits 0" 0 $RC
    echo "$OUTPUT" | grep -q "Total: 5 | Clean: 5 | Flagged: 0" && ok "http chunked summary is right" || bad "http chunked summary is wrong"

    OUTPUT=$($BIN tests/sample_vyos.txt -n "$CHUNK_PORT" -p http -w wrong-key -d 10 2>&1); RC=$?
    expect_rc "http 401 unauthorized flags lines and exits 1" 1 $RC
    echo "$OUTPUT" | grep -q "Unauthorized: invalid API token" && ok "http 401 body surfaced to user" || bad "http 401 body missing"

    kill "$CHUNK_PID" 2>/dev/null; wait "$CHUNK_PID" 2>/dev/null
    rm -f "$TMP_HTTP_BATCH"
else
    echo "[SKIP] python3 not found, http tests skipped"
fi

$BIN tests/sample_vyos.txt -n 1 -p http >/dev/null 2>&1; expect_rc "http closed port gives code 5" 5 $?

echo "=== $PASS passed, $FAIL failed ==="
[ "$FAIL" -eq 0 ]
