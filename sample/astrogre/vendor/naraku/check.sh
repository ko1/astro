#!/bin/sh
# check.sh: the vendored naraku files are exactly FILES, as update.sh left them.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
cd "$here"
sha256sum --quiet -c SHA256SUMS
own="FILES COMMIT SHA256SUMS README.md update.sh check.sh"
extra=$(find . -type f ! -path './patches/*' | sed 's|^\./||' | sort | while read -r f; do
  case " $own " in *" $f "*) continue;; esac
  grep -qxF "$f" FILES || echo "$f"
done)
[ -z "$extra" ] || { echo "vendor-check: files not in FILES: $extra" >&2; exit 1; }
