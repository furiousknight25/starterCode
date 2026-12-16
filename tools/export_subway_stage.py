#!/usr/bin/env python3
"""Headless Blender exporter for Counter-Effects subway stage geometry, textures, and lights.

Usage:
  blender -b path/to/subway.blend --python tools/export_subway_stage.py -- --out-dir OpenGL
"""

import argparse
import json
import math
import os
import shutil
import sys

import bpy
import mathutils


C_BLEND_TO_GL = mathutils.Matrix((
    (1.0, 0.0, 0.0, 0.0),
    (0.0, 0.0, 1.0, 0.0),
    (0.0, -1.0, 0.0, 0.0),
    (0.0, 0.0, 0.0, 1.0),
))
C_GL_TO_BLEND = C_BLEND_TO_GL.inverted()


def mat_blend_to_gl_trs(m_blend):
    """Converts a 4x4 Blender Z-up transform matrix into OpenGL Y-up decomposed TRS."""
    m_gl = C_BLEND_TO_GL @ m_blend @ C_GL_TO_BLEND
    pos, quat, scale = m_gl.decompose()
    return {
        "pos": [round(float(pos.x), 5), round(float(pos.y), 5), round(float(pos.z), 5)],
        "rot_xyzw": [
            round(float(quat.x), 6),
            round(float(quat.y), 6),
            round(float(quat.z), 6),
            round(float(quat.w), 6),
        ],
        "scale": [round(float(scale.x), 5), round(float(scale.y), 5), round(float(scale.z), 5)],
    }


def blender_to_gl_vec(vec):
    """Converts Blender Z-up (x, y, z) to OpenGL Y-up (x, z, -y) matching obj_export(-Z, Y)."""
    return [float(vec[0]), float(vec[2]), float(-vec[1])]


def blender_to_gl_dir(vec):
    """Converts and normalizes a Blender Z-up direction vector to OpenGL Y-up."""
    gx, gy, gz = blender_to_gl_vec(vec)
    length = math.sqrt(gx * gx + gy * gy + gz * gz)
    if length > 1e-6:
        return [gx / length, gy / length, gz / length]
    return [0.0, -1.0, 0.0]


def is_object_in_collection_tree(obj, root_collection):
    """Returns True if obj belongs to root_collection or any of its descendants."""
    if root_collection is None:
        return False
    target_names = {root_collection.name}
    stack = list(root_collection.children)
    while stack:
        c = stack.pop()
        target_names.add(c.name)
        stack.extend(c.children)
    return any(col.name in target_names for col in obj.users_collection)


def iter_collection_objects_recursive(root_collection):
    """Yields unique objects inside root_collection and its descendants."""
    seen = set()
    stack = [root_collection]
    while stack:
        col = stack.pop(0)
        if col.hide_render:
            continue
        for obj in col.objects:
            if obj.name not in seen:
                seen.add(obj.name)
                yield obj
        for child in col.children:
            stack.append(child)


def is_object_visible(obj):
    """Returns True when object is enabled for export (excludes template 'props' root kit)."""
    if obj.hide_get() or obj.hide_viewport or obj.hide_render:
        return False
    levels_root = bpy.data.collections.get("LEVELS")
    if is_object_in_collection_tree(obj, levels_root):
        return False  # Level prop visibility is managed explicitly per level collection.
    for col in obj.users_collection:
        if col.name.lower() == "props":
            return False
        if col.hide_viewport or col.hide_render:
            return False
    return True


def resolve_image_filename(img):
    """Derives the flat texture filename matching Wavefront .mtl STRIP export."""
    raw_path = img.filepath_raw or img.filepath or ""
    norm = raw_path.replace("\\", "/").lstrip("/")
    base = os.path.basename(norm)
    if base:
        return base
    return img.name


