#!/usr/bin/env python3
"""diag_fk.py - read-only: plain forward kinematics of one motion frame (local = key matrix)
in the mesh frame; prints joints.  python diag_fk.py trader idle_0 [frame] [qT]"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bake_soc_npc_poses as bk  # noqa: E402

npc, want = sys.argv[1], sys.argv[2]
k = int(sys.argv[3]) if len(sys.argv) > 3 else 0
qt = len(sys.argv) > 4 and sys.argv[4] == "qT"
src = bk.load_sources()
raw, bones, children, omfs, ref = src[npc]
for r, omf_raw in omfs.items():
    motions, by_id, params, pn, pb, total = bk.parse_omf(omf_raw)
    for m in motions:
        if m.name != want:
            continue
        bop = params[m.idx]["bone_or_part"]
        order = list(range(len(bones))) if bop == 0xFFFF else [bid for bid, _bn in pb[pn[bop]]]
        length, rot, pos, used = bk.read_motion_keys(by_id[m.idx], bk.cstr(by_id[m.idx], 0)[1], order, len(bones))
        k = min(k, length - 1)
        print("motion %s: %d frames" % (m.name, length))
        world = bk.frame_matrices(bones, rot, pos, k, qt)
        for b, w in zip(bones, world):
            print("%2d %-20s <-%-18s (%6.3f %6.3f %6.3f)  Xaxis=(%5.2f %5.2f %5.2f)"
                  % ((b.index, b.name, b.parent) + w.t + bk.mat_vec(w.r, (1.0, 0.0, 0.0))))
