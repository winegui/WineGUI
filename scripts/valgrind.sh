#!/usr/bin/env bash
# By: Melroy van den Berg
set -euo pipefail

case "${1:-memcheck}" in
  memcheck) options=(--leak-check=full --track-origins=yes --show-leak-kinds=all) ;;
  massif) options=(--tool=massif) ;;
  *) echo "Usage: $0 [memcheck|massif]" >&2; exit 1 ;;
esac

cd "$(dirname "$0")/../build_debug/bin"
suppressions=()
for file in /usr/share/glib-2.0/valgrind/glib.supp /usr/share/gtk-4.0/valgrind/gtk.supp; do
  if [[ -r "$file" ]]; then
    suppressions+=("--suppressions=$file")
  fi
done

G_DEBUG=gc-friendly G_SLICE=always-malloc valgrind "${suppressions[@]}" "${options[@]}" ./winegui
