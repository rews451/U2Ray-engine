"""
blender_export_u2ray.py — Export selected Blender objects to U2Ray Engine scene.txt
Converts Blender Z-up coordinates -> Direct3D 9 Y-up coordinates.

Usage (Blender CLI):
  blender --background scene.blend --python Tools/blender_export_u2ray.py -- out_scene.txt
Or run directly from Blender's Scripting workspace (writes scene.txt next to .blend).
"""

import os
import sys
import bpy


def detect_collider(obj):
    prop = obj.get("u2ray_collider")
    if isinstance(prop, str) and prop.upper() in ("AABB", "SPHERE", "NONE"):
        return prop.upper()
    name = obj.name.lower()
    if "sphere" in name or "_sph" in name:
        return "SPHERE"
    if "col" in name or "box" in name or "wall" in name or "aabb" in name:
        return "AABB"
    return "NONE"


def blender_to_d3d_pos(v):
    # Blender (X right, Y forward, Z up) -> D3D9 Y-up (X right, Y up, Z forward)
    return (v.x, v.z, v.y)


def blender_to_d3d_rot(e):
    return (e.x, e.z, e.y)


def blender_to_d3d_scale(s):
    return (s.x, s.z, s.y)


def export_selected(out_path):
    objs = list(bpy.context.selected_objects)
    if not objs:
        objs = list(bpy.context.scene.objects)

    lines = [
        "# Exported by Tools/blender_export_u2ray.py (Blender Z-up -> D3D9 Y-up)",
        "# Format: entity <name> <px> <py> <pz> <rx> <ry> <rz> <sx> <sy> <sz> <parent|-> <NONE|AABB|SPHERE>",
    ]

    for obj in objs:
        name = obj.name.replace(" ", "_")
        px, py, pz = blender_to_d3d_pos(obj.location)
        rx, ry, rz = blender_to_d3d_rot(obj.rotation_euler)
        sx, sy, sz = blender_to_d3d_scale(obj.scale)
        parent = obj.parent.name.replace(" ", "_") if obj.parent else "-"
        col = detect_collider(obj)
        lines.append(
            f"entity {name} {px:.3f} {py:.3f} {pz:.3f} "
            f"{rx:.4f} {ry:.4f} {rz:.4f} "
            f"{sx:.3f} {sy:.3f} {sz:.3f} {parent} {col}"
        )

    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"[U2Ray] Exported {len(objs)} entities -> {out_path}")


if __name__ == "__main__":
    out = None
    if "--" in sys.argv:
        args = sys.argv[sys.argv.index("--") + 1:]
        if args:
            out = args[0]
    if not out:
        base = os.path.dirname(bpy.data.filepath) if bpy.data.filepath else os.getcwd()
        out = os.path.join(base, "scene.txt")
    export_selected(out)
