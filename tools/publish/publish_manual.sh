#!/bin/bash
# Uploads the CE-CC manual to the web host over SFTP, then checks the page answers.
# docs/CE-CC-manual.html becomes index.html, with docs/img/ and docs/audio/ next to it, and downloads/ holds
# the firmware zip (build/sd-card's Firmware and System). Nothing else from the repo goes up.
#
#   tools/publish/publish_manual.sh            upload what changed
#   tools/publish/publish_manual.sh --delete   also remove files from the server that
#                                              are no longer here (shows them first and asks)
#
# Connection details live in tools/publish/publish.conf (see publish.conf.example).
# Needs lftp: brew install lftp

set -euo pipefail
cd "$(dirname "$0")/../.."

CONF=tools/publish/publish.conf
if [ ! -f "$CONF" ]; then
  echo "Missing $CONF. Copy tools/publish/publish.conf.example to $CONF and fill it in." >&2
  exit 1
fi
# shellcheck source=/dev/null
source "$CONF"
: "${SFTP_HOST:?set SFTP_HOST in $CONF}"
: "${SFTP_USER:?set SFTP_USER in $CONF}"
: "${REMOTE_DIR:?set REMOTE_DIR in $CONF}"
REL="${REMOTE_DIR##*by-route/captaincredible.com_/}"
REL="${REL##*www/}"
URL="https://captaincredible.com/$REL"
URL="${URL%/}"

DELETE=no
for arg in "$@"; do
  case "$arg" in
    --delete) DELETE=yes ;;
    *) echo "Unknown argument '$arg'. Use: --delete" >&2; exit 1 ;;
  esac
done

# The manual gets a folder of its own: the web root itself would mix it up with
# everything else on the domain, and --delete would wipe it.
case "${REMOTE_DIR%/}" in
  ""|"/"|"/www"|"www"|"webroots"|"webroots/www"|"webroots/by-route"|"webroots/by-route/captaincredible.com"|"webroots/by-route/captaincredible.com_"|"/public_html"|"public_html")
    echo "REMOTE_DIR in $CONF must be a folder of its own, e.g. webroots/www/TrackerCECC — not '$REMOTE_DIR'." >&2
    exit 1 ;;
esac

command -v lftp >/dev/null || { echo "lftp is missing: brew install lftp" >&2; exit 1; }
[ -f docs/CE-CC-manual.html ] || { echo "docs/CE-CC-manual.html is missing." >&2; exit 1; }

# The download: the card folders make sdcard builds, for the version in version.mk. The manual
# must link to that same zip, and the build must be that version, or nothing is uploaded.
ver() { sed -nE "s/^MINI_VER_$1[[:space:]]*:=[[:space:]]*([^[:space:]]+).*/\1/p" version.mk; }
VER="$(ver MAJOR).$(ver MINOR).$(ver PATCH)$([ "$(ver BETA)" = true ] && echo b)"
ZIP="TrackerMini_CE-CC_$VER.zip"
PTF="build/sd-card/Firmware/TrackerMini_CE-CC_$VER.ptf"
[ -f "$PTF" ] || { echo "$PTF is missing: run make sdcard for $VER first." >&2; exit 1; }
[ "$(find build/sd-card/Firmware -name '*.ptf' | wc -l | tr -d ' ')" = 1 ] || {
  echo "build/sd-card/Firmware must hold only the $VER .ptf." >&2; exit 1; }
grep -q "downloads/$ZIP" docs/CE-CC-manual.html || {
  echo "The manual doesn't link to downloads/$ZIP: update its version to $VER first." >&2; exit 1; }

# The site, staged: the manual as index.html and its images.
SITE="$(mktemp -d)"; LIVE="$(mktemp)"
trap 'rm -rf "$SITE" "$LIVE"' EXIT
cp docs/CE-CC-manual.html "$SITE/index.html"
[ -d docs/img ] && rsync -a --exclude .DS_Store --exclude '._*' docs/img/ "$SITE/img/"
[ -d docs/audio ] && rsync -a --exclude .DS_Store --exclude '._*' docs/audio/ "$SITE/audio/"
mkdir -p "$SITE/downloads"
(cd build/sd-card && zip -qrX "$SITE/downloads/$ZIP" Firmware System -x '*.DS_Store' -x '*/._*')
echo "== $ZIP: $(du -h "$SITE/downloads/$ZIP" | cut -f1)"

# Password: asked for each time unless an SSH key is set up (SFTP_KEY=yes).
if [ "${SFTP_KEY:-no}" = yes ]; then export LFTP_PASSWORD=""; else
  read -r -s -p "Password for $SFTP_USER@$SFTP_HOST: " LFTP_PASSWORD; echo
  export LFTP_PASSWORD
fi

run_lftp() {
  lftp --env-password -u "$SFTP_USER" "sftp://$SFTP_HOST" -e "
    set sftp:auto-confirm yes
    set net:max-retries 3
    set net:timeout 20
    set cmd:fail-exit yes
    mkdir -p -f '$REMOTE_DIR'
    cd '$REMOTE_DIR'
    lcd '$SITE'
    $1
    bye"
}
MIRROR="mirror --reverse --no-perms --no-empty-dirs --parallel=4 ./ ."

echo "== manual -> $SFTP_HOST:$REMOTE_DIR"

if [ "$DELETE" = yes ]; then
  echo "Files on the server that are no longer here:"
  STALE=$(run_lftp "$MIRROR --delete --dry-run" | grep -E '^rm ' || true)
  if [ -z "$STALE" ]; then
    echo "  none"
  else
    echo "$STALE" | sed 's/^/  /'
    read -r -p "Delete these from the server? [y/N] " OK
    [ "$OK" = y ] || [ "$OK" = Y ] || { echo "Nothing deleted; uploading only."; DELETE=no; }
  fi
fi

if [ "$DELETE" = yes ]; then
  run_lftp "$MIRROR --delete --verbose"
else
  run_lftp "$MIRROR --verbose"
fi

echo "Done: $SFTP_HOST:$REMOTE_DIR"

# The live page must be the file just uploaded, not merely a page that answers.
echo "Checking $URL/…"
CODE="$(curl -s -m 15 -H 'Cache-Control: no-cache' -o "$LIVE" -w '%{http_code}' "$URL/index.html?v=$(date +%s)" || true)"
if [ "$CODE" = 200 ] && cmp -s "$LIVE" "$SITE/index.html"; then
  ZCODE="$(curl -s -m 30 -o /dev/null -w '%{http_code}' -I "$URL/downloads/$ZIP" || true)"
  [ "$ZCODE" = 200 ] || { echo "The page is live, but the download answers HTTP $ZCODE: $URL/downloads/$ZIP" >&2; exit 1; }
  echo "Manual: $URL/"
  echo "Download: $URL/downloads/$ZIP"
elif [ "$CODE" = 200 ]; then
  echo "The page check failed: $URL/ answers, but it is not the manual just uploaded." >&2
  exit 1
else
  echo "The page check failed (HTTP $CODE)." >&2
  [ "$CODE" = 404 ] && echo "Nothing at $URL/ — check REMOTE_DIR in $CONF." >&2
  exit 1
fi
