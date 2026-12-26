#!/usr/bin/env python3
"""
blender_export_cordon.py — Blender 5.2 LTS Scene Exporter for Stalker360_Native.

Run inside Blender 5.2 LTS (Scripting tab -> Open -> Run Script) or headless:
  blender --background scene.blend --python Scripts/blender_export_cordon.py

Uses Blender 4+/5.2 native `bpy.ops.wm.obj_export` (no legacy export_scene.obj).

==============================================================================
COORDINATE, WINDING & ROTATION CONVERSION FORMULAS (Blender -> Stalker360 Engine)
==============================================================================
1. Position Mapping (Blender RH Z-up -> Engine Direct3D 9 LH Y-up):
     x_eng =  x_blender
     y_eng =  z_blender
     z_eng =  y_blender
   Permutation matrix P = [[1, 0, 0], [0, 0, 1], [0, 1, 0]] (P^-1 = P).

2. Mesh Vertex & Winding Pipeline:
   - `bpy.ops.wm.obj_export(forward_axis='NEGATIVE_Z', up_axis='Y')` writes:
       v_obj = (x_blender, z_blender, -y_blender)   [RH Y-up]
   - `Scripts/convert_mesh.py` (--rh-to-lh, default) negates Z and swaps
     triangle winding (i0, i2, i1):
       v_m360 = (x_obj, y_obj, -z_obj) = (x_blender, z_blender, y_blender) = P * v_blender
     Triangle winding turns RH CCW -> LH CW for D3DCULL_CCW front-face culling.

3. Rotation Mapping (`XMMatrixRotationRollPitchYaw(rx, ry, rz)` in Renderer360.cpp):
   - Blender world rotation R_b (3x3 column-vector) transforms v_b -> R_b * v_b.
   - Engine column-vector rotation: R_col = P * R_b * P.
   - DirectXMath uses row-vector matrices: R_row = R_col^T = P * R_b^T * P
     and builds XMMatrixRotationRollPitchYaw(rx, ry, rz) = Rz(rz) * Rx(rx) * Ry(ry):
       R_row[2]    = (cos(rx)*sin(ry), -sin(rx), cos(rx)*cos(ry))
       R_row[:][1] = (sin(rz)*cos(rx),  cos(rz)*cos(rx), -sin(rx))
     Extraction (returned in degrees for cordon_level_blender.txt):
       rx = asin(clamp(-R_row[2][1], -1, 1))
       ry = atan2(R_row[2][0], R_row[2][2])    [or atan2(-R_row[0][2], R_row[0][0]) at gimbal lock]
       rz = atan2(R_row[0][1], R_row[1][1])    [or 0 at gimbal lock]

4. Enemy Forward Yaw (radians, Enemies360.cpp expects sin(yaw), cos(yaw) in XZ):
   - Blender local forward is +Y = (0, 1, 0). Transform by R_b -> (fx_b, fy_b, fz_b).
   - Map to Engine (fx_eng, fz_eng) = (fx_b, fy_b) -> yaw = atan2(fx_b, fy_b).
==============================================================================

Object Naming Conventions in Blender:
  COL_*             -> Invisible AABB collider: col cx cy cz sx sy sz <mat>
                       Optional material suffix or custom prop `mat` (concrete/metal/wood/brick/ground)
  SPAWN_PLAYER      -> player_spawn x y z
  CAMPFIRE          -> campfire x y z
  LAMP_*            -> bunker_lamp x y z
  ENEMY_BANDIT_*    -> enemy bandit <patrols> x y z yaw <maxHP>  (add _IDLE for stationary)
  ENEMY_DOG_*       -> enemy dog <patrols> x y z yaw <maxHP>     (add _IDLE for stationary)
  Other MESH        -> Deduplicated by obj.data.name -> exported as .obj -> converted via
                       Scripts/convert_mesh.py to Data/Assets/<name>.m360 -> `mesh ...`
==============================================================================
"""

from __future__ import annotations

