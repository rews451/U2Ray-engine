#!/usr/bin/env python3
"""
bake_soc_npc_poses.py - Bake a resting pose into the SoC Cordon NPC meshes.

The exported .m360 files of Stalker360_Native/Data/CordonReal/NPCs are static: they contain the
vertices in the bind pose (T-pose, arms straight out). The engine has no skinner, so the pose
has to be applied offline:

  * actor .ogf (gamedata.db*): LOD 0 vertices with their 2 bone links + weights; chunk 0xD
    bone names/parents (its 60-byte block is the bone OBB, not a bind pose); chunk 0x10 IK data
    holds the bind pose (HPB euler + offset, Fmatrix::setXYZi)
  * animation .omf (gamedata.db*): per-motion per-bone local keys in *partition* order
    (16-bit quaternions, 8/16-bit translations: key * t_size + t_init, as in the engine)
  * frame k of a chosen motion gives the local bone transforms (FK, engine mk_xform =
    transposed quaternion matrix); the skin matrix of a bone is W_anim * W_bind^-1 and every
    vertex is transformed by its two links (engine: lerp(P0, P1, w), w = weight of bone 1):
        v' = (1 - w) * (M0 v) + w * (M1 v)
  * the result goes through the same normalisation as export_soc_npcs.py (180 deg yaw, feet
    on Y = 0, unit normals) and is written back in the unchanged .m360 layout
    (48 B header + 32 B/vertex + 16-bit indices).

The .m360 binary format and the C++ renderer are not changed.

  python bake_soc_npc_poses.py --diag              analyse only, write nothing
  python bake_soc_npc_poses.py --diag --verbose    + per-bone tables
  python bake_soc_npc_poses.py                     back up *.m360 -> *.pre_pose_light.bak and bake
  python bake_soc_npc_poses.py --out <dir>         write into another directory (dry run)
"""

from __future__ import annotations

import argparse
import math
import shutil
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import export_soc_npcs as ex  # noqa: E402
import soc_skel_probe as probe  # noqa: E402

NPC_DIR = ex.OUT_DIR
CACHE = ex.RAW_DIR / "_probe"

OGF_BONE_NAMES = 0xD
OGF_IKDATA = 0x10
OMF_MOTIONS = 0x0E
OMF_PARAMS = 0x0F

FL_T_KEY_PRESENT = 1 << 0
FL_R_KEY_ABSENT = 1 << 1
KPF_T_HQ = 1 << 2


# ------------------------------------------------------------------ small vector / matrix helpers
def mat_identity():
    return ((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0))


def mat_mul(a, b):
    return tuple(tuple(sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)) for i in range(3))


def mat_vec(a, v):
    return tuple(sum(a[i][k] * v[k] for k in range(3)) for i in range(3))


def mat_transpose(a):
    return tuple(tuple(a[j][i] for j in range(3)) for i in range(3))


def quat_to_mat(x, y, z, w):
    xx, yy, zz = x * x, y * y, z * z
    xy, xz, yz = x * y, x * z, y * z
    wx, wy, wz = w * x, w * y, w * z
    return (
        (1.0 - 2.0 * (yy + zz), 2.0 * (xy - wz), 2.0 * (xz + wy)),
        (2.0 * (xy + wz), 1.0 - 2.0 * (xx + zz), 2.0 * (yz - wx)),
        (2.0 * (xz - wy), 2.0 * (yz + wx), 1.0 - 2.0 * (xx + yy)),
    )


class Xform:
    """Rigid transform p' = R p + T (column-vector convention)."""

    __slots__ = ("r", "t")

    def __init__(self, r, t):
        self.r, self.t = r, t

    def apply(self, p):
        q = mat_vec(self.r, p)
        return (q[0] + self.t[0], q[1] + self.t[1], q[2] + self.t[2])

    def then(self, o):
        """self followed by o:  o(self(p))"""
        return Xform(mat_mul(o.r, self.r), o.apply(self.t))

    def inverse(self):
        rt = mat_transpose(self.r)
        ti = mat_vec(rt, tuple(-c for c in self.t))
        return Xform(rt, ti)


IDENTITY = Xform(mat_identity(), (0.0, 0.0, 0.0))


def cstr(b, p):
    e = b.index(0, p)
    return b[p:e].decode("cp1251"), e + 1