def export_textures(out_dir):
    """Writes packed (or referenced external) Blender images into out_dir."""
    exported = 0
    for img in bpy.data.images:
        if img.name in ("Render Result", "Viewer Node"):
            continue
        if img.size[0] == 0 and img.packed_file is None:
            continue

        filename = resolve_image_filename(img)
        if not filename:
            continue
        dst_path = os.path.join(out_dir, filename)

        if img.packed_file is not None:
            with open(dst_path, "wb") as f:
                f.write(img.packed_file.data)
            exported += 1
        elif img.filepath:
            src_path = bpy.path.abspath(img.filepath)
            if os.path.isfile(src_path) and os.path.abspath(src_path) != os.path.abspath(dst_path):
                shutil.copy2(src_path, dst_path)
                exported += 1
    return exported


def _iter_layer_collections(lc):
    yield lc
    for child in lc.children:
        yield from _iter_layer_collections(child)


def export_geometry(out_dir, level_mesh_objects=None):
    """Selects visible stage meshes + active LEVELS prop meshes in REST pose and writes subway.obj + subway.mtl."""
    armatures = [o for o in bpy.data.objects if o.type == "ARMATURE"]
    saved_pose_positions = {}
    saved_col_flags = []
    saved_lc_flags = []
    saved_obj_flags = []
    try:
        for arm in armatures:
            saved_pose_positions[arm.name] = arm.data.pose_position
            arm.data.pose_position = "REST"

        # Temporarily unlock collection/layer selection & level collection visibility so wm.obj_export selects every target mesh.
        for col in bpy.data.collections:
            saved_col_flags.append((col, col.hide_viewport, col.hide_select))
            if col.hide_select:
                col.hide_select = False
            if col.name.lower() == "levels" or any(col in grp.children[:] for grp in [bpy.data.collections.get("LEVELS")] if grp):
                if col.hide_viewport:
                    col.hide_viewport = False

        for lc in _iter_layer_collections(bpy.context.view_layer.layer_collection):
            saved_lc_flags.append((lc, lc.exclude, lc.hide_viewport))
            if lc.collection.name.lower() != "props" and not lc.collection.hide_render:
                lc.exclude = False
                lc.hide_viewport = False

        target_objs = []
        exported_names = set()
        for obj in bpy.data.objects:
            if obj.type == "MESH" and is_object_visible(obj):
                target_objs.append(obj)
                exported_names.add(obj.name)
        for obj in (level_mesh_objects or []):
            if obj.type == "MESH" and not obj.hide_render and obj.name not in exported_names:
                target_objs.append(obj)
                exported_names.add(obj.name)

        for obj in target_objs:
            saved_obj_flags.append((obj, obj.hide_viewport, obj.hide_get(), obj.hide_select))
            obj.hide_viewport = False
            obj.hide_set(False)
            obj.hide_select = False

        if bpy.context.object is not None and bpy.context.mode != "OBJECT":
            bpy.ops.object.mode_set(mode="OBJECT")

        bpy.context.view_layer.update()

        for o in bpy.context.view_layer.objects:
            o.select_set(False)
        mesh_count = 0
        for obj in target_objs:
            obj.select_set(True)
            if obj.select_get():
                mesh_count += 1

        obj_path = os.path.join(out_dir, "subway.obj")
        bpy.ops.wm.obj_export(
            filepath=obj_path,
            export_selected_objects=True,
            apply_modifiers=True,
            export_triangulated_mesh=True,
            export_uv=True,
            export_normals=True,
            export_materials=True,
            path_mode="STRIP",
            forward_axis="NEGATIVE_Z",
            up_axis="Y",
        )
        return mesh_count, obj_path
    finally:
        for obj, prev_vp, prev_get, prev_sel in reversed(saved_obj_flags):
            obj.hide_viewport = prev_vp
            obj.hide_set(prev_get)
            obj.hide_select = prev_sel
        for lc, prev_ex, prev_vp in reversed(saved_lc_flags):
            lc.exclude = prev_ex
            lc.hide_viewport = prev_vp
        for col, prev_vp, prev_sel in reversed(saved_col_flags):
            col.hide_viewport = prev_vp
            col.hide_select = prev_sel
        for arm in armatures:
            if arm.name in saved_pose_positions:
                arm.data.pose_position = saved_pose_positions[arm.name]
        bpy.context.view_layer.update()


