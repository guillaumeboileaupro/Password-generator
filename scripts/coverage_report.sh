#!/usr/bin/env bash

export LC_ALL=C

set -euo pipefail

minimum="${1:-}"
report_file="$(mktemp)"
trap 'rm -f "$report_file"' EXIT

gcov -b password-core-tests-password_core.gcno >"$report_file"

extract_metric() {
    local metric="$1"
    awk -v file="password_core.cpp" -v metric="$metric" '
        $0 == "File \047" file "\047" { in_file = 1; next }
        in_file && index($0, metric ":") == 1 { print; exit }
        in_file && /^File / { exit }
    ' "$report_file"
}

extract_percentage() {
    printf '%s\n' "$1" | awk -F '[:%]' '{ print $2 }'
}

check_metric() {
    local label="$1"
    local summary="$2"
    local actual

    actual="$(extract_percentage "$summary")"

    if ! awk -v actual="$actual" -v minimum="$minimum" 'BEGIN { exit !(actual + 0 >= minimum + 0) }'; then
        printf 'Coverage check failed: password_core.cpp %s %.2f%% is below %.2f%%\n' \
            "$label" "$actual" "$minimum" >&2
        return 1
    fi

    printf 'Coverage check passed: password_core.cpp %s %.2f%% >= %.2f%%\n' \
        "$label" "$actual" "$minimum"
}

line_summary="$(extract_metric "Lines executed")"
branch_summary="$(extract_metric "Branches executed")"
taken_summary="$(extract_metric "Taken at least once")"
call_summary="$(extract_metric "Calls executed")"

printf '%s\n' "$line_summary"
printf '%s\n' "$branch_summary"
printf '%s\n' "$taken_summary"
printf '%s\n' "$call_summary"

if [[ -n "$minimum" ]]; then
    failures=0

    check_metric "line coverage" "$line_summary" || failures=1
    check_metric "taken-branch coverage" "$taken_summary" || failures=1
    check_metric "call coverage" "$call_summary" || failures=1

    if [[ "$failures" -ne 0 ]]; then
        exit 1
    fi
fi
