#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Installed as start-vim1s.sh beside the engine and mission packs.
set -eu
root=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
if [ "${1:-}" = "--with-installation" ]; then
  if [ "$#" -lt 2 ] || [ ! -d "$2" ]; then
    printf '%s\n' 'Usage: ./start-vim1s.sh --with-installation /path/to/gamedata [engine options]' >&2
    exit 2
  fi
  gamedata=$2
  shift 2
  exec "$root/engine/bin/swat3port-vim1s" \
    --settings "$root/settings-vim1s.ini" --gamedata "$gamedata" \
    --mission-pack "$root/packs/RelayRecovery" \
    --mission-pack "$root/packs/ServiceCorridor" \
    --career-prelude "SWAT 3" "$@"
fi
exec "$root/engine/bin/swat3port-vim1s" \
  --settings "$root/settings-vim1s.ini" --gamedata "$root/packs/RelayRecovery" \
  --mission-pack "$root/packs/ServiceCorridor" "$@"