import math
import re
import sys
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parent.parent
SCRIPTS_DIR = PROJECT_ROOT / "Scripts"
RAW_EXPORT_DIR = PROJECT_ROOT / "AssetsRaw" / "BlenderExport"
DATA_DIR = PROJECT_ROOT / "Stalker360_Native" / "Data"
ASSETS_OUT_DIR = DATA_DIR / "Assets"
DEFAULT_LEVEL_OUT = DATA_DIR / "cordon_level_blender.txt"

VALID_MATERIALS = ("ground", "concrete", "metal", "wood", "brick", "flesh")


def sanitize_name(name: str) -> str:
    clean = re.sub(r"[^A-Za-z0-9_\-]+", "_", name.strip()).strip("_")
    return clean or "unnamed"


def blender_pos_to_engine(x_b: float, y_b: float, z_b: float) -> tuple[float, float, float]:
    """(x_b, y_b, z_b) RH Z-up -> (x_b, z_b, y_b) LH Y-up."""
    return (x_b, z_b, y_b)


def blender_rot3x3_to_engine_dxm_deg(rot_3x3) -> tuple[float, float, float]:
    """
    Convert a 3x3 Blender column-vector rotation matrix R_b into
    (rx_deg, ry_deg, rz_deg) for XMMatrixRotationRollPitchYaw(rx, ry, rz).
    R_row = P * R_b^T * P where P swaps indices 1 and 2.
    """
    perm = (0, 2, 1)
    r_row = [
        [rot_3x3[perm[j]][perm[i]] for j in range(3)]
        for i in range(3)
    ]

    sin_rx = max(-1.0, min(1.0, -r_row[2][1]))
    rx = math.asin(sin_rx)
    cos_rx = math.cos(rx)

    if abs(cos_rx) > 1e-5:
        ry = math.atan2(r_row[2][0], r_row[2][2])
        rz = math.atan2(r_row[0][1], r_row[1][1])
    else:
        rz = 0.0
        ry = math.atan2(-r_row[0][2], r_row[0][0])

    return (math.degrees(rx), math.degrees(ry), math.degrees(rz))


def blender_rot3x3_to_enemy_yaw_rad(rot_3x3) -> float:
    """Blender +Y forward vector (column 1 of R_b) -> Engine XZ yaw radians."""
    fx_b = rot_3x3[0][1]
    fy_b = rot_3x3[1][1]
    # Engine forward = (fx_b, fy_b) in (X, Z)
    if abs(fx_b) < 1e-7 and abs(fy_b) < 1e-7:
        return 0.0
    return math.atan2(fx_b, fy_b)


def infer_material(obj, default_mat: str = "concrete") -> str:
    custom = obj.get("mat") if hasattr(obj, "get") else None
    if isinstance(custom, str) and custom.lower() in VALID_MATERIALS:
        return custom.lower()
    upper = obj.name.upper()
    for m in VALID_MATERIALS:
        if f"_{m.upper()}" in upper:
            return m
    return default_mat


def resolve_object_texture(obj, default_mat: str) -> str:
    """Return Assets/<tex>.t360 if found/specified, else built-in material name."""
    custom_tex = obj.get("t360") or obj.get("tex")
    if isinstance(custom_tex, str) and custom_tex.strip():
        return custom_tex.strip().replace("\\", "/")

    if getattr(obj, "type", "") == "MESH" and getattr(obj.data, "materials", None):
        for mat in obj.data.materials:
            if not mat or not getattr(mat, "use_nodes", False) or not mat.node_tree:
                continue
            for node in mat.node_tree.nodes:
                if node.type == "TEX_IMAGE" and getattr(node, "image", None):
                    stem = sanitize_name(Path(node.image.filepath or node.image.name).stem)
                    cand = ASSETS_OUT_DIR / f"{stem}.t360"
                    if cand.is_file():
                        return f"Assets/{stem}.t360"
    return default_mat


