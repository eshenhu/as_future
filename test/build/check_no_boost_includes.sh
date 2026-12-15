#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 eshenhu
#
# AS-OP-006: fails if one of the given headers includes a Boost header.
status=0
for header in "$@"; do
    if grep -nE '^[[:space:]]*#[[:space:]]*include[[:space:]]*[<"]boost/' "$header"; then
        echo "AS-OP-006: $header includes a Boost header" >&2
        status=1
    fi
done
exit $status