def extract_world_ambient():
    """Reads World Background color and strength from scene.world shader nodes."""
    world = bpy.context.scene.world
    ambient_color = [0.050876, 0.050876, 0.050876]
    strength = 1.0
    if world and world.use_nodes and world.node_tree:
        bg = next((n for n in world.node_tree.nodes if n.type == "BACKGROUND"), None)
        if bg:
            col = bg.inputs["Color"].default_value
            ambient_color = [float(col[0]), float(col[1]), float(col[2])]
            strength = float(bg.inputs["Strength"].default_value)
    elif world:
        col = world.color
        ambient_color = [float(col[0]), float(col[1]), float(col[2])]

    return {
        "ambient_color": ambient_color,
        "ambient_strength": strength,
    }


def extract_camera():
    """Extracts the active Blender camera in OpenGL Y-up coordinates."""
    cam_obj = bpy.context.scene.camera
    if not cam_obj or cam_obj.type != "CAMERA":
        return None

    pos_gl = blender_to_gl_vec(cam_obj.matrix_world.translation)
    fwd_blend = cam_obj.matrix_world.to_3x3() @ mathutils.Vector((0.0, 0.0, -1.0))
    fwd_gl = blender_to_gl_dir(fwd_blend)

    ref_dist = 15.86
    target_gl = [pos_gl[i] + fwd_gl[i] * ref_dist for i in range(3)]

    cam_data = cam_obj.data
    is_ortho = cam_data.type == "ORTHO"
    ortho_scale = float(cam_data.ortho_scale) if is_ortho else 10.0
    ortho_half_height = ortho_scale * 0.5
    if is_ortho:
        fov_deg = math.degrees(2.0 * math.atan(ortho_half_height / ref_dist))
    else:
        fov_deg = float(math.degrees(cam_data.angle_y))

    return {
        "name": cam_obj.name,
        "type": cam_data.type,
        "orthographic": is_ortho,
        "position": [round(v, 5) for v in pos_gl],
        "target": [round(v, 5) for v in target_gl],
        "forward": [round(v, 5) for v in fwd_gl],
        "ortho_scale": round(ortho_scale, 5),
        "ortho_half_height": round(ortho_half_height, 5),
        "fov_deg": round(fov_deg, 4),
    }


def extract_lights():
    """Extracts all visible POINT, SPOT, and SUN lights in OpenGL Y-up coordinates."""
    type_map = {
        "POINT": "point",
        "SPOT": "spot",
        "SUN": "directional",
    }
    lights = []
    for obj in sorted(bpy.data.objects, key=lambda o: o.name):
        if obj.type != "LIGHT" or not is_object_visible(obj):
            continue
        light = obj.data
        if light.type not in type_map:
            continue

        pos_gl = blender_to_gl_vec(obj.matrix_world.translation)
        dir_blend = obj.matrix_world.to_3x3() @ mathutils.Vector((0.0, 0.0, -1.0))
        dir_gl = blender_to_gl_dir(dir_blend)

        entry = {
            "name": obj.name,
            "type": type_map[light.type],
            "position": [round(v, 5) for v in pos_gl],
            "direction": [round(v, 5) for v in dir_gl],
            "color": [round(float(c), 5) for c in light.color[:3]],
            "energy": round(float(light.energy), 4),
            "cutoff_distance": round(float(light.cutoff_distance), 4),
            "use_custom_distance": bool(light.use_custom_distance),
            "radius": round(float(getattr(light, "shadow_soft_size", 0.25)), 4),
        }
        if light.type == "SPOT":
            entry["spot_size_deg"] = round(float(math.degrees(light.spot_size)), 4)
            entry["spot_blend"] = round(float(light.spot_blend), 4)
        lights.append(entry)
    return lights


