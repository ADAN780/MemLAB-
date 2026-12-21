#!/bin/bash
# MemLab smoke test. Needs only bash and curl (no jq).
# Start the app first:  docker compose up --build
BASE="${1:-http://localhost:3000}"
FAILS=0

check() {  # check "name" "text to search" "text that must be inside"
  if echo "$2" | grep -q -F -- "$3"; then
    echo "PASS: $1"
  else
    echo "FAIL: $1"
    echo "      got: $2"
    FAILS=$((FAILS + 1))
  fi
}

# 1. health
R=$(curl -s "$BASE/api/health")
check "health database up" "$R" '"database":"up"'
check "health core found" "$R" '"core":"found"'

# 2. simulate first_fit
REQ='{"mode":"allocation","algorithm":"first_fit","blocks":[100,500,200,300,600],"processes":[212,417,112,426]}'
R=$(curl -s -X POST "$BASE/api/simulate" -H "Content-Type: application/json" -d "$REQ")
check "simulate first_fit total_free is 959" "$R" '"total_free":959'

# 3. login as the demo user
R=$(curl -s -X POST "$BASE/api/login" -H "Content-Type: application/json" \
  -d '{"email":"demo@memlab.test","password":"Demo1234"}')
check "login demo user" "$R" '"ok":true'
TOKEN=$(echo "$R" | sed -n 's/.*"token":"\([^"]*\)".*/\1/p')

# 4. save a trace
R=$(curl -s -X POST "$BASE/api/traces" -H "Content-Type: application/json" \
  -H "Authorization: Bearer $TOKEN" -d "{\"title\":\"Smoke test\",\"request\":$REQ}")
check "save trace" "$R" '"ok":true'
ID=$(echo "$R" | sed -n 's/^{"ok":true,"id":\([0-9]*\).*/\1/p')

# 5. list traces
R=$(curl -s "$BASE/api/traces" -H "Authorization: Bearer $TOKEN")
check "list traces" "$R" '"title":"Smoke test"'

# 6. open the trace we just saved (on a fresh database this is trace 1)
R=$(curl -s "$BASE/api/traces/$ID" -H "Authorization: Bearer $TOKEN")
check "open trace $ID" "$R" '"request"'

# 7. list traces without a token -> 401
CODE=$(curl -s -o /dev/null -w "%{http_code}" "$BASE/api/traces")
check "list traces without token gives 401" "$CODE" "401"

# 8. bad request -> 400
CODE=$(curl -s -o /dev/null -w "%{http_code}" -X POST "$BASE/api/simulate" \
  -H "Content-Type: application/json" -d '{"mode":"allocation","algorithm":"first_fit","blocks":[0],"processes":[1]}')
check "bad request gives 400" "$CODE" "400"

echo
if [ "$FAILS" -eq 0 ]; then echo "ALL CHECKS PASSED"; else echo "$FAILS CHECK(S) FAILED"; exit 1; fi
