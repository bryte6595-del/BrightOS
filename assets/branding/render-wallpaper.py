import bpy
import math
import os
from mathutils import Vector

# BrightOS signature artwork: a restrained, photoreal studio sculpture.
# No stock images, external assets, text, or landscape elements are used.
ROOT = os.path.dirname(os.path.abspath(__file__))
OUT_PNG = os.path.join(ROOT, "brightos-wallpaper-3d.png")
OUT_BLEND = os.path.join(ROOT, "brightos-wallpaper-scene.blend")

bpy.ops.object.select_all(action="SELECT")
bpy.ops.object.delete(use_global=False)
for datablocks in (bpy.data.materials, bpy.data.curves, bpy.data.meshes, bpy.data.cameras, bpy.data.lights):
    for block in list(datablocks):
        if block.users == 0:
            datablocks.remove(block)

scene = bpy.context.scene
scene.render.engine = "CYCLES"
scene.cycles.samples = 112
scene.cycles.use_denoising = True
scene.cycles.max_bounces = 10
scene.cycles.transmission_bounces = 8
scene.render.resolution_x = 2560
scene.render.resolution_y = 1440
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = "PNG"
scene.render.image_settings.color_mode = "RGB"
scene.render.image_settings.color_depth = "8"
scene.render.image_settings.compression = 10
scene.render.filepath = OUT_PNG
scene.render.film_transparent = False
scene.view_settings.view_transform = "AgX"
scene.view_settings.look = "AgX - Medium High Contrast"
scene.render.image_settings.color_mode = "RGB"

def principled(name, color, metallic=0.0, roughness=0.35, **kwargs):
    mat = bpy.data.materials.new(name)
    mat.diffuse_color = (*color, 1.0)
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = (*color, 1.0)
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = roughness
    for key, value in kwargs.items():
        if key in bsdf.inputs:
            bsdf.inputs[key].default_value = value
    return mat

chrome = principled("Satin platinum | fine brushed finish", (0.52, 0.60, 0.69), 0.92, 0.22)
titanium = principled("Midnight titanium", (0.025, 0.045, 0.072), 0.88, 0.26)
blue_metal = principled("Cool anodised titanium", (0.075, 0.17, 0.25), 0.84, 0.24)
backdrop = principled("Graphite studio", (0.008, 0.012, 0.020), 0.18, 0.48)

# Subtle microscopic variation stops the metal looking like flat plastic.
for mat, scale, strength in ((chrome, 185.0, 0.075), (titanium, 240.0, 0.045), (blue_metal, 210.0, 0.04)):
    nodes = mat.node_tree.nodes
    links = mat.node_tree.links
    bsdf = nodes.get("Principled BSDF")
    noise = nodes.new("ShaderNodeTexNoise")
    noise.inputs["Scale"].default_value = scale
    noise.inputs["Detail"].default_value = 2.0
    noise.inputs["Roughness"].default_value = 0.72
    bump = nodes.new("ShaderNodeBump")
    bump.inputs["Strength"].default_value = strength
    bump.inputs["Distance"].default_value = 0.012
    links.new(noise.outputs["Fac"], bump.inputs["Height"])
    links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])

def emission(name, color, power):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    nodes = mat.node_tree.nodes
    nodes.clear()
    out = nodes.new("ShaderNodeOutputMaterial")
    em = nodes.new("ShaderNodeEmission")
    em.inputs["Color"].default_value = (*color, 1.0)
    em.inputs["Strength"].default_value = power
    mat.node_tree.links.new(em.outputs["Emission"], out.inputs["Surface"])
    return mat

warm_core = emission("Soft warm-white inner light", (1.0, 0.78, 0.52), 1.8)
blue_core = emission("Subtle arctic inner light", (0.18, 0.55, 1.0), 0.55)

# World and a large matte cyclorama-like studio surface.
world = bpy.data.worlds.new("Near-black studio world") if not bpy.data.worlds else bpy.data.worlds[0]
scene.world = world
world.use_nodes = True
world.node_tree.nodes["Background"].inputs["Color"].default_value = (0.009, 0.014, 0.024, 1.0)
world.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.28

bpy.ops.mesh.primitive_plane_add(size=200, location=(0, 0, -2.45))
floor = bpy.context.object
floor.name = "Seamless dark studio floor"
floor.data.materials.append(backdrop)

# Hero object sits to the right, preserving a calm icon-safe area on the left.
CX, CY, CZ = 3.25, 0.0, 0.10

def make_orbit(name, rx, ry, zbase, phase, material, width, wobble=0.18, tilt=0.0):
    curve = bpy.data.curves.new(name, "CURVE")
    curve.dimensions = "3D"
    curve.resolution_u = 24
    curve.bevel_depth = width
    curve.bevel_resolution = 6
    curve.resolution_u = 24
    spline = curve.splines.new("POLY")
    count = 320
    spline.points.add(count - 1)
    for i in range(count):
        t = math.tau * i / count
        # A slightly changing height gives each loop a crafted, interwoven path.
        x = CX + rx * math.cos(t + phase)
        y = CY + ry * math.sin(t + phase) * math.cos(tilt) + zbase * 0.0
        z = CZ + zbase + wobble * math.sin(2.0 * t + phase) + tilt * math.sin(t + phase)
        spline.points[i].co = (x, y, z, 1.0)
    spline.use_cyclic_u = True
    obj = bpy.data.objects.new(name, curve)
    bpy.context.collection.objects.link(obj)
    obj.data.materials.append(material)
    return obj