def parse_args(argv):
    if "--" in argv:
        argv = argv[argv.index("--") + 1 :]
    else:
        argv = []
    parser = argparse.ArgumentParser(description="Export subway.blend stage OBJ/MTL/textures/lights.json")
    default_out = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "OpenGL"))
    parser.add_argument("--out-dir", default=default_out, help="Target directory for subway.obj and subway_lights.json")
    return parser.parse_args(argv)


def _resolve_mesh_bone_binding(obj, armature_map):
    """Finds controlling (armature_name, bone_name) via Bone parenting or dominant Vertex Group."""
    if obj.parent and obj.parent.name in armature_map and obj.parent_type == "BONE" and obj.parent_bone:
        return obj.parent.name, obj.parent_bone

    for mod in obj.modifiers:
        if mod.type == "ARMATURE" and mod.object and mod.object.name in armature_map:
            arm_obj = mod.object
            bone_names = set(arm_obj.data.bones.keys())
            vg_weights = {}
            for vg in obj.vertex_groups:
                if vg.name in bone_names:
                    vg_weights[vg.index] = (vg.name, 0.0)
            if not vg_weights:
                continue
            for v in obj.data.vertices:
                for g in v.groups:
                    if g.group in vg_weights:
                        bname, acc = vg_weights[g.group]
                        vg_weights[g.group] = (bname, acc + g.weight)
            best_name = None
            best_w = -1.0
            for bname, acc in vg_weights.values():
                if acc > best_w:
                    best_w = acc
                    best_name = bname
            if best_name:
                return arm_obj.name, best_name
    return None


def _action_has_pose_bone_curves(action):
    """Returns True if action animates pose.bones rather than non-rig object transforms."""
    layers = getattr(action, "layers", None)
    if layers is not None:
        for layer in layers:
            for strip in getattr(layer, "strips", []):
                for cb in getattr(strip, "channelbags", []):
                    for fc in getattr(cb, "fcurves", []):
                        if "pose.bones[" in fc.data_path:
                            return True
        return False
    for fc in getattr(action, "fcurves", []):
        if "pose.bones[" in fc.data_path:
            return True
    return False


def _find_armature_action_slot(arm_obj, action):
    """Finds the Blender 5 action slot that drives arm_obj's pose bones (not an unrelated mesh slot)."""
    slots = getattr(action, "slots", None)
    if not slots:
        return None
    layers = getattr(action, "layers", None)
    pose_slots = []
    if layers is not None:
        for layer in layers:
            for strip in getattr(layer, "strips", []):
                for cb in getattr(strip, "channelbags", []):
                    cb_slot = getattr(cb, "slot", None)
                    if cb_slot is None:
                        continue
                    if any("pose.bones[" in fc.data_path for fc in getattr(cb, "fcurves", [])):
                        pose_slots.append(cb_slot)
    for slot in pose_slots:
        if getattr(slot, "name_display", "") == arm_obj.name:
            return slot
    if pose_slots:
        return pose_slots[0]
    for slot in slots:
        if getattr(slot, "target_id_type", "OBJECT") == "OBJECT" and getattr(slot, "name_display", "") == arm_obj.name:
            return slot
    for slot in slots:
        if getattr(slot, "target_id_type", "OBJECT") == "OBJECT":
            return slot
    return None


def _assign_object_action_slot(arm_obj, anim_data, action):
    """Assigns action and compatible Blender 5 Armature slot if present."""
    anim_data.action = action
    if hasattr(anim_data, "action_slot"):
        slot = _find_armature_action_slot(arm_obj, action)
        if slot is not None:
            anim_data.action_slot = slot


