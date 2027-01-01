#!/usr/bin/env bash
# mutants-mvme167_parmem.sh - put parity-storage defects back; tb_mvme167_parmem
# must fail on each.
#
# The defects a model like this is likely to grow: the lanes ignored, a stale
# slot taken for a live one, a write that does not clear, WWP ignored or
# inverted, an address compared short, a longword given two slots, the
# first-free-slot choice wrong, a full table silent, reset not clearing.
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -uo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
. tb/mutlib.sh

MUT_TOP=mvme167_parmem
MUT_TB=tb/tb_mvme167_parmem.cpp
MUT_SRC="mvme167/mvme167_parmem.sv"
MUT_INC="mvme167"
F=mvme167/mvme167_parmem.sv
mut_init

mutate "the read ignores the lanes" $F '
s = s.replace("bad = bad | (mk[e] & be);", "bad = bad | mk[e];")'
mutate "the read takes a freed slot for a live one" $F '
s = s.replace("hit[e] = v[e] && la[e] == lw;", "hit[e] = la[e] == lw;")'
mutate "the read looks at the wrong lane" $F '
s = s.replace("bad = bad | (mk[e] & be);", "bad = bad | ({mk[e][2:0], mk[e][3]} & be);")'
mutate "a write does not clear" $F '
s = s.replace("mk[e] <= (mk[e] & ~be) | (wwp ? be : 4\x27d0);\n                    if (((mk[e] & ~be) | (wwp ? be : 4\x27d0)) == 4\x27d0) v[e] <= 1\x27b0;", "mk[e] <= mk[e] | (wwp ? be : 4\x27d0);")'
mutate "a write clears the whole longword" $F '
s = s.replace("mk[e] <= (mk[e] & ~be) | (wwp ? be : 4\x27d0);\n                    if (((mk[e] & ~be) | (wwp ? be : 4\x27d0)) == 4\x27d0) v[e] <= 1\x27b0;", "mk[e] <= wwp ? be : 4\x27d0;\n                    if (!wwp) v[e] <= 1\x27b0;")'
mutate "an emptied slot is not freed" $F '
s = s.replace("if (((mk[e] & ~be) | (wwp ? be : 4\x27d0)) == 4\x27d0) v[e] <= 1\x27b0;", "")'
mutate "WWP ignored in a slot already held" $F '
s = s.replace("mk[e] <= (mk[e] & ~be) | (wwp ? be : 4\x27d0);", "mk[e] <= (mk[e] & ~be);")'
mutate "WWP ignored for a new longword" $F '
s = s.replace("wire put = wwp && (be != 4\x27d0)", "wire put = 1\x27b0 && (be != 4\x27d0)")'
mutate "WWP inverted for a new longword" $F '
s = s.replace("wire put = wwp && (be != 4\x27d0)", "wire put = !wwp && (be != 4\x27d0)")'
mutate "a write with no lane enabled takes a slot" $F '
s = s.replace("wire put = wwp && (be != 4\x27d0) &&", "wire put = wwp &&")'
mutate "a longword already held takes a second slot" $F '
s = s.replace("&& !(|hit);", ";")'
mutate "a new longword always goes to slot 0" $F '
s = s.replace("if (!v[e] && !have_free) begin pick[e] = 1\x27b1; have_free = 1\x27b1; end", "if (e == 0 && !have_free) begin pick[e] = 1\x27b1; have_free = 1\x27b1; end")'
mutate "the address is compared short (the low bits only)" $F '
s = s.replace("hit[e] = v[e] && la[e] == lw;", "hit[e] = v[e] && la[e][15:2] == lw[15:2];")'
mutate "the address is compared short (A27 ignored)" $F '
s = s.replace("hit[e] = v[e] && la[e] == lw;", "hit[e] = v[e] && la[e][26:2] == lw[26:2];")'
mutate "a full table says nothing" $F '
s = s.replace("begin lost <= 1\x27b1; vp <= vp + 1\x27b1; end", "begin vp <= vp + 1\x27b1; end")'
mutate "lost clears on the next write that forgets nothing" $F '
s = s.replace("            if (put && !have_free) begin lost <= 1\x27b1;", "            lost <= put && !have_free;\n            if (put && !have_free) begin lost <= 1\x27b1;")'
mutate "the oldest is never advanced past" $F '
s = s.replace("lost <= 1\x27b1; vp <= vp + 1\x27b1; end", "lost <= 1\x27b1; end")'
mutate "a full table drops the new longword instead" $F '
s = s.replace("have_free ? pick : (NSLOT\x27(1) << vp)", "have_free ? pick : \x270")'
mutate "a full table always takes slot 0" $F '
s = s.replace("have_free ? pick : (NSLOT\x27(1) << vp)", "have_free ? pick : NSLOT\x27(1)")'
mutate "a free slot is not preferred to forgetting one" $F '
s = s.replace("have_free ? pick : (NSLOT\x27(1) << vp)", "(NSLOT\x27(1) << vp)")'
mutate "reset leaves the eviction order" $F '
s = s.replace("            lost <= 1\x27b0;\n            vp <= \x270;", "            lost <= 1\x27b0;")'
mutate "reset leaves the bytes" $F '
s = s.replace("            v <= \x270;\n            lost <= 1\x27b0;", "            lost <= 1\x27b0;")'
mutate "reset leaves lost" $F '
s = s.replace("            v <= \x270;\n            lost <= 1\x27b0;", "            v <= \x270;")'
mutate "the slots change without a write strobe" $F '
s = s.replace("end else if (wr) begin", "end else begin")'
mutate "any reports the first slot only" $F '
s = s.replace("assign any = |v;", "assign any = v[0];")'

mut_done