def export_unique_mesh_to_m360(bpy, obj_data, safe_mesh_name: str, material_tag: str) -> Path:
    """
    Create a temporary identity object for `obj_data`, export .obj via Blender 5.2
    `bpy.ops.wm.obj_export`, and compile to Big-Endian .m360 via convert_mesh.py.
    """
    if str(SCRIPTS_DIR) not in sys.path:
        sys.path.insert(0, str(SCRIPTS_DIR))
    import convert_mesh  # local Scripts/convert_mesh.py

    RAW_EXPORT_DIR.mkdir(parents=True, exist_ok=True)
    ASSETS_OUT_DIR.mkdir(parents=True, exist_ok=True)

    obj_path = RAW_EXPORT_DIR / f"{safe_mesh_name}.obj"
    m360_path = ASSETS_OUT_DIR / f"{safe_mesh_name}.m360"

    temp_obj = bpy.data.objects.new(f"__export_tmp_{safe_mesh_name}", obj_data)
    bpy.context.scene.collection.objects.link(temp_obj)
    prev_active = bpy.context.view_layer.objects.active
    prev_selected = [o for o in bpy.context.selected_objects]

    try:
        bpy.ops.object.select_all(action="DESELECT")
        temp_obj.matrix_world.identity()
        temp_obj.select_set(True)
        bpy.context.view_layer.objects.active = temp_obj

        bpy.ops.wm.obj_export(
            filepath=str(obj_path),
            export_selected_objects=True,
            forward_axis="NEGATIVE_Z",
            up_axis="Y",
            export_uv=True,
            export_normals=True,
            export_materials=False,
            export_triangulated_mesh=True,
            apply_modifiers=True,
        )
    finally:
        bpy.data.objects.remove(temp_obj, do_unlink=True)
        bpy.ops.object.select_all(action="DESELECT")
        for o in prev_selected:
            if o.name in bpy.data.objects:
                o.select_set(True)
        if prev_active and prev_active.name in bpy.data.objects:
            bpy.context.view_layer.objects.active = prev_active

    verts, tris, nbytes = convert_mesh.convert_obj_to_m360(
        obj_path=obj_path,
        out_path=m360_path,
        material_name=material_tag,
        scale=1.0,
        rh_to_lh=True,
        flip_winding=False,
        flip_v=True,
    )
    print(f"[BLENDER->M360] {safe_mesh_name}.m360: {verts} verts, {tris} tris, {nbytes} B")
    return m360_path