def _restore_armature_transform(arm, saved_trs):
    arm.location = saved_trs["loc"].copy()
    arm.rotation_mode = saved_trs["rot_mode"]
    arm.rotation_euler = saved_trs["rot_euler"].copy()
    arm.rotation_quaternion = saved_trs["rot_quat"].copy()
    arm.scale = saved_trs["scale"].copy()


def extract_rig_and_actions():
    """Extracts rest-pose Armature bones, mesh->bone bindings, and baked Action clips."""
    scene = bpy.context.scene
    fps = float(scene.render.fps) / max(1e-6, float(scene.render.fps_base))
    armatures = sorted([o for o in bpy.data.objects if o.type == "ARMATURE"], key=lambda o: o.name)
    armature_map = {a.name: a for a in armatures}

    bones = []
    bindings = {}
    if not armatures:
        return {"schema_version": 1, "coordinate_space": "opengl_y_up", "bones": [], "bindings": {}, "clips": []}

    saved_frame = scene.frame_current
    saved_arm_state = {}
    try:
        for arm in armatures:
            ad = arm.animation_data
            saved_arm_state[arm.name] = {
                "pose_pos": arm.data.pose_position,
                "action": ad.action if ad else None,
                "action_slot": getattr(ad, "action_slot", None) if ad else None,
                "use_nla": ad.use_nla if ad else False,
                "loc": arm.location.copy(),
                "rot_mode": arm.rotation_mode,
                "rot_euler": arm.rotation_euler.copy(),
                "rot_quat": arm.rotation_quaternion.copy(),
                "scale": arm.scale.copy(),
            }
            if ad is not None:
                ad.use_nla = False
            arm.data.pose_position = "REST"
        scene.frame_set(saved_frame)
        bpy.context.view_layer.update()

        for arm in armatures:
            for bone in arm.data.bones:
                bones.append({
                    "armature": arm.name,
                    "name": bone.name,
                    "rest_world": mat_blend_to_gl_trs(arm.matrix_world @ bone.matrix_local),
                })

        for obj in sorted(bpy.data.objects, key=lambda o: o.name):
            if obj.type == "MESH" and is_object_visible(obj):
                bound = _resolve_mesh_bone_binding(obj, armature_map)
                if bound is not None:
                    bindings[obj.name] = {"armature": bound[0], "bone": bound[1]}

        for arm in armatures:
            arm.data.pose_position = "POSE"

        clips = []
        for action in sorted(bpy.data.actions, key=lambda a: a.name):
            if not _action_has_pose_bone_curves(action):
                continue
            f0, f1 = action.frame_range
            start_frame = int(math.floor(f0))
            end_frame = int(math.ceil(f1))
            if end_frame < start_frame:
                continue

            tracks_by_key = {}
            for arm in armatures:
                _restore_armature_transform(arm, saved_arm_state[arm.name])
                for pbone in arm.pose.bones:
                    pbone.matrix_basis.identity()
                if arm.animation_data is None:
                    arm.animation_data_create()
                arm.animation_data.use_nla = False
                _assign_object_action_slot(arm, arm.animation_data, action)
                for bname in arm.data.bones.keys():
                    tracks_by_key[(arm.name, bname)] = []

            for frame in range(start_frame, end_frame + 1):
                scene.frame_set(frame)
                bpy.context.view_layer.update()
                for arm in armatures:
                    _restore_armature_transform(arm, saved_arm_state[arm.name])
                    for pbone in arm.pose.bones:
                        tracks_by_key[(arm.name, pbone.name)].append(
                            mat_blend_to_gl_trs(arm.matrix_world @ pbone.matrix)
                        )

            tracks = []
            for (arm_name, bname), samples in sorted(tracks_by_key.items()):
                if not samples:
                    continue
                tracks.append({
                    "armature": arm_name,
                    "bone": bname,
                    "samples": samples,
                })

            num_frames = max(1, (end_frame - start_frame) + 1)
            clips.append({
                "name": action.name,
                "fps": round(fps, 4),
                "duration_sec": round(float(num_frames - 1) / fps, 5),
                "tracks": tracks,
            })

        clip_names = {c["name"] for c in clips}
        if "train_leave" in clip_names and "train_enter" not in clip_names:
            leave_clip = next(c for c in clips if c["name"] == "train_leave")
            enter_tracks = []
            for tr in leave_clip["tracks"]:
                enter_tracks.append({
                    "armature": tr["armature"],
                    "bone": tr["bone"],
                    "samples": list(reversed(tr["samples"])),
                })
            clips.append({
                "name": "train_enter",
                "fps": leave_clip["fps"],
                "duration_sec": leave_clip["duration_sec"],
                "tracks": enter_tracks,
            })
            clips.sort(key=lambda c: c["name"])

        return {
            "schema_version": 1,
            "coordinate_space": "opengl_y_up",
            "bones": bones,
            "bindings": bindings,
            "clips": clips,
        }
    finally:
        for arm in armatures:
            st = saved_arm_state[arm.name]
            _restore_armature_transform(arm, st)
            arm.data.pose_position = st["pose_pos"]
            if arm.animation_data is not None:
                arm.animation_data.use_nla = st["use_nla"]
                arm.animation_data.action = st["action"]
                if hasattr(arm.animation_data, "action_slot"):
                    arm.animation_data.action_slot = st["action_slot"]
        scene.frame_set(saved_frame)
        bpy.context.view_layer.update()


