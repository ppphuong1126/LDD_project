#!/bin/bash

set -o pipefail

TEST_DIR="$(cd "$(dirname "$0")" && pwd)"
LOG_DIR="$TEST_DIR/logs"
LOG_FILE="$LOG_DIR/test_$(date +%Y%m%d_%H%M%S).log"

mkdir -p "$LOG_DIR"

if [ ! -x "$TEST_DIR/test_all" ]; then
    make -C "$TEST_DIR" || exit 1
fi

if [ ! -e /dev/sbpipe0 ]; then
    echo "Device /dev/sbpipe0 not found"
    exit 1
fi

sudo "$TEST_DIR/test_all" 2>&1 | tee "$LOG_FILE"
RESULT=${PIPESTATUS[0]}

exit "$RESULT"