def export_cordon_scene(output_level_path: Path = DEFAULT_LEVEL_OUT) -> None:
    import bpy  # Available inside Blender

    scene = bpy.context.scene
    depsgraph = bpy.context.evaluated_depsgraph_get()

    player_spawn = (0.0, 1.7, -10.5)
    bunker_lamp = (-8.4, 2.25, -4.0)
    campfire = (-3.4, 0.85, 7.2)
    extra_lamps: list[str] = []

    col_lines: list[str] = []
    mesh_lines: list[str] = []
    enemy_lines: list[str] = []

    # Cache sanitized mesh data name -> exported material tag
    exported_meshes: dict[str, Path] = {}

    if bpy.context.mode != "OBJECT":
        bpy.ops.object.mode_set(mode="OBJECT")

    objects_sorted = sorted(scene.objects, key=lambda o: o.name)
    for obj in objects_sorted:
        if obj.name.startswith("__export_tmp_") or obj.hide_render:
            continue

        upper = obj.name.upper()
        loc_b, rot_q, scale_b = obj.matrix_world.decompose()
        rot_m = rot_q.to_matrix()
        ex, ey, ez = blender_pos_to_engine(loc_b.x, loc_b.y, loc_b.z)

        # 1. Special level markers / empties
        if upper == "SPAWN_PLAYER" or upper.startswith("SPAWN_PLAYER."):
            eye_y = ey if ey >= 0.5 else 1.7
            player_spawn = (ex, eye_y, ez)
            continue

        if upper == "CAMPFIRE" or upper.startswith("CAMPFIRE."):
            campfire = (ex, ey, ez)
            continue

        if upper.startswith("LAMP_"):
            if not extra_lamps:
                bunker_lamp = (ex, ey, ez)
                extra_lamps.append(obj.name)
            else:
                extra_lamps.append(f"# extra lamp {obj.name}: {ex:.3f} {ey:.3f} {ez:.3f}")
            continue

        if upper.startswith("ENEMY_BANDIT_"):
            patrols = 0 if "_IDLE" in upper else int(obj.get("patrols", 1))
            max_hp = float(obj.get("hp", 100.0))
            yaw = blender_rot3x3_to_enemy_yaw_rad(rot_m)
            enemy_lines.append(
                f"enemy bandit {patrols} {ex:.3f} {ey:.3f} {ez:.3f} {yaw:.5f} {max_hp:.1f}"
            )
            continue

        if upper.startswith("ENEMY_DOG_"):
            patrols = 0 if "_IDLE" in upper else int(obj.get("patrols", 1))
            max_hp = float(obj.get("hp", 60.0))
            yaw = blender_rot3x3_to_enemy_yaw_rad(rot_m)
            enemy_lines.append(
                f"enemy dog {patrols} {ex:.3f} {ey:.3f} {ez:.3f} {yaw:.5f} {max_hp:.1f}"
            )
            continue

        # 2. Invisible AABB Colliders (COL_*)
        if upper.startswith("COL_"):
            eval_obj = obj.evaluated_get(depsgraph)
            corners_eng = [
                blender_pos_to_engine(*(eval_obj.matrix_world @ corner))
                for corner in eval_obj.bound_box
            ]
            min_x = min(c[0] for c in corners_eng)
            min_y = min(c[1] for c in corners_eng)
            min_z = min(c[2] for c in corners_eng)
            max_x = max(c[0] for c in corners_eng)
            max_y = max(c[1] for c in corners_eng)
            max_z = max(c[2] for c in corners_eng)
            cx = 0.5 * (min_x + max_x)
            cy = 0.5 * (min_y + max_y)
            cz = 0.5 * (min_z + max_z)
            sx = max(0.10, max_x - min_x)
            sy = max(0.10, max_y - min_y)
            sz = max(0.10, max_z - min_z)
            col_mat = infer_material(obj, "concrete")
            col_lines.append(
                f"col {cx:.3f} {cy:.3f} {cz:.3f} {sx:.3f} {sy:.3f} {sz:.3f} {col_mat}"
            )
            continue

        # 3. Regular MESH objects -> deduplicate by obj.data.name -> .m360
        if obj.type == "MESH" and obj.data is not None and len(obj.data.polygons) > 0:
            mesh_key = sanitize_name(obj.data.name)
            mat_tag = infer_material(obj, "concrete")

            if mesh_key not in exported_meshes:
                exported_meshes[mesh_key] = export_unique_mesh_to_m360(
                    bpy, obj.data, mesh_key, mat_tag
                )

            rx, ry, rz = blender_rot3x3_to_engine_dxm_deg(rot_m)
            uni_scale = (abs(scale_b.x) + abs(scale_b.y) + abs(scale_b.z)) / 3.0
            if max(abs(scale_b.x - uni_scale), abs(scale_b.y - uni_scale), abs(scale_b.z - uni_scale)) > 0.02:
                print(
                    f"[WARN] Non-uniform scale on '{obj.name}' ({scale_b.x:.2f}, {scale_b.y:.2f}, {scale_b.z:.2f}); "
                    f"using average {uni_scale:.3f}. Apply Scale (Ctrl+A) in Blender for exact silhouette."
                )

            tex_ref = resolve_object_texture(obj, mat_tag)
            solid = int(obj.get("solid", 1))
            mesh_lines.append(
                f"mesh Assets/{mesh_key}.m360 {ex:.3f} {ey:.3f} {ez:.3f} "
                f"{rx:.2f} {ry:.2f} {rz:.2f} {uni_scale:.3f} {tex_ref} {solid} {mat_tag}"
            )

    lines = [
        "# Stalker360_Native — Level exported from Blender 5.2 LTS",
        f"# Unique .m360 meshes: {len(exported_meshes)} | Instances: {len(mesh_lines)} | Colliders: {len(col_lines)} | Enemies: {len(enemy_lines)}",
        "",
        f"player_spawn {player_spawn[0]:.3f} {player_spawn[1]:.3f} {player_spawn[2]:.3f}",
        f"bunker_lamp  {bunker_lamp[0]:.3f} {bunker_lamp[1]:.3f} {bunker_lamp[2]:.3f}",
        f"campfire     {campfire[0]:.3f} {campfire[1]:.3f} {campfire[2]:.3f}",
        "",
    ]
    if len(extra_lamps) > 1:
        lines.extend(extra_lamps[1:])
        lines.append("")

    if mesh_lines:
        lines.append("# Mesh Instances (.m360)")
        lines.extend(mesh_lines)
        lines.append("")

    if col_lines:
        lines.append("# Invisible AABB Colliders (COL_*)")
        lines.extend(col_lines)
        lines.append("")

    if enemy_lines:
        lines.append("# Enemy Spawns")
        lines.extend(enemy_lines)
        lines.append("")

    output_level_path.parent.mkdir(parents=True, exist_ok=True)
    output_level_path.write_text("\n".join(lines), encoding="utf-8")
    print(f"[EXPORT OK] Level written -> {output_level_path}")