def _build_screen_projector(arena_size=1080.0):
    """Builds a 3D Blender world -> 2D top-left arena pixel projector matching SubwayRenderer."""
    cam_obj = bpy.context.scene.camera
    if cam_obj and cam_obj.type == "CAMERA":
        cam_pos = mathutils.Vector(blender_to_gl_vec(cam_obj.matrix_world.translation))
        fwd_blend = cam_obj.matrix_world.to_3x3() @ mathutils.Vector((0.0, 0.0, -1.0))
        fwd = mathutils.Vector(blender_to_gl_dir(fwd_blend))
        cam_data = cam_obj.data
        is_ortho = cam_data.type == "ORTHO"
        half_h = float(cam_data.ortho_scale) * 0.5 if is_ortho else 9.35
        fov_y_rad = float(cam_data.angle_y)
    else:
        cam_pos = mathutils.Vector((7.35889, 5.62831, 5.24579))
        fwd = mathutils.Vector((-1.0, 0.0, 0.0))
        is_ortho = True
        half_h = 9.35
        fov_y_rad = math.radians(61.045)

    world_up = mathutils.Vector((0.0, 1.0, 0.0))
    right = fwd.cross(world_up).normalized()
    cam_up = right.cross(fwd).normalized()
    tan_half = math.tan(fov_y_rad * 0.5)

    def project_pt(v_blend):
        p_gl = mathutils.Vector(blender_to_gl_vec(v_blend))
        d = p_gl - cam_pos
        dx = d.dot(right)
        dy = d.dot(cam_up)
        if is_ortho:
            ndc_x = dx / half_h
            ndc_y = dy / half_h
        else:
            depth = max(0.05, d.dot(fwd))
            ndc_x = dx / (depth * tan_half)
            ndc_y = dy / (depth * tan_half)
        px = (ndc_x * 0.5 + 0.5) * arena_size
        py = (1.0 - (ndc_y * 0.5 + 0.5)) * arena_size
        return (px, py)

    return project_pt


def _convex_hull_2d(points):
    """Computes the 2D convex hull via Andrew's monotone chain."""
    pts = sorted({(round(p[0], 4), round(p[1], 4)) for p in points})
    if len(pts) <= 2:
        return pts

    def cross(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])

    lower = []
    for p in pts:
        while len(lower) >= 2 and cross(lower[-2], lower[-1], p) <= 0.0:
            lower.pop()
        lower.append(p)
    upper = []
    for p in reversed(pts):
        while len(upper) >= 2 and cross(upper[-2], upper[-1], p) <= 0.0:
            upper.pop()
        upper.append(p)
    return lower[:-1] + upper[:-1]


