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


def is_object_visible(obj):
    """Returns True when object is enabled in both Blender viewport and render."""
    if obj.hide_get() or obj.hide_viewport or obj.hide_render:
        return False
    for col in obj.users_collection:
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


def export_geometry(out_dir):
    """Selects visible mesh objects in REST pose and writes subway.obj + subway.mtl."""
    armatures = [o for o in bpy.data.objects if o.type == "ARMATURE"]
    saved_pose_positions = {}
    try:
        for arm in armatures:
            saved_pose_positions[arm.name] = arm.data.pose_position
            arm.data.pose_position = "REST"
        bpy.context.view_layer.update()

        bpy.ops.object.select_all(action="DESELECT")
        mesh_count = 0
        for obj in bpy.data.objects:
            if obj.type == "MESH" and is_object_visible(obj):
                obj.select_set(True)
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


def _assign_object_action_slot(anim_data, action):
    """Assigns action and compatible Blender 5 OBJECT slot if present."""
    anim_data.action = action
    slots = getattr(action, "slots", None)
    if slots and hasattr(anim_data, "action_slot"):
        for slot in slots:
            if getattr(slot, "target_id_type", "OBJECT") == "OBJECT":
                anim_data.action_slot = slot
                break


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
            saved_arm_state[arm.name] = (
                arm.data.pose_position,
                arm.animation_data.action if arm.animation_data else None,
                getattr(arm.animation_data, "action_slot", None) if arm.animation_data else None,
            )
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
            f0, f1 = action.frame_range
            start_frame = int(math.floor(f0))
            end_frame = int(math.ceil(f1))
            if end_frame < start_frame:
                continue

            tracks_by_key = {}
            for arm in armatures:
                if arm.animation_data is None:
                    arm.animation_data_create()
                _assign_object_action_slot(arm.animation_data, action)
                for bname in arm.data.bones.keys():
                    tracks_by_key[(arm.name, bname)] = []

            for frame in range(start_frame, end_frame + 1):
                scene.frame_set(frame)
                bpy.context.view_layer.update()
                for arm in armatures:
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

        return {
            "schema_version": 1,
            "coordinate_space": "opengl_y_up",
            "bones": bones,
            "bindings": bindings,
            "clips": clips,
        }
    finally:
        for arm in armatures:
            pose_pos, orig_act, orig_slot = saved_arm_state[arm.name]
            arm.data.pose_position = pose_pos
            if arm.animation_data is not None:
                arm.animation_data.action = orig_act
                if hasattr(arm.animation_data, "action_slot"):
                    arm.animation_data.action_slot = orig_slot
        scene.frame_set(saved_frame)
        bpy.context.view_layer.update()


def main():
    args = parse_args(sys.argv)
    out_dir = os.path.abspath(args.out_dir)
    os.makedirs(out_dir, exist_ok=True)

    tex_count = export_textures(out_dir)
    mesh_count, obj_path = export_geometry(out_dir)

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

    print(
        f"[export_subway_stage] Exported {mesh_count} meshes -> {obj_path}, "
        f"{tex_count} textures, {len(lights_payload['lights'])} lights -> {lights_path}, "
        f"{len(rig_payload['bones'])} bones / {len(rig_payload['clips'])} clips -> {rig_path}"
    )


if __name__ == "__main__":
    main()
