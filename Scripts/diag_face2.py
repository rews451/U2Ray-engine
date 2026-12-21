#!/usr/bin/env python3
"""diag_face2.py - read-only: compare the posed toe axis with the bind toe axis per NPC and motion.
  python diag_face2.py"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bake_soc_npc_poses as bk  # noqa: E402

src = bk.load_sources()
X = (1.0, 0.0, 0.0)
for npc_id, (raw, bones, children, omfs, ref) in src.items():
    by = dict((b.name, b) for b in bones)
    omf_sub, mname, frame = bk.POSES[npc_id]
    r, length, posed = bk.pose_children(bones, children, omfs, omf_sub, mname, frame)
    rr, by_id, params, pn, pb, m = bk.find_motion(omfs, omf_sub, mname)
    bop = params[m.idx]["bone_or_part"]
    order = list(range(len(bones))) if bop == 0xFFFF else [bid for bid, _bn in pb[pn[bop]]]
    body = by_id[m.idx]
    _n, hl = bk.cstr(body, 0)
    _len, rot, pos, _used = bk.read_motion_keys(body, hl, order, len(bones))
    W = bk.frame_matrices(bones, rot, pos, 0, True)
    for nm in ("bip01_l_toe0", "bip01_head"):
        b = by[nm]
        print("%-7s %-14s bind X=%s  posed X=%s" % (npc_id, nm,
              " ".join("%5.2f" % c for c in bk.mat_vec(b.bind_world.r, X)),
              " ".join("%5.2f" % c for c in bk.mat_vec(W[b.index].r, X))))