def _selftest_math() -> None:
    """Verify P * R_b * P <-> XMMatrixRotationRollPitchYaw round-trip accuracy."""
    def rot_x_lh(a):
        c, s = math.cos(a), math.sin(a)
        return [[1, 0, 0], [0, c, s], [0, -s, c]]

    def rot_y_lh(a):
        c, s = math.cos(a), math.sin(a)
        return [[c, 0, -s], [0, 1, 0], [s, 0, c]]

    def rot_z_lh(a):
        c, s = math.cos(a), math.sin(a)
        return [[c, s, 0], [-s, c, 0], [0, 0, 1]]

    def mat_mul(A, B):
        return [[sum(A[i][k] * B[k][j] for k in range(3)) for j in range(3)] for i in range(3)]

    def rot_b_euler_xyz(ax, ay, az):
        # Standard RH column-vector Rz * Ry * Rx
        cx, sx = math.cos(ax), math.sin(ax)
        cy, sy = math.cos(ay), math.sin(ay)
        cz, sz = math.cos(az), math.sin(az)
        rx = [[1, 0, 0], [0, cx, -sx], [0, sx, cx]]
        ry = [[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]]
        rz = [[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]]
        return mat_mul(rz, mat_mul(ry, rx))

    for degs in [(0, 0, 0), (15, -25, 40), (90, 0, 35), (-90, 20, -45), (12, 85, -135)]:
        Rb = rot_b_euler_xyz(*[math.radians(d) for d in degs])
        rx_d, ry_d, rz_d = blender_rot3x3_to_engine_dxm_deg(Rb)
        R_row = mat_mul(rot_z_lh(math.radians(rz_d)), mat_mul(rot_x_lh(math.radians(rx_d)), rot_y_lh(math.radians(ry_d))))
        perm = (0, 2, 1)
        R_row_expected = [[Rb[perm[j]][perm[i]] for j in range(3)] for i in range(3)]
        err = max(abs(R_row[i][j] - R_row_expected[i][j]) for i in range(3) for j in range(3))
        assert err < 1e-12, f"Mismatch for {degs}: err={err}"
    print("[SELFTEST] Rotation & coordinate round-trip verified (max err < 1e-12)")


if __name__ == "__main__":
    if "--selftest" in sys.argv:
        _selftest_math()
    else:
        export_cordon_scene(DEFAULT_LEVEL_OUT)
