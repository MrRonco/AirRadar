#!/usr/bin/env bash
# Browser tests for the web console. Uses the globally installed playwright
# package (npm i -g playwright && npx playwright install chromium).
set -euo pipefail
cd "$(dirname "$0")"
export NODE_PATH="${NODE_PATH:-$(npm root -g)}"
rc=0
for t in *.test.cjs; do node "$t" || rc=1; done
exit $rc
