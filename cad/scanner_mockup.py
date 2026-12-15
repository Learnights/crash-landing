# Crash Landing - scanner layout mockup for Blender (4.x / 5.x)
#
# Run: Blender > Scripting tab > Open this file > Run Script (Alt+P).
# Re-running deletes and rebuilds the "CrashLanding" collection only.
#
# Builds every component as a coloured block at its real size, inside two
# grip concepts, side by side:
#   A  "VR grip"   - thumb joystick at the back of the top, screen in front of it
#                    tilted toward the eye, trigger under the index finger
#   B  "Tricorder" - screen on a sloped rear face, joystick on top, trigger in front
# Shells are translucent: use Material Preview (Z > Material Preview) or X-ray (Alt+Z).
#
# Units: 1 Blender unit = 1 mm. Axes: X right, Y forward (away from you), Z up.

import math

import bmesh
import bpy

# ------------------------------------------------------------ dimensions (mm)
LIPO = (8.0, 30.0, 42.3)          # thick, wide, long  (measured)
NAV_BOARD = (25.0, 31.0, 1.6)     # 5-way module PCB   (measured 25 x 31)
NAV_TOTAL_H = 6.7                 # board + switch height (measured)
OLED_PCB = (27.3, 27.8, 1.6)
OLED_GLASS = (26.7, 19.3, 1.4)
OLED_VIEW = (22.0, 11.0)
XIAO = (17.8, 21.0, 3.5)          # wide, long, thick (with parts)
ANTENNA = (45.0, 7.0, 0.3)
COIN_MOTOR = (5.0, 3.0)           # radius, thickness
TRIGGER_SW = (5.8, 12.8, 6.5)     # KW10-style lever microswitch
ROCKER = (8.5, 13.0, 12.0)        # cutout w, cutout h, depth behind panel
WALL = 2.0

HANDLE_SHELL = (28.0, 44.0, 64.0)  # width (X), depth (Y), height (Z)
HANDLE_TILT = 15.0                 # degrees, top leans forward

# ------------------------------------------------------------ helpers
ROOT_NAME = "CrashLanding"


def reset():
    old = bpy.data.collections.get(ROOT_NAME)
    if old:
        for ob in list(old.all_objects):
            bpy.data.objects.remove(ob, do_unlink=True)
        for c in list(old.children_recursive):
            bpy.data.collections.remove(c)
        bpy.data.collections.remove(old)
    root = bpy.data.collections.new(ROOT_NAME)
    bpy.context.scene.collection.children.link(root)
    return root


def collection(name, parent):
    c = bpy.data.collections.new(name)
    parent.children.link(c)
    return c


def material(name, rgba, metallic=0.0, rough=0.5):
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    m.diffuse_color = rgba
    m.use_nodes = True
    bsdf = m.node_tree.nodes.get("Principled BSDF")
    if bsdf:
        bsdf.inputs["Base Color"].default_value = rgba
        bsdf.inputs["Alpha"].default_value = rgba[3]
        bsdf.inputs["Metallic"].default_value = metallic
        bsdf.inputs["Roughness"].default_value = rough
    if rgba[3] < 1.0:
        for attr, val in (("surface_render_method", "BLENDED"), ("blend_method", "BLEND")):
            try:
                setattr(m, attr, val)
            except (AttributeError, TypeError):
                pass
        try:
            m.use_backface_culling = False
            m.show_transparent_back = True
        except AttributeError:
            pass
    return m


def _finish(name, bm, mat, coll, parent, loc, rot):
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(name, me)
    coll.objects.link(ob)
    ob.data.materials.append(mat)
    ob.parent = parent
    ob.location = loc
    ob.rotation_euler = [math.radians(a) for a in rot]
    return ob


def box(name, dims, loc, mat, coll, parent=None, rot=(0, 0, 0)):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts:
        v.co.x *= dims[0]
        v.co.y *= dims[1]
        v.co.z *= dims[2]
    return _finish(name, bm, mat, coll, parent, loc, rot)


def cyl(name, r, h, loc, mat, coll, parent=None, rot=(0, 0, 0), seg=32):
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, segments=seg, radius1=r, radius2=r, depth=h)
    return _finish(name, bm, mat, coll, parent, loc, rot)


def shell(name, dims, loc, mat, coll, parent=None, rot=(0, 0, 0), bevel=7.0):
    ob = box(name, dims, loc, mat, coll, parent, rot)
    mod = ob.modifiers.new("Round", "BEVEL")
    mod.width = bevel
    mod.segments = 6
    mod.limit_method = "ANGLE"
    ob.show_wire = True
    return ob


def frame(name, coll, parent=None, loc=(0, 0, 0), rot=(0, 0, 0)):
    e = bpy.data.objects.new(name, None)
    e.empty_display_size = 5
    coll.objects.link(e)
    e.parent = parent
    e.location = loc
    e.rotation_euler = [math.radians(a) for a in rot]
    return e


