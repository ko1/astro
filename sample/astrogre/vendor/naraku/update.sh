#!/bin/sh
# update.sh <naraku commit>: re-import the files in FILES from upstream naraku.
# The only part of astrogre that touches the network.  Stops without
# changing anything when a file is missing or a patch in patches/ no longer applies.
set -eu
commit=${1:?usage: update.sh <naraku commit>}
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/naraku-update.XXXXXX")
trap 'rm -rf "${tmp:?}"' EXIT
mkdir -p "$tmp/up" "$tmp/new"
grep -v '^#' "$here/FILES" | grep . | while read -r f; do
  mkdir -p "$tmp/up/$(dirname "$f")"
  gh api -H 'Accept: application/vnd.github.raw' "repos/makenowjust/naraku/contents/$f?ref=$commit" > "$tmp/up/$f"
done
full=$(gh api "repos/makenowjust/naraku/commits/$commit" --jq .sha)
cp -R "$tmp/up/." "$tmp/new/"
for p in "$here"/patches/*.patch; do
  [ -e "$p" ] || continue
  patch -d "$tmp/new" -p1 --dry-run -s < "$p" || { echo "update.sh: $p does not apply" >&2; exit 1; }
  patch -d "$tmp/new" -p1 -s < "$p"
done
(cd "$tmp/new" && grep -v '^#' "$here/FILES" | grep . | xargs sha256sum) > "$tmp/SHA256SUMS"
grep -v '^#' "$here/FILES" | grep . | while read -r f; do
  rm -f "$here/$f"
  mkdir -p "$here/$(dirname "$f")"
  cp "$tmp/new/$f" "$here/$f"
done
cp "$tmp/SHA256SUMS" "$here/SHA256SUMS"
echo "$full" > "$here/COMMIT"
sed -i "s/^- commit: .*/- commit: \`$full\`/" "$here/README.md"
git -C "$here" diff --stat -- . || true
