#!/usr/bin/env bash
# publish.sh — put the Windows build (tools/windows/build.sh's zip) where the playtesters download it: a folder
# of its own under the web server's /var/www/dl, named by a secret so only people given the link find it.
#
#   tools/windows/publish.sh [--dry-run] [--keep N] [--open] [ZIP]
#   tools/windows/publish.sh --hide | --show
#
# Uploads ZIP (default $SM_WIN_WORK/smashengine-windows-x64.zip) to $SERVER:/var/www/dl/<secret>/ as
#   smashengine-win64-<YYYY-MM-DD>.zip and smashengine-win64-latest.zip, each with a .sha256 beside it.
# The secret folder's name: $SM_DL_SECRET, else the first line of tools/windows/.dl-secret (untracked, gitignored);
# 8 to 64 of A-Z a-z 0-9 _ -. --keep N deletes all but the newest N dated zips (and their .sha256) in that folder
# (default: delete nothing). --dry-run prints what it would do and touches nothing. A publish leaves the folder
# closed (unreadable to the web server: downloads answer 403) unless --open is given. --hide closes it, files kept;
# --show opens it.
#
# /var/www/dl belongs to another site: this writes only inside its own subfolder (created if missing; /var/www/dl
# itself must already exist), every file first as a .part in that folder, then renamed; it never deletes anything
# outside it. SERVER (user@host, required: your server; there is no default), SM_WIN_WORK and DL_URL_BASE (the URL
# /var/www/dl is served at, default https://<host>/dl, for the printed link) can be overridden.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SERVER=${SERVER:-}
W="${SM_WIN_WORK:-${SM_CACHE_DIR:-/tmp/smashengine}/build/windows}"
DL_ROOT=/var/www/dl
SSH_OPTS=(-o StrictHostKeyChecking=accept-new -o ConnectTimeout=8 -o BatchMode=yes)

die() { echo "error: $*" >&2; exit 1; }

dry=0 keep=0 zip="" vis="" open=0
while [[ $# -gt 0 ]]; do
    case "$1" in
        --dry-run) dry=1 ;;
        --hide) vis=700 ;;
        --show) vis=755 ;;
        --open) open=1 ;;
        --keep) shift; [[ "${1:-}" =~ ^[0-9]+$ ]] || die "--keep wants a number"; keep=$1 ;;
        -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
        -*) die "unknown option $1" ;;
        *) zip=$1 ;;
    esac
    shift