def iter_chunks(data):
    pos = 0
    while pos + 8 <= len(data):
        cid, csz = struct.unpack_from("<II", data, pos)
        pos += 8
        yield cid, data[pos: pos + csz]
        pos += csz


# ------------------------------------------------------------------ OGF: bones + weighted vertices
class Bone:
    __slots__ = ("name", "parent", "index", "parent_index", "bind_local", "bind_world", "bind_world_inv", "length")

    def __init__(self, name, parent):
        self.name, self.parent = name, parent
        self.parent_index = -1
        self.bind_local = IDENTITY
        self.bind_world = IDENTITY
        self.bind_world_inv = IDENTITY
        self.length = 0.0


def parse_bones(body, rows_are_basis=True):
    """OGF 0xD: u32 count; per bone: name, parent, rotation 3x3 (9 f), translation (3 f),
    half size (3 f). rows_are_basis=False transposes the stored rotation (convention test)."""
    n = struct.unpack_from("<I", body, 0)[0]
    p = 4
    bones = []
    for i in range(n):
        name, p = cstr(body, p)
        parent, p = cstr(body, p)
        fl = struct.unpack_from("<15f", body, p)
        p += 60
        rot = tuple(tuple(fl[r * 3 + c] for c in range(3)) for r in range(3))
        if not rows_are_basis:
            rot = mat_transpose(rot)
        b = Bone(name, parent)
        b.index = i
        b.bind_local = Xform(rot, fl[9:12])
        b.length = fl[12] * 2.0 if fl[12] < 1.0 else fl[12]
        bones.append(b)
    by_name = {b.name: b for b in bones}
    for b in bones:
        if b.parent and b.parent in by_name:
            b.parent_index = by_name[b.parent].index
    # bones are stored parent-first
    for b in bones:
        b.bind_world = b.bind_local if b.parent_index < 0 else bones[b.parent_index].bind_world.then(b.bind_local)
        b.bind_world_inv = b.bind_world.inverse()
    return bones


def parse_ik_bind(body, bones):
    """OGF 0x10 (IK data, SoC): per bone, in OGF bone order:
        u32 version; cstr game material; SBoneShape (112 B);
        IK: u32 type, 3 x SJointLimit (16 B), spring, damping, ik_flags, break_force,
            break_torque, [friction if version > 0];
        bind: vXYZ (3 f, HPB euler via setXYZi = setHPB(-y,-x,-z)), vT (3 f), mass (f), com (3 f)
    Fills bind_local / bind_world / bind_world_inv of the bones (column-vector convention)."""
    p = 0
    for b in bones:
        ver = struct.unpack_from("<I", body, p)[0]
        p += 4
        _mtl, p = cstr(body, p)
        p += 112 + 4 + 48 + 8 + 4 + 8
        if ver > 0:
            p += 4
        h, pb, bk = struct.unpack_from("<3f", body, p)
        p += 12
        b.bind_local = Xform(hpb_matrix(-pb, -h, -bk), struct.unpack_from("<3f", body, p))
        p += 12 + 4 + 12
    for b in bones:
        b.bind_world = b.bind_local if b.parent_index < 0 else b.bind_local.then(bones[b.parent_index].bind_world)
        b.bind_world_inv = b.bind_world.inverse()
    return p


def hpb_matrix(h, p, b):
    """Column-vector form of Fmatrix::setHPB (the engine stores rows i, j, k for row vectors)."""
    ch, sh = math.cos(h), math.sin(h)
    cp, sp = math.cos(p), math.sin(p)
    cb, sb = math.cos(b), math.sin(b)
    cc, cs, sc, ss = ch * cb, ch * sb, sh * cb, sh * sb
    i = (cc - sp * ss, -cp * sb, sp * cs + sc)
    j = (sp * sc + cs, cp * cb, ss - sp * cc)
    k = (-cp * sh, sp, cp * ch)
    return ((i[0], j[0], k[0]), (i[1], j[1], k[1]), (i[2], j[2], k[2]))


class SubMesh:
    __slots__ = ("tex", "p", "n", "uv", "m0", "m1", "w", "inds", "stride", "raw_vcnt")

    def __init__(self):
        self.p, self.n, self.uv, self.m0, self.m1, self.w, self.inds = [], [], [], [], [], [], []


