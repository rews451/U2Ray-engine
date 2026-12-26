#!/usr/bin/env python3
"""diag_motions.py - read-only: per motion (frame 0) skeleton summary: pelvis/head/hand heights,
arm span of the joints.  python diag_motions.py <npc> [name substring] [omf substring]"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bake_soc_npc_poses as bk  # noqa: E402

npc = sys.argv[1]
sub = sys.argv[2] if len(sys.argv) > 2 else ""
osub = sys.argv[3] if len(sys.argv) > 3 else ""
src = bk.load_sources()
raw, bones, children, omfs, ref = src[npc]
by = dict((b.name, b) for b in bones)
for r, omf_raw in omfs.items():
    if osub and osub not in r:
        continue
    motions, by_id, params, pn, pb, total = bk.parse_omf(omf_raw)
    print("OMF %s" % r)
    for m in motions:
        if sub and sub not in m.name:
            continue
        bop = params[m.idx]["bone_or_part"]
        order = list(range(len(bones))) if bop == 0xFFFF else [bid for bid, _bn in pb[pn[bop]]]
        body = by_id[m.idx]
        length, rot, pos, used = bk.read_motion_keys(body, bk.cstr(body, 0)[1], order, len(bones))
        W = bk.frame_matrices(bones, rot, pos, 0, True)
        g = lambda n: W[by[n].index].t  # noqa: E731
        lh, rh, hd, pv = g("bip01_l_hand"), g("bip01_r_hand"), g("bip01_head"), g("bip01_pelvis")
        print("  %3d %-28s f=%4d part=%-5s pelvis y=%.2f head y=%.2f  span=%.2f hands y=(%.2f %.2f) fwd z=(%.2f %.2f)"
              % (m.idx, m.name, length, pn[bop] if bop != 0xFFFF else "all", pv[1], hd[1], lh[0] - rh[0], lh[1], rh[1], lh[2], rh[2]))