done
[[ -n "$SERVER" ]] || die "no server: set SERVER=user@host (your server; there is no default)"
HOST=${SERVER#*@}
DL_URL_BASE=${DL_URL_BASE:-https://$HOST/dl}
secret=${SM_DL_SECRET:-}
if [[ -z "$secret" && -f "$ROOT/tools/windows/.dl-secret" ]]; then secret=$(head -n1 "$ROOT/tools/windows/.dl-secret" | tr -d '[:space:]'); fi
[[ -n "$secret" ]] || die "no secret folder name: set SM_DL_SECRET or write it in tools/windows/.dl-secret"
[[ "$secret" =~ ^[A-Za-z0-9_-]{8,64}$ ]] || die "the secret folder name must be 8-64 of A-Z a-z 0-9 _ - (no dots or slashes)"
dest="$DL_ROOT/$secret"

remote() { ssh "${SSH_OPTS[@]}" "$SERVER" "$@"; }

if [[ -n "$vis" ]]; then   # only our folder's mode; nothing is deleted
    [[ $dry -eq 1 ]] && { echo "(dry run: would chmod $vis $SERVER:$dest)"; exit 0; }
    remote "[ -d '$dest' ] && [ ! -L '$dest' ] && chmod $vis '$dest'" || die "no folder $dest on the server"
    [[ $vis == 700 ]] && echo "hidden: $DL_URL_BASE/$secret/ now answers 403 (files kept; --show to reopen)" ||
        echo "shown: $DL_URL_BASE/$secret/smashengine-win64-latest.zip"
    exit 0
fi

zip=${zip:-$W/smashengine-windows-x64.zip}
[[ -f "$zip" ]] || die "no build at $zip (tools/windows/build.sh, or pass the zip)"

date=$(date +%Y-%m-%d)
dated=smashengine-win64-$date.zip
latest=smashengine-win64-latest.zip
work=$(mktemp -d "${TMPDIR:-/tmp}/smashengine-publish.XXXXXX")
trap 'rm -rf "$work"' EXIT
sum=$(shasum -a 256 "$zip" | cut -d' ' -f1)
echo "$sum  $dated" > "$work/$dated.sha256"
echo "$sum  $latest" > "$work/$latest.sha256"
size=$(du -h "$zip" | cut -f1)

echo "build:  $zip ($size, sha256 $sum)"
echo "to:     $SERVER:$dest/ as $dated, $latest (+ .sha256)"
[[ $keep -gt 0 ]] && echo "keep:   the newest $keep dated zips in that folder"
[[ $open -eq 1 ]] && echo "then:   open to downloads" || echo "then:   closed (403) until --show"
if [[ $dry -eq 1 ]]; then echo "(dry run: nothing sent)"; exit 0; fi

# The folder: /var/www/dl must exist (it's the other site's); ours is made inside it and must really be inside it
# (not a symlink out of it).
remote DEST="$dest" DL_ROOT="$DL_ROOT" 'bash -s' <<'EOF'
set -euo pipefail
[ -d "$DL_ROOT" ] || { echo "$DL_ROOT doesn't exist on the server; not creating it" >&2; exit 1; }
[ -L "$DEST" ] && { echo "$DEST is a symlink; refusing" >&2; exit 1; }
mkdir -p "$DEST"
chmod 700 "$DEST"   # closed while the files change; opened at the end only with --open
case "$(realpath "$DEST")" in "$(realpath "$DL_ROOT")"/*) ;; *) echo "$DEST resolves outside $DL_ROOT; refusing" >&2; exit 1 ;; esac
EOF

# Each file as a .part in the folder, then renamed over the old one: a download never sees half a zip.
send() {   # send LOCAL NAME
    scp "${SSH_OPTS[@]}" -q "$1" "$SERVER:$dest/.$2.part"
    remote "chmod 644 '$dest/.$2.part' && mv -f '$dest/.$2.part' '$dest/$2'"
}
send "$zip" "$dated"
send "$work/$dated.sha256" "$dated.sha256"
remote "cp -f '$dest/$dated' '$dest/.$latest.part' && chmod 644 '$dest/.$latest.part' && mv -f '$dest/.$latest.part' '$dest/$latest'"
send "$work/$latest.sha256" "$latest.sha256"
# the server's copy checked against ours
remote "cd '$dest' && sha256sum -c '$dated.sha256' >/dev/null && sha256sum -c '$latest.sha256' >/dev/null" ||
    die "the uploaded files' checksums don't match"

if [[ $keep -gt 0 ]]; then   # only dated zips of ours, only in our folder
    remote DEST="$dest" KEEP="$keep" 'bash -s' <<'EOF'
set -euo pipefail
cd "$DEST"
ls -1 smashengine-win64-20[0-9][0-9]-[0-9][0-9]-[0-9][0-9].zip 2>/dev/null | sort -r | tail -n +"$((KEEP + 1))" |
    while read -r f; do rm -f -- "./$f" "./$f.sha256"; echo "deleted $f"; done
EOF
fi

if [[ $open -eq 1 ]]; then
    remote "chmod 755 '$dest'"
    echo "published (open):"
else
    echo "published (closed: downloads answer 403 until --show):"
fi
echo "  $DL_URL_BASE/$secret/$latest"
echo "  $DL_URL_BASE/$secret/$dated"
echo "  (sha256 $sum)"
