#!/bin/sh
# usage: ./mkreadme.sh <version> <output file>
# readme.txt with the version filled in, title underline fitted, CRLF line ends (Notepad)
tr -d '\r' < "$(dirname "$0")/readme.txt" | awk -v v="$1" '
  { gsub(/@VERSION@/, v) }
  /^Phoenix RC BugfixPatcher / && !t { t = $0; print; next }
  t && /^=+$/ && !u { u = 1; s = t; gsub(/./, "=", s); print s; next }
  { print }' | sed 's/$/\r/' > "$2"