def _compute_min_area_obb_2d(points):
    """Finds tightest oriented 2D rectangle (cx, cy, w, h, rot_rad, aabb) around projected points."""
    if not points:
        return None
    xs = [p[0] for p in points]
    ys = [p[1] for p in points]
    aabb = [min(xs), min(ys), max(xs), max(ys)]

    hull = _convex_hull_2d(points)
    if len(hull) < 3:
        w = max(8.0, aabb[2] - aabb[0])
        h = max(8.0, aabb[3] - aabb[1])
        return {
            "center_px": [round((aabb[0] + aabb[2]) * 0.5, 2), round((aabb[1] + aabb[3]) * 0.5, 2)],
            "size_px": [round(w, 2), round(h, 2)],
            "rotation_rad": 0.0,
            "aabb_px": [round(v, 2) for v in aabb],
        }

    best_area = float("inf")
    best = None
    n = len(hull)
    for i in range(n):
        p0 = hull[i]
        p1 = hull[(i + 1) % n]
        ex = p1[0] - p0[0]
        ey = p1[1] - p0[1]
        elen = math.hypot(ex, ey)
        if elen < 1e-6:
            continue
        ux, uy = ex / elen, ey / elen
        vx, vy = -uy, ux

        min_u = min(p[0] * ux + p[1] * uy for p in hull)
        max_u = max(p[0] * ux + p[1] * uy for p in hull)
        min_v = min(p[0] * vx + p[1] * vy for p in hull)
        max_v = max(p[0] * vx + p[1] * vy for p in hull)
        w = max_u - min_u
        h = max_v - min_v
        area = w * h
        if area < best_area:
            best_area = area
            best = (ux, uy, vx, vy, min_u, max_u, min_v, max_v, w, h)

    ux, uy, vx, vy, min_u, max_u, min_v, max_v, w, h = best
    cu = 0.5 * (min_u + max_u)
    cv = 0.5 * (min_v + max_v)
    cx = cu * ux + cv * vx
    cy = cu * uy + cv * vy
    angle = math.atan2(uy, ux)

    # Fold rotation into [-pi/4, pi/4] by swapping width/height in 90-degree increments.
    while angle > math.pi * 0.25:
        angle -= math.pi * 0.5
        w, h = h, w
    while angle < -math.pi * 0.25:
        angle += math.pi * 0.5
        w, h = h, w
    if abs(angle) < 0.004:
        angle = 0.0

    return {
        "center_px": [round(cx, 2), round(cy, 2)],
        "size_px": [round(max(8.0, w), 2), round(max(8.0, h), 2)],
        "rotation_rad": round(angle, 5),
        "aabb_px": [round(v, 2) for v in aabb],
    }


def _slugify_level_id(name):
    out = []
    for ch in name.strip().lower():
        if ch.isalnum():
            out.append(ch)
        elif not out or out[-1] != "_":
            out.append("_")
    return "".join(out).strip("_") or "level"


