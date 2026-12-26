#!/usr/bin/env python3
"""diag_partitions.py - read-only: compare the OMF partition bone order with the OGF bone order.
  python diag_partitions.py trader"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bake_soc_npc_poses as bk  # noqa: E402

src = bk.load_sources()
for npc_id, (raw, bones, children, omfs, ref) in src.items():
    if npc_id != sys.argv[1]:
        continue
    print(npc_id, "OGF bones:", len(bones))
    for r, omf_raw in omfs.items():
        motions, by_id, params, pn, pb, total = bk.parse_omf(omf_raw)
        print(" OMF", r, "partitions", [(n, len(v)) for n, v in pb.items()])
        for name, lst in pb.items():
            same = sum(1 for i, (bid, bn) in enumerate(lst) if i < len(bones) and bones[i].name == bn and bid == i)
            print("   part %s: first 12: %s ; matches OGF order for %d/%d" % (name, [(bid, bn) for bid, bn in lst[:12]], same, len(lst)))
        used = {}
        for m in motions:
            used[params[m.idx]["bone_or_part"]] = used.get(params[m.idx]["bone_or_part"], 0) + 1
        print("   bone_or_part usage:", used, "names:", pn)