def parse_children(raw):
    children = []
    for cid, cdata in iter_chunks(raw):
        if cid != 9:
            continue
        for _ci, ch in iter_chunks(cdata):
            sm = SubMesh()
            sm.tex = ""
            sm.raw_vcnt = 0
            vdata, idata, swi0 = b"", b"", None
            for scid, sd in iter_chunks(ch):
                if scid == 2:
                    sm.tex = sd.split(b"\x00", 1)[0].decode("cp1251", errors="ignore").strip()
                elif scid == 3:
                    vfmt, vcnt = struct.unpack_from("<II", sd, 0)
                    vdata = sd[8:]
                    sm.raw_vcnt = vcnt
                elif scid == 4:
                    icnt = struct.unpack_from("<I", sd, 0)[0]
                    idata = sd[4:]
                elif scid == 6:
                    if struct.unpack_from("<I", sd, 16)[0] > 0 and len(sd) >= 28:
                        swi0 = struct.unpack_from("<IHH", sd, 20)
            stride = len(vdata) // sm.raw_vcnt
            if stride == 64:
                p_off, n_off, w_off, uv_off = 4, 16, 48, 56
            elif stride == 60:
                p_off, n_off, w_off, uv_off = 0, 12, 36, 44
            else:
                raise RuntimeError("unsupported vertex stride %d" % stride)
            sm.stride = stride
            all_inds = struct.unpack_from("<%dH" % (len(idata) // 2), idata, 0)
            inds_raw = all_inds
            if swi0 is not None:
                off, tris, _v = swi0
                inds_raw = all_inds[off: off + tris * 3]
            remap = {}
            for oi in inds_raw:
                ni = remap.get(oi)
                if ni is None:
                    base = oi * stride
                    ni = len(sm.p)
                    remap[oi] = ni
                    sm.p.append(struct.unpack_from("<3f", vdata, base + p_off))
                    sm.n.append(struct.unpack_from("<3f", vdata, base + n_off))
                    sm.uv.append(struct.unpack_from("<2f", vdata, base + uv_off))
                    if stride == 64:
                        m0, m1 = struct.unpack_from("<2H", vdata, base + 0)
                        w = struct.unpack_from("<f", vdata, base + w_off)[0]
                    else:
                        m0 = struct.unpack_from("<I", vdata, base + w_off)[0]
                        m1, w = m0, 1.0
                    sm.m0.append(m0)
                    sm.m1.append(m1)
                    sm.w.append(w)
                sm.inds.append(ni)
            children.append(sm)
    return children


# ------------------------------------------------------------------ OMF
class Motion:
    __slots__ = ("name", "length", "rot", "pos", "flags", "bone_or_part", "part_name", "idx")

    def __init__(self, name):
        self.name = name
        self.length = 0
        self.rot = []      # per bone: list of (x, y, z, w) float quaternions, length 1 if constant
        self.pos = []      # per bone: list of (x, y, z) float, length 1 if constant
        self.flags = 0
        self.bone_or_part = 0xFFFF
        self.part_name = ""
        self.idx = -1


def parse_omf(raw, verbose=False):
    motions_data = params_data = None
    for cid, body in iter_chunks(raw):
        if cid == OMF_MOTIONS:
            motions_data = body
        elif cid == OMF_PARAMS:
            params_data = body
    if motions_data is None or params_data is None:
        raise RuntimeError("not an OMF: motions 0x%X / params 0x%X chunks missing" % (OMF_MOTIONS, OMF_PARAMS))

    # ---- params: u16 version; partitions; motion list
    ver = struct.unpack_from("<H", params_data, 0)[0]
    p = 2
    part_count = struct.unpack_from("<H", params_data, p)[0]
    p += 2
    part_bones = {}
    part_names = []
    for _ in range(part_count):
        pname, p = cstr(params_data, p)
        part_names.append(pname)
        bc = struct.unpack_from("<H", params_data, p)[0]
        p += 2
        for _ in range(bc):
            bname, p = cstr(params_data, p)
            bid = struct.unpack_from("<I", params_data, p)[0]
            p += 4
            part_bones.setdefault(pname, []).append((bid, bname))
    mcount = struct.unpack_from("<H", params_data, p)[0]
    p += 2
    params = []
    for _ in range(mcount):
        name, p = cstr(params_data, p)
        flags, bop, _mot = struct.unpack_from("<IHH", params_data, p)
        speed, power, accrue, falloff = struct.unpack_from("<4f", params_data, p + 8)
        p += 24
        marks = 0
        if ver == 4:
            nm = struct.unpack_from("<I", params_data, p)[0]
            p += 4
            for _ in range(nm):
                _mn, p = cstr(params_data, p)
                cnt = struct.unpack_from("<I", params_data, p)[0]
                p += 4 + cnt * 8
            marks = nm
        params.append({"name": name, "flags": flags, "bone_or_part": bop, "speed": speed,
                       "power": power, "accrue": accrue, "falloff": falloff, "marks": marks})
    if verbose:
        print("  OMF params v%d: %d motion(s), bone partitions: %s"
              % (ver, mcount, ", ".join("%s(%d)" % (n, len(part_bones.get(n, []))) for n in part_names)))

    # ---- motions
    sub = list(iter_chunks(motions_data))
    total = None
    by_id = {}
    for cid, body in sub:
        if cid == 0:
            total = struct.unpack_from("<I", body, 0)[0]
        else:
            by_id[cid - 1] = body

    motions = []
    for mid in sorted(by_id):
        body = by_id[mid]
        q, p = 0, 0
        try:
            name, p = cstr(body, 0)
        except ValueError:
            name, p = None, 0
        length = struct.unpack_from("<I", body, p)[0]
        p += 4
        pr = params[mid] if mid < len(params) else None
        m = Motion(pr["name"] if (pr and not name) else (name or "?"))
        m.idx = mid
        m.length = length
        if pr:
            m.flags = pr["flags"]
            m.bone_or_part = pr["bone_or_part"]
        motions.append(m)
    return motions, by_id, params, part_names, part_bones, total


def read_motion_keys(body, header_len, order, bone_count):
    """Decode the per-bone channels of one motion (OMF key version 2, SoC).

    order = bone indices in the order the keys are stored (partition order, alphabetical);
    bones outside the partition get None (stay in the bind pose)."""
    p = header_len
    length = struct.unpack_from("<I", body, p)[0]
    p += 4
    rot, pos = [None] * bone_count, [None] * bone_count
    for bi in order:
        flags = body[p]
        p += 1
        t_present = flags & FL_T_KEY_PRESENT
        r_absent = flags & FL_R_KEY_ABSENT
        hq = flags & KPF_T_HQ
        rq = []
        if r_absent:
            x, y, z, w = struct.unpack_from("<4h", body, p)
            p += 8
            rq.append((x / 32767.0, y / 32767.0, z / 32767.0, w / 32767.0))
        else:
            p += 4                      # crc32 of the key block
            for _k in range(length):
                x, y, z, w = struct.unpack_from("<4h", body, p)
                p += 8
                rq.append((x / 32767.0, y / 32767.0, z / 32767.0, w / 32767.0))
        tp = []
        if t_present:
            p += 4                      # crc32
            fmt = "3h" if hq else "3b"
            div = 1.0
            raw = []
            for _k in range(length):
                raw.append(struct.unpack_from("<" + fmt, body, p))
                p += 6 if hq else 3
            size = struct.unpack_from("<3f", body, p)
            p += 12
            init = struct.unpack_from("<3f", body, p)
            p += 12
            # engine QT2T: value = key * size + init (no normalisation by the key range)
            for r in raw:
                tp.append((r[0] * size[0] + init[0], r[1] * size[1] + init[1], r[2] * size[2] + init[2]))
        else:
            tp.append(struct.unpack_from("<3f", body, p))
            p += 12
        rot[bi] = rq
        pos[bi] = tp
    return length, rot, pos, p


# ------------------------------------------------------------------ skinning
def frame_matrices(bones, rot, pos, k, transpose_anim=False):
    """Model-space transform of every bone at key k: M = M_parent * (R(q), T)."""
    world = []
    for i, b in enumerate(bones):
        if rot[i] is None:
            local = b.bind_local
        else:
            q = rot[i][min(k, len(rot[i]) - 1)]
            t = pos[i][min(k, len(pos[i]) - 1)]
            r = quat_to_mat(*q)
            if transpose_anim:
                r = mat_transpose(r)
            local = Xform(r, t)
        world.append(local if b.parent_index < 0 else local.then(world[b.parent_index]))
    return world


def skin(sm, skin_mats, w_is_m0=True):
    out_p, out_n = [], []
    for i in range(len(sm.p)):
        s0 = skin_mats[sm.m0[i]]
        s1 = skin_mats[sm.m1[i]]
        w = sm.w[i] if w_is_m0 else 1.0 - sm.w[i]
        a = s0.apply(sm.p[i])
        b = s1.apply(sm.p[i])
        out_p.append((a[0] * w + b[0] * (1.0 - w), a[1] * w + b[1] * (1.0 - w), a[2] * w + b[2] * (1.0 - w)))
        na = mat_vec(s0.r, sm.n[i])
        nb = mat_vec(s1.r, sm.n[i])
        out_n.append((na[0] * w + nb[0] * (1.0 - w), na[1] * w + nb[1] * (1.0 - w), na[2] * w + nb[2] * (1.0 - w)))
    return out_p, out_n


def aabb(points):
    lo = [min(p[a] for p in points) for a in range(3)]
    hi = [max(p[a] for p in points) for a in range(3)]
    return lo, hi


# ------------------------------------------------------------------ files
def load_sources():
    """Return {npc_id: (ogf_raw, bones, children, omf_raw)} using the probe cache / archives."""
    idx = probe.index_table()
    out = {}
    for npc_id, ogf in ex.TARGETS:
        e = idx.get(ogf.lower())
        if e is None:
            raise RuntimeError("OGF not in archive index: " + ogf)
        raw = ex.read_entry((e[0], ogf, e[1], e[2], e[3]))
        body = [b for c, b in iter_chunks(raw) if c == OGF_BONE_NAMES][0]
        bones = parse_bones(body)
        parse_ik_bind([b for c, b in iter_chunks(raw) if c == OGF_IKDATA][0], bones)
        children = parse_children(raw)
        ref = None
        for cid, b in iter_chunks(raw):
            if cid == 0x13:
                ref = b.split(b"\x00", 1)[0].decode("cp1251", errors="ignore").strip()
        omfs = {}
        ref = ""
        for cid, b in iter_chunks(raw):
            if cid == 0x13:
                # OGF_S_IKDATA: comma separated list of animation libraries, relative to meshes\
                ref = b.split(b"\x00", 1)[0].decode("cp1251", errors="ignore").strip()
        for r in [s.strip() for s in ref.split(",") if s.strip()]:
            key = ("meshes\\" + r).lower()
            if not key.endswith(".omf"):
                key += ".omf"
            e2 = idx.get(key)
            if e2 is None:
                raise RuntimeError("OMF not in archive index: " + key)
            omfs[r] = ex.read_entry((e2[0], key, e2[1], e2[2], e2[3]))
        out[npc_id] = (raw, bones, children, omfs, ref)
    return out


# ------------------------------------------------------------------ posing
# npc -> (omf name substring, exact motion name, frame)
POSES = {
    "trader": ("trader_animation", "idle_0", 0),
    "novice": ("stalker_animation", "idle_0_idle_0", 0),
    "wolf":   ("stalker_animation", "idle_1_idle_0", 0),
    "bandit": ("stalker_animation", "idle_0_idle_0", 0),
}
BACKUP_SUFFIX = ".pre_pose_light.bak"
DATA_DIRS = [ex.OUT_DIR, ex.ROOT / "Build" / "Data" / "CordonReal" / "NPCs"]


def find_motion(omfs, omf_sub, name):
    for r, omf_raw in omfs.items():
        if omf_sub and omf_sub not in r:
            continue
        motions, by_id, params, pn, pb, total = parse_omf(omf_raw)
        for m in motions:
            if m.name == name:
                return r, by_id, params, pn, pb, m
    raise RuntimeError("motion not found: %s in %s" % (name, omf_sub))


def pose_children(bones, children, omfs, omf_sub, name, k):
    """Return [(positions, normals), ...] per submesh in the pose 'name' frame k (raw OGF space)."""
    r, by_id, params, pn, pb, m = find_motion(omfs, omf_sub, name)
    bop = params[m.idx]["bone_or_part"]
    order = list(range(len(bones))) if bop == 0xFFFF else [bid for bid, _bn in pb[pn[bop]]]
    body = by_id[m.idx]
    length, rot, pos, used = read_motion_keys(body, cstr(body, 0)[1], order, len(bones))
    if used != len(body):
        raise RuntimeError("motion %s: %d unread bytes" % (name, len(body) - used))
    k = min(k, length - 1)
    world = frame_matrices(bones, rot, pos, k, True)
    mats = [b.bind_world_inv.then(w) for w, b in zip(world, bones)]
    out = []
    for sm in children:
        out.append(skin(sm, mats, w_is_m0=False))
    # Which way does the posed model face (raw OGF space) compared with its bind (T-pose)?
    # The stalker_animation root is yawed 180 deg relative to the stalker bind pose, the trader
    # animation is not. The .m360 has to keep the facing the renderer expects (T-pose facing),
    # so the exporter's 180 deg yaw is applied only when pose facing == bind facing.
    x_axis = (1.0, 0.0, 0.0)
    toe = toebone(bones)
    posed_fwd = mat_vec(world[toe.index].r, x_axis)
    bind_fwd = mat_vec(toe.bind_world.r, x_axis)
    flip = (posed_fwd[0] * bind_fwd[0] + posed_fwd[2] * bind_fwd[2]) > 0.0
    return r, length, out, flip


def toebone(bones):
    for b in bones:
        if b.name == "bip01_l_toe0":
            return b
    return bones[0]


def normalize(pos_list, nrm_list, uvs, flip=True):
    """export_soc_npcs.normalize_npc_submeshes on an already posed submesh.
    flip = rotate 180 deg around Y (the exporter step), then feet on Y = 0."""
    sx, sz = (-1.0, -1.0) if flip else (1.0, 1.0)
    gmin = min(p[1] for p in pos_list)
    verts = []
    for p, n, uv in zip(pos_list, nrm_list, uvs):
        nx, ny, nz = sx * n[0], n[1], sz * n[2]
        ln = math.sqrt(nx * nx + ny * ny + nz * nz)
        if ln > 1e-6:
            nx, ny, nz = nx / ln, ny / ln, nz / ln
        else:
            nx, ny, nz = 0.0, 1.0, 0.0
        verts.append((sx * p[0], p[1] - gmin, sz * p[2], nx, ny, nz, uv[0], uv[1]))
    return verts


def read_m360_header(path):
    blob = path.read_bytes()
    return struct.unpack_from(">IIII6fII", blob, 0), blob


def fmt_aabb(lo, hi):
    return "X[%6.3f..%6.3f] Y[%6.3f..%6.3f] Z[%6.3f..%6.3f] span=(X %.3f, Y %.3f, Z %.3f)" % (
        lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2])


def bake_all(out_dir, only=None, motion_override=None):
    """Back up (never overwrite an existing backup) and rewrite every *.m360 + manifest."""
    src = load_sources()
    report = []
    for npc_id, (_ogf, bones, children, omfs, _ref) in src.items():
        if only and npc_id != only:
            continue
        omf_sub, mname, frame = POSES[npc_id]
        if motion_override:
            mname = motion_override
        r, length, posed, flip = pose_children(bones, children, omfs, omf_sub, mname, frame)
        files = sorted(out_dir.glob("%s_*.m360" % npc_id))
        if len(files) != len(children):
            raise RuntimeError("%s: %d m360 files for %d submeshes" % (npc_id, len(files), len(children)))
        before_lo = [1e9] * 3
        before_hi = [-1e9] * 3
        after_lo = [1e9] * 3
        after_hi = [-1e9] * 3
        for sm, (p2, n2), path in zip(children, posed, sorted(files, key=lambda q: int(q.stem.split("_")[-1]))):
            hdr, _blob = read_m360_header(path)
            if hdr[2] != len(sm.p):
                raise RuntimeError("%s: vertex count %d != %d" % (path.name, hdr[2], len(sm.p)))
            mat_tag = hdr[10]
            verts = normalize(p2, n2, sm.uv, flip)
            if out_dir == ex.OUT_DIR or out_dir == DATA_DIRS[1]:
                bak = path.with_name(path.name + BACKUP_SUFFIX)
                if not bak.exists():
                    shutil.copy2(path, bak)
                    print("  backup  %s -> %s" % (path.name, bak.name))
            bmin, bmax = ex.write_m360(path, verts, sm.inds, mat_tag=mat_tag)
            vc, tc, vbmin, vbmax, _nb = ex.validate_m360(path)
            for a in range(3):
                before_lo[a] = min(before_lo[a], hdr[4 + a])
                before_hi[a] = max(before_hi[a], hdr[7 + a])
                after_lo[a] = min(after_lo[a], vbmin[a])
                after_hi[a] = max(after_hi[a], vbmax[a])
        print("== %s: %s:%s frame 0/%d  (%d verts/submesh total)" % (npc_id, r, mname, length, sum(len(s.p) for s in children)))
        print("   T-pose (before) " + fmt_aabb(before_lo, before_hi))
        print("   pose   (after)  " + fmt_aabb(after_lo, after_hi))
        report.append((npc_id, r, mname, before_lo, before_hi, after_lo, after_hi))

    # manifest: refresh the npc AABB lines, record the baked pose
    man = out_dir / "npcs_manifest.txt"
    lines = man.read_text(encoding="utf-8").split("\n")
    out = []
    for ln in lines:
        parts = ln.split()
        if parts and parts[0] == "npc":
            for npc_id, r, mname, blo, bhi, alo, ahi in report:
                if parts[1] == npc_id:
                    ln = "npc %s %s %s %s %s %.3f %.3f %.3f %.3f %.3f %.3f" % (
                        parts[1], parts[2], parts[3], parts[4], parts[5], alo[0], alo[1], alo[2], ahi[0], ahi[1], ahi[2])
        if parts and parts[0] == "#":
            pass
        out.append(ln)
    out = [l for l in out if not l.startswith("# pose ")]
    for npc_id, r, mname, blo, bhi, alo, ahi in report:
        out.insert(3, "# pose %s %s:%s frame 0 (baked, no T-pose)" % (npc_id, r.split("\\")[-1], mname))
    man.write_text("\n".join(out), encoding="utf-8", newline="\n")
    return report


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--diag", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--out")
    ap.add_argument("--motions", action="store_true", help="diag: list every motion")
    ap.add_argument("--pose", help="diag: '<npc>:<exact motion>:<frame>' -> AABB before/after, writes nothing")
    ap.add_argument("--npc", help="bake only this npc id")
    ap.add_argument("--motion", help="override the motion name for --npc")
    args = ap.parse_args()

    if args.pose:
        want_npc, want_motion, frame = args.pose.split(":")
        src = load_sources()
        raw, bones, children, omfs, ref = src[want_npc]
        r, length, posed, flip = pose_children(bones, children, omfs, "", want_motion, int(frame))
        blo = [1e9] * 3
        bhi = [-1e9] * 3
        alo = [1e9] * 3
        ahi = [-1e9] * 3
        for sm, (p2, n2) in zip(children, posed):
            v0 = normalize(sm.p, sm.n, sm.uv)
            v1 = normalize(p2, n2, sm.uv, flip)
            for a in range(3):
                blo[a] = min(blo[a], min(v[a] for v in v0))
                bhi[a] = max(bhi[a], max(v[a] for v in v0))
                alo[a] = min(alo[a], min(v[a] for v in v1))
                ahi[a] = max(ahi[a], max(v[a] for v in v1))
        print("== %s: %s:%s frame %s/%d  exporter yaw flip=%s" % (want_npc, r, want_motion, frame, length, flip))
        print("   T-pose (before) " + fmt_aabb(blo, bhi))
        print("   pose   (after)  " + fmt_aabb(alo, ahi))
        return 0

    if args.out:
        out_dir = Path(args.out)
        out_dir.mkdir(parents=True, exist_ok=True)
        for f in sorted(ex.OUT_DIR.glob("*")):
            if f.is_file():
                shutil.copy2(f, out_dir / f.name)
        bake_all(out_dir, args.npc, args.motion)
        return 0

    # default: real bake into Stalker360_Native/Data and its Build\Data mirror
    if not args.npc:
        for d in DATA_DIRS:
            if d.is_dir():
                print("[%s]" % d)
                bake_all(d)
    else:
        for d in DATA_DIRS:
            if d.is_dir():
                print("[%s]" % d)
                bake_all(d, args.npc, args.motion)
    return 0


if __name__ == "__main__":
    sys.exit(main())