def extract_levels(arena_size=1080.0):
    """Collects LEVELS sub-collections, object lists, and projected 2D prop colliders."""
    levels_root = bpy.data.collections.get("LEVELS")
    if levels_root is None:
        return {
            "schema_version": 1,
            "arena_size": [int(arena_size), int(arena_size)],
            "all_level_objects": [],
            "excluded_objects": [],
            "levels": [],
        }, []

    project_pt = _build_screen_projector(arena_size)
    depsgraph = bpy.context.evaluated_depsgraph_get()

    excluded_objects = []
    props_col = bpy.data.collections.get("props")
    if props_col is not None:
        for obj in iter_collection_objects_recursive(props_col):
            if obj.type == "MESH" and not is_object_in_collection_tree(obj, levels_root):
                excluded_objects.append(obj.name.replace(" ", "_"))

    all_level_mesh_objs = []
    all_level_obj_names = []
    seen_obj_names = set()
    levels = []

    child_cols = sorted(levels_root.children, key=lambda c: c.name)
    for col in child_cols:
        if col.hide_render:
            continue
        lvl_obj_names = []
        colliders = []
        for obj in iter_collection_objects_recursive(col):
            if obj.type != "MESH" or obj.hide_render:
                continue
            obj_gl_name = obj.name.replace(" ", "_")
            lvl_obj_names.append(obj_gl_name)
            if obj_gl_name not in seen_obj_names:
                seen_obj_names.add(obj_gl_name)
                all_level_obj_names.append(obj_gl_name)
                all_level_mesh_objs.append(obj)

            eval_obj = obj.evaluated_get(depsgraph)
            mesh_data = eval_obj.to_mesh()
            try:
                world_mat = eval_obj.matrix_world
                pts_2d = [project_pt(world_mat @ v.co) for v in mesh_data.vertices]
            finally:
                eval_obj.to_mesh_clear()

            obb = _compute_min_area_obb_2d(pts_2d)
            if obb is None:
                continue
            aabb = obb["aabb_px"]
            if aabb[2] < -120.0 or aabb[0] > arena_size + 120.0 or aabb[3] < -120.0 or aabb[1] > arena_size + 120.0:
                continue
            colliders.append({
                "object": obj_gl_name,
                "center_px": obb["center_px"],
                "size_px": obb["size_px"],
                "rotation_rad": obb["rotation_rad"],
                "aabb_px": aabb,
            })

        levels.append({
            "id": _slugify_level_id(col.name),
            "name": col.name,
            "objects": lvl_obj_names,
            "colliders": colliders,
        })

    payload = {
        "schema_version": 1,
        "arena_size": [int(arena_size), int(arena_size)],
        "all_level_objects": all_level_obj_names,
        "excluded_objects": sorted(set(excluded_objects)),
        "levels": levels,
    }
    return payload, all_level_mesh_objs


def main():
    args = parse_args(sys.argv)
    out_dir = os.path.abspath(args.out_dir)
    os.makedirs(out_dir, exist_ok=True)

    levels_payload, level_mesh_objs = extract_levels(1080.0)
    tex_count = export_textures(out_dir)
    mesh_count, obj_path = export_geometry(out_dir, level_mesh_objs)

    lights_payload = {
        "schema_version": 1,
        "coordinate_space": "opengl_y_up",
        "world": extract_world_ambient(),
        "camera": extract_camera(),
        "lights": extract_lights(),
    }
    lights_path = os.path.join(out_dir, "subway_lights.json")
    with open(lights_path, "w", encoding="utf-8") as f:
        json.dump(lights_payload, f, indent=2)
        f.write("\n")

    rig_payload = extract_rig_and_actions()
    rig_path = os.path.join(out_dir, "subway_rig.json")
    with open(rig_path, "w", encoding="utf-8") as f:
        json.dump(rig_payload, f, indent=2)
        f.write("\n")

    levels_path = os.path.join(out_dir, "subway_levels.json")
    with open(levels_path, "w", encoding="utf-8") as f:
        json.dump(levels_payload, f, indent=2)
        f.write("\n")

    print(
        f"[export_subway_stage] Exported {mesh_count} meshes -> {obj_path}, "
        f"{tex_count} textures, {len(lights_payload['lights'])} lights -> {lights_path}, "
        f"{len(rig_payload['bones'])} bones / {len(rig_payload['clips'])} clips -> {rig_path}, "
        f"{len(levels_payload['levels'])} levels ({len(levels_payload['all_level_objects'])} props) -> {levels_path}"
    )


if __name__ == "__main__":
    main()
