#!/usr/bin/env python3
"""diag_face.py - read-only: raw OGF forward direction per NPC (toe bone axis, ankle->toe)."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bake_soc_npc_poses as bk  # noqa: E402

src = bk.load_sources()
for npc_id, (raw, bones, children, omfs, ref) in src.items():
    by = dict((b.name, b) for b in bones)
    toe, foot = by["bip01_l_toe0"], by["bip01_l_foot"]
    print("%-7s toes axis=%s  ankle->toe=%s" % (npc_id, tuple("%.2f" % c for c in bk.mat_vec(toe.bind_world.r, (1.0, 0.0, 0.0))),
                                                tuple("%.2f" % c for c in (toe.bind_world.t[a] - foot.bind_world.t[a] for a in range(3)))))