# Three interlaced precision-machined loops, with different profiles and finishes.
make_orbit("Outer platinum loop", 2.05, 1.12, 0.00, 0.10, chrome, 0.105, 0.30, 0.34)
make_orbit("Dark titanium crossing loop", 1.78, 1.34, 0.10, 1.55, titanium, 0.145, 0.38, -0.42)
make_orbit("Blue titanium inner loop", 1.48, 0.93, -0.12, 2.65, blue_metal, 0.075, 0.24, 0.52)

# Fine inlaid highlight line follows one loop, like a precision-machined edge.
make_orbit("Hairline platinum inlay", 2.05, 1.12, 0.13, 0.10, chrome, 0.018, 0.30, 0.34)

# Clear optical-glass centre with a quiet luminous heart.
glass = bpy.data.materials.new("Optical crystal glass")
glass.use_nodes = True
g = glass.node_tree.nodes.get("Principled BSDF")
g.inputs["Base Color"].default_value = (0.48, 0.68, 0.82, 1.0)
g.inputs["Metallic"].default_value = 0.0
g.inputs["Roughness"].default_value = 0.075
(g.inputs.get("Transmission Weight") or g.inputs.get("Transmission")).default_value = 1.0
g.inputs["IOR"].default_value = 1.46
(g.inputs.get("Coat Weight") or g.inputs.get("Clearcoat")).default_value = 0.32
(g.inputs.get("Coat Roughness") or g.inputs.get("Clearcoat Roughness")).default_value = 0.08

bpy.ops.mesh.primitive_uv_sphere_add(segments=96, ring_count=64, radius=0.57, location=(CX, CY, CZ))
crystal = bpy.context.object
crystal.name = "Optical glass heart"
crystal.data.materials.append(glass)
for p in crystal.data.polygons:
    p.use_smooth = True

bpy.ops.mesh.primitive_uv_sphere_add(segments=48, ring_count=32, radius=0.20, location=(CX, CY - 0.05, CZ))
inner = bpy.context.object
inner.name = "BrightOS light core"
inner.data.materials.append(warm_core)
for p in inner.data.polygons:
    p.use_smooth = True

# Small restrained blue glint, mostly visible through the glass.
bpy.ops.mesh.primitive_uv_sphere_add(segments=32, ring_count=24, radius=0.075, location=(CX - 0.24, CY - 0.24, CZ + 0.19))
glint = bpy.context.object
glint.name = "Cool glass glint"
glint.data.materials.append(blue_core)
for p in glint.data.polygons:
    p.use_smooth = True

# Studio softboxes: broad reflected strips are what make the metal read as metal.
def area(name, loc, target, power, color, shape, size, size_y=None):
    bpy.ops.object.light_add(type="AREA", location=loc)
    light = bpy.context.object
    light.name = name
    light.data.energy = power
    light.data.color = color
    light.data.shape = shape
    light.data.size = size
    if size_y is not None and hasattr(light.data, "size_y"):
        light.data.size_y = size_y
    light.rotation_euler = (Vector(target) - light.location).to_track_quat("-Z", "Y").to_euler()
    return light

area("Large cool key softbox", (1.0, -6.0, 7.5), (CX, 0, 0), 1050, (0.72, 0.84, 1.0), "RECTANGLE", 5.0, 2.2)
area("Tall silver reflection strip", (7.5, -3.0, 3.0), (CX, 0, 0), 900, (0.92, 0.96, 1.0), "RECTANGLE", 1.3, 6.0)
area("Blue rim softbox", (4.0, 4.0, 5.0), (CX, 0, 0), 1350, (0.24, 0.48, 1.0), "RECTANGLE", 4.0, 2.0)
area("Warm low fill", (-1.0, -1.0, 1.0), (CX, 0, 0), 260, (1.0, 0.72, 0.48), "DISK", 3.0)

# Camera framing: object is right-weighted, with dark negative space for desktop icons.
bpy.ops.object.camera_add(location=(3.0, -15.8, 6.3))
camera = bpy.context.object
camera.name = "BrightOS wallpaper camera"
target = Vector((1.15, 0.0, -0.10))
camera.rotation_euler = (target - camera.location).to_track_quat("-Z", "Y").to_euler()
camera.data.type = "ORTHO"
camera.data.ortho_scale = 17.4
camera.data.lens = 58
scene.camera = camera
camera.data.dof.use_dof = False

# Restrained vignette, no typography, logos, starfields or decorative clutter.
scene.use_nodes = True
tree = scene.node_tree
tree.nodes.clear()
rl = tree.nodes.new("CompositorNodeRLayers")
comp = tree.nodes.new("CompositorNodeComposite")
tree.links.new(rl.outputs["Image"], comp.inputs["Image"])

# Pack and save the reproducible source scene, then render the full-resolution PNG.
bpy.ops.wm.save_as_mainfile(filepath=OUT_BLEND)
bpy.ops.render.render(write_still=True)