# ------------------------------------------------------------ materials
M = {}


def make_materials():
    M["shell"] = material("CL_Shell", (0.85, 0.85, 0.9, 0.22))
    M["lipo"] = material("CL_LiPo", (0.95, 0.75, 0.1, 1))
    M["pcb"] = material("CL_PCB_Black", (0.05, 0.05, 0.05, 1))
    M["xiao"] = material("CL_XIAO", (0.2, 0.2, 0.25, 1))
    M["oled_pcb"] = material("CL_OLED_PCB", (0.1, 0.3, 0.8, 1))
    M["glass"] = material("CL_Glass", (0.02, 0.02, 0.02, 1), rough=0.1)
    M["view"] = material("CL_ViewArea", (0.2, 0.8, 1.0, 1))
    M["cap"] = material("CL_RedCap", (0.85, 0.1, 0.08, 1))
    M["metal"] = material("CL_Metal", (0.7, 0.7, 0.72, 1), metallic=1.0, rough=0.3)
    M["antenna"] = material("CL_Antenna", (0.1, 0.1, 0.1, 1))
    M["motor"] = material("CL_Motor", (0.75, 0.75, 0.75, 1), metallic=1.0)
    M["switch"] = material("CL_Switch", (0.15, 0.15, 0.15, 1))
    M["usb"] = material("CL_USB", (0.8, 0.8, 0.8, 1), metallic=1.0)


# ------------------------------------------------------------ shared handle
def build_handle(prefix, coll, base):
    """Handle with battery, XIAO (USB-C at the butt), haptic and power rocker."""
    h = frame(f"{prefix}_HandleFrame", coll, base, rot=(-HANDLE_TILT, 0, 0))
    W, D, H = HANDLE_SHELL
    shell(f"{prefix}_HandleShell", (W, D, H), (0, -2, H / 2), M["shell"], coll, h, bevel=9)

    # LiPo: long axis up the handle, 30 mm front-to-back
    lx = -W / 2 + WALL + 1.0 + LIPO[0] / 2
    box(f"{prefix}_LiPo_1000mAh", LIPO, (lx, 0, 14 + LIPO[2] / 2), M["lipo"], coll, h)

    # XIAO beside the battery, USB-C facing down through the butt for charging
    xx = lx + LIPO[0] / 2 + 1.5 + XIAO[2] / 2
    box(f"{prefix}_XIAO_ESP32C3", (XIAO[2], XIAO[0], XIAO[1]),
        (xx, 0, WALL + 1 + XIAO[1] / 2), M["xiao"], coll, h)
    box(f"{prefix}_USB-C", (3.2, 9.0, 7.5), (xx, 0, WALL + 1 + 3.0), M["usb"], coll, h)

    # Haptic coin motor glued to the palm-side wall
    cyl(f"{prefix}_CoinMotor", COIN_MOTOR[0], COIN_MOTOR[1],
        (W / 2 - WALL - COIN_MOTOR[1] / 2, 0, 38), M["motor"], coll, h, rot=(0, 90, 0))

    # Rocker power switch on the back of the handle, near the bottom
    box(f"{prefix}_RockerSwitch", (ROCKER[0], ROCKER[2], ROCKER[1]),
        (0, -2 - D / 2 + ROCKER[2] / 2 + 0.5, 9.5), M["switch"], coll, h)

    # Handle top in world/base space (where the head sits)
    t = math.radians(HANDLE_TILT)
    return (0, H * math.sin(t), H * math.cos(t))


# ------------------------------------------------------------ concept A
def build_concept_a(root, x_off):
    coll = collection("A_VR_Grip", root)
    base = frame("A_Base", coll, loc=(x_off, 0, 0))
    top = build_handle("A", coll, base)

    HW, HL, HH = 40.0, 74.0, 24.0       # head width, length, height
    tilt = 18.0                          # top face tilts back toward the eye
    head = frame("A_HeadFrame", coll, base,
                 loc=(0, top[1] + 12, top[2] + HH / 2 - 4), rot=(tilt, 0, 0))
    shell("A_HeadShell", (HW, HL, HH), (0, 0, 0), M["shell"], coll, head, bevel=8)
    zt = HH / 2 - WALL                   # underside of the top wall

    # 5-way joystick at the back (thumb), stick through the top
    ny = -HL / 2 + WALL + NAV_BOARD[1] / 2 + 1
    box("A_NavBoard_25x31", NAV_BOARD, (0, ny, zt - NAV_TOTAL_H + NAV_BOARD[2] / 2 + 2),
        M["pcb"], coll, head)
    cyl("A_NavStick", 2.0, 8.0, (0, ny, zt + 1), M["metal"], coll, head)
    cyl("A_RedCap", 7.0, 4.0, (0, ny, zt + WALL + 4), M["cap"], coll, head)

    # OLED in front of the thumb, under a window in the top
    oy = HL / 2 - WALL - OLED_PCB[1] / 2 - 1
    box("A_OLED_PCB", OLED_PCB, (0, oy, zt - 3.5), M["oled_pcb"], coll, head)
    box("A_OLED_Glass", OLED_GLASS, (0, oy + 2.5, zt - 2.0), M["glass"], coll, head)
    box("A_OLED_ViewArea", (OLED_VIEW[0], OLED_VIEW[1], 0.2), (0, oy + 2.5, zt - 1.2),
        M["view"], coll, head)

    # Trigger under the front of the head (index finger)
    tz = -HH / 2
    box("A_TriggerSwitch", TRIGGER_SW, (0, HL / 2 - 16, tz + WALL + TRIGGER_SW[2] / 2),
        M["switch"], coll, head)
    box("A_TriggerBlade", (10, 7, 20), (0, HL / 2 - 15, tz - 9), M["cap"], coll, head, rot=(-12, 0, 0))

    # Flex antenna on the inside of the right head wall, away from the battery
    box("A_Antenna", (ANTENNA[2], ANTENNA[0], ANTENNA[1]),
        (HW / 2 - WALL - 0.3, 0, 2), M["antenna"], coll, head)


