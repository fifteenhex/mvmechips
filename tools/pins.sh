#!/usr/bin/env bash
# pins.sh - re-run every chip's pin-table extraction (tools/pins/<chip>.sh).
#
# There are none yet: neither the PCC's nor the VMEchip's pinout is in a
# document on this VM. The MVME147 schematics (SIMVME147, support
# information) are what would have them, and they are not on bitsavers.
# See doc/roadmap.md. A chip that gets a pin table adds its script under
# tools/pins/, as retrochips does, and this runs it.
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
rc=0
n=0
for s in tools/pins/*.sh; do
    [ -e "$s" ] || continue
    n=$((n + 1))
    p=$(basename "$s" .sh)
    if out=$(bash "$s" 2>&1); then
        echo "pins-$p: $(echo "$out" | grep -E 'pins found|of [0-9]+ pins' | tail -1)"
    else
        echo "pins-$p: FAILED"; echo "$out" | tail -20; rc=1
    fi
done
[ $n -eq 0 ] && echo "pins: no pin tables (PCC, VMEchip: no document on the VM -- doc/roadmap.md)"
exit $rc
