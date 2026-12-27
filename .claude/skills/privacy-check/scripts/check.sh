#!/usr/bin/env bash
# Scan for absolute paths, personal information and secrets.
# Usage: check.sh [--all]
#   (default) added lines of the staged changes
#   --all     every tracked file, as it is in the index
# Exit code: 0 = clean, 1 = findings, 2 = error
set -uo pipefail
export LC_ALL=C

die()
{
    echo "error: $1" >&2
    exit 2
}

mode="${1:-}"
[[ $# -le 1 && ( -z "$mode" || "$mode" == "--all" ) ]] || die "usage: check.sh [--all]"
root="$(git rev-parse --show-toplevel)" || die "not a git repository"
cd "$root" || die "cannot enter the repository root"

tmp="$(mktemp -d)" || die "mktemp failed"
trap 'rm -rf "$tmp"' EXIT

# Collect the targets as "file:line:text". File names are included as line 0.
if [[ "$mode" == "--all" ]]
then
    git -c core.quotepath=false ls-files > "$tmp/files" || die "git ls-files failed"
    git -c core.quotepath=false grep --cached --no-color -nI -e '' > "$tmp/lines"
    [[ $? -le 1 ]] || die "git grep failed"
else
    git -c core.quotepath=false diff --cached --name-only --diff-filter=d > "$tmp/files" || die "git diff failed"
    git -c core.quotepath=false diff --cached -U0 --no-color --no-ext-diff --no-textconv \
        --src-prefix=a/ --dst-prefix=b/ > "$tmp/diff" || die "git diff failed"
    awk '
        /^diff --git /           { header = 1; next }
        header && /^\+\+\+ /     { file = substr($0, 7); sub(/\t$/, "", file); next }
        /^@@ /                   { header = 0; split($3, pos, ","); line = substr(pos[1], 2); next }
        !header && /^\+/         { print file ":" line ":" substr($0, 2); line++ }
    ' "$tmp/diff" > "$tmp/lines" || die "awk failed"
fi
awk '{ print $0 ":0:[file name]" }' "$tmp/files" >> "$tmp/lines"

if [[ ! -s "$tmp/files" ]]
then
    echo "No files to check."
    exit 0
fi

found=0
report()
{
    if [[ -s "$tmp/hits" ]]
    then
        found=1
        echo "== $1 ($(wc -l < "$tmp/hits" | tr -d ' '))"
        cut -c1-240 "$tmp/hits"
        echo
    fi
}

# Absolute paths
grep -aE '(^|[^A-Za-z0-9])[A-Za-z]:(\\+|/)[A-Za-z0-9_.]|/(home|Users)/[A-Za-z0-9_.]|/mnt/[a-z]/|/[r]oot/|file:/{3}' \
    "$tmp/lines" > "$tmp/hits"
report "Absolute path"

# Email addresses, except for dummy and service addresses
grep -aE '[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,}' "$tmp/lines" \
    | grep -aviE 'noreply@|@([a-z0-9-]+\.)*example\.(com|org|net)|git@(github|gitlab)\.com' > "$tmp/hits"
report "Email address"

# Secrets
grep -aE -e '-----BEGIN [A-Z ]*PRIVATE KEY' \
    -e 'AKIA[0-9A-Z]{16}' \
    -e 'gh[pousr]_[A-Za-z0-9]{30,}' \
    -e 'github_pat_[A-Za-z0-9_]{30,}' \
    -e 'AIza[A-Za-z0-9_-]{35}' \
    -e 'xox[abprs]-[A-Za-z0-9-]{10,}' \
    -e '(^|[^A-Za-z0-9])sk-[A-Za-z0-9_-]{20,}' \
    -e '([Pp]assword|PASSWORD|[Ss]ecret|SECRET|[Aa]pi_?[Kk]ey|API_?KEY|[Tt]oken|TOKEN)["'\'']?[[:space:]]*[:=][[:space:]]*["'\''][^"'\'']{8,}' \
    "$tmp/lines" > "$tmp/hits"
report "Possible secret"

# Identity of the current user, taken from the environment so that it is never written here
name="$(git config user.name || true)"
email="$(git config user.email || true)"
{
    printf '%s\n' "$name" "$email" "${email%%@*}" "${USERNAME:-}" "${USER:-}" "$(hostname 2>/dev/null)"
    printf '%s\n' "$name" | tr ' ._-' '\n'
} | tr -d '\r' | awk 'length($0) >= 4' \
    | grep -viE '^(root|user|admin|administrator|runner|localhost|ubuntu)$' | sort -fu > "$tmp/identity"

if [[ -s "$tmp/identity" ]]
then
    grep -aiF -f "$tmp/identity" "$tmp/lines" | grep -avE '^LICENSE[^/:]*:' > "$tmp/hits"
    report "Name of the current user or host"
else
    echo "warning: no user name was available, the name check was skipped" >&2
fi

# Binary files: search embedded names, and list the staged ones for a manual check
if [[ "$mode" == "--all" ]]
then
    base="$(git hash-object -t tree /dev/null)"
else
    base="$(git rev-parse --verify -q HEAD || git hash-object -t tree /dev/null)"
fi
git -c core.quotepath=false diff --cached --numstat --no-renames --diff-filter=d "$base" \
    | awk -F '\t' '$1 == "-" { print $3 }' > "$tmp/binary"
: > "$tmp/hits"
if [[ -s "$tmp/identity" && -s "$tmp/binary" ]]
then
    git -c core.quotepath=false grep --cached --no-color -laiF -f "$tmp/identity" > "$tmp/named"
    [[ $? -le 1 ]] || die "git grep failed"
    grep -axF -f "$tmp/binary" "$tmp/named" > "$tmp/hits"
fi
report "Binary file containing a name"
if [[ "$mode" != "--all" && -s "$tmp/binary" ]]
then
    echo "Binary files to check by eye:"
    cat "$tmp/binary"
    echo
fi

if [[ $found -ne 0 ]]
then
    echo "Findings need to be reviewed before committing."
    exit 1
fi
echo "No findings."