# ------------------------------------------------------------ concept B
def build_concept_b(root, x_off):
    coll = collection("B_Tricorder", root)
    base = frame("B_Base", coll, loc=(x_off, 0, 0))
    top = build_handle("B", coll, base)

    HW, HL, HH = 40.0, 62.0, 30.0
    head = frame("B_HeadFrame", coll, base, loc=(0, top[1] + 10, top[2] + HH / 2 - 4))
    shell("B_HeadShell", (HW, HL, HH), (0, 0, 0), M["shell"], coll, head, bevel=8)

    # Sloped rear face carrying the screen, tilted ~55 deg toward the eye
    slope = 55.0
    face = frame("B_ScreenFace", coll, head, loc=(0, -HL / 2 - 4, 4), rot=(slope, 0, 0))
    shell("B_ScreenBezel", (HW, 36, 10), (0, 0, -3), M["shell"], coll, face, bevel=4)
    box("B_OLED_PCB", OLED_PCB, (0, 0, -1.5), M["oled_pcb"], coll, face)
    box("B_OLED_Glass", OLED_GLASS, (0, 2.5, 0.0), M["glass"], coll, face)
    box("B_OLED_ViewArea", (OLED_VIEW[0], OLED_VIEW[1], 0.2), (0, 2.5, 0.8),
        M["view"], coll, face)

    # Joystick on top, toward the back (thumb)
    zt = HH / 2 - WALL
    ny = -6.0
    box("B_NavBoard_25x31", NAV_BOARD, (0, ny, zt - NAV_TOTAL_H + NAV_BOARD[2] / 2 + 2),
        M["pcb"], coll, head)
    cyl("B_NavStick", 2.0, 8.0, (0, ny, zt + 1), M["metal"], coll, head)
    cyl("B_RedCap", 7.0, 4.0, (0, ny, zt + WALL + 4), M["cap"], coll, head)

    # Trigger under the front
    tz = -HH / 2
    box("B_TriggerSwitch", TRIGGER_SW, (0, HL / 2 - 14, tz + WALL + TRIGGER_SW[2] / 2),
        M["switch"], coll, head)
    box("B_TriggerBlade", (10, 7, 20), (0, HL / 2 - 13, tz - 9), M["cap"], coll, head, rot=(-12, 0, 0))

    # Antenna along the front inside wall ("sensor nose")
    box("B_Antenna", (ANTENNA[0], ANTENNA[2], ANTENNA[1]),
        (0, HL / 2 - WALL - 0.3, 4), M["antenna"], coll, head)


# ------------------------------------------------------------ scale reference
def build_reference(root):
    coll = collection("Reference", root)
    box("Ruler_100mm", (100, 4, 1), (60, -60, 0.5), M["pcb"], coll)
    for i in range(11):
        box(f"Ruler_tick_{i * 10}", (0.6, 6, 1.2), (10 + i * 10, -60, 1.1), M["view"], coll)


# ------------------------------------------------------------ main
def main():
    sc = bpy.context.scene
    sc.unit_settings.system = "METRIC"
    sc.unit_settings.scale_length = 0.001
    sc.unit_settings.length_unit = "MILLIMETERS"

    root = reset()
    make_materials()
    build_concept_a(root, 0)
    build_concept_b(root, 120)
    build_reference(root)

    for win in bpy.context.window_manager.windows:
        for area in win.screen.areas:
            if area.type == "VIEW_3D":
                sp = area.spaces.active
                sp.clip_start = 0.1
                sp.clip_end = 5000
                sp.shading.type = "MATERIAL"
    print("Crash Landing scanner mockups built.")


main()
