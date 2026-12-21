import bpy
import math
import random
from mathutils import Vector

# BrightOS Galaxy: a restrained, physically lit spiral galaxy.
# Everything is generated locally in Blender; no external textures or downloads.

random.seed(6595)
bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.delete(use_global=False)

scene = bpy.context.scene
scene.render.engine = 'CYCLES'
scene.cycles.samples = 32
scene.cycles.use_denoising = True
scene.render.resolution_x = 1920
scene.render.resolution_y = 1080
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = 'PNG'
scene.render.image_settings.color_mode = 'RGB'
scene.render.image_settings.color_depth = '8'
scene.render.filepath = '//assets/branding/brightos-wallpaper-3d.png'
scene.render.film_transparent = False
scene.view_settings.view_transform = 'AgX'

def emission(name, color, strength):
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    nodes = material.node_tree.nodes
    nodes.clear()
    out = nodes.new('ShaderNodeOutputMaterial')
    shader = nodes.new('ShaderNodeEmission')
    shader.inputs['Color'].default_value = (*color, 1.0)
    shader.inputs['Strength'].default_value = strength
    material.node_tree.links.new(shader.outputs[0], out.inputs['Surface'])
    return material

star_mats = [
    emission('Ice blue stars', (0.38, 0.67, 1.0), 2.2),
    emission('Violet stars', (0.52, 0.32, 1.0), 2.0),
    emission('Warm core stars', (1.0, 0.72, 0.42), 2.8),
    emission('White stars', (0.82, 0.91, 1.0), 2.5),
    emission('Distant blue stars', (0.18, 0.35, 0.72), 1.5),
]
arm_mats = [
    emission('Nebula cyan', (0.035, 0.22, 0.62), 1.25),
    emission('Nebula violet', (0.20, 0.055, 0.55), 1.4),
    emission('Nebula magenta', (0.42, 0.045, 0.30), 1.1),
    emission('Nebula pale blue', (0.16, 0.42, 0.82), 1.2),
]
core_mat = emission('Bright galactic nucleus', (1.0, 0.78, 0.52), 4.0)

# Dark, blue-black space with a very subtle blue ambience.
world = bpy.data.worlds.new('Deep space') if not bpy.data.worlds else bpy.data.worlds[0]
scene.world = world
world.use_nodes = True
world.node_tree.nodes['Background'].inputs['Color'].default_value = (0.003, 0.006, 0.022, 1)
world.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.22

# Build thousands of tiny octahedral stars into a few meshes. This is far
# lighter than creating a separate Blender object for every star.
def add_octa(verts, faces, x, y, z, radius):
    base = len(verts)
    verts.extend([
        (x + radius, y, z), (x - radius, y, z),
        (x, y + radius, z), (x, y - radius, z),
        (x, y, z + radius * 0.72), (x, y, z - radius * 0.72),
    ])
    faces.extend([
        (base, base + 2, base + 4), (base + 2, base + 1, base + 4),
        (base + 1, base + 3, base + 4), (base + 3, base, base + 4),
        (base + 2, base, base + 5), (base + 1, base + 2, base + 5),
        (base + 3, base + 1, base + 5), (base, base + 3, base + 5),
    ])

def make_star_mesh(name, groups):
    mesh = bpy.data.meshes.new(name + ' mesh')
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    for mat in star_mats:
        mesh.materials.append(mat)
    verts, faces, face_mats = [], [], []
    for mat_index, points in enumerate(groups):
        for x, y, z, radius in points:
            before = len(faces)
            add_octa(verts, faces, x, y, z, radius)
            face_mats.extend([mat_index] * (len(faces) - before))
    mesh.from_pydata(verts, [], faces)
    mesh.update()
    for poly, mat_index in zip(mesh.polygons, face_mats):
        poly.material_index = mat_index
    return obj

galaxy_groups = [[] for _ in star_mats]
# Four logarithmic spiral arms, with a dense central bulge and scattered halo.
for i in range(11500):
    arm = random.randrange(4)
    radius = min(9.0, random.gammavariate(2.1, 1.75))
    angle = arm * (math.tau / 4.0) + radius * 0.78
    angle += random.gauss(0.0, 0.12 + radius * 0.012)
    radius += random.gauss(0.0, 0.16 + radius * 0.025)
    x = 2.1 + math.cos(angle) * radius
    y = math.sin(angle) * radius * 0.72
    z = random.gauss(0.0, 0.12 + radius * 0.018)
    size = random.uniform(0.009, 0.026) * (1.0 + 0.5 * (1.0 - radius / 9.0))
    if radius < 2.0:
        material = 2 if random.random() < 0.62 else 3
    else:
        material = random.choices([0, 1, 3, 4], [34, 25, 22, 19])[0]
    galaxy_groups[material].append((x, y, z, size))

# A faint halo around the spiral, kept sparse so desktop icons remain readable.
for i in range(1900):
    angle = random.uniform(0.0, math.tau)
    radius = random.uniform(7.5, 12.5)
    x = 2.1 + math.cos(angle) * radius
    y = math.sin(angle) * radius * 0.62
    z = random.gauss(0.0, 0.22)
    galaxy_groups[4].append((x, y, z, random.uniform(0.006, 0.014)))
make_star_mesh('Spiral galaxy star field', galaxy_groups)

# Thin, softly glowing spiral filaments suggest the dust lanes in the arms.
for arm in range(4):
    for strand in range(3):
        curve = bpy.data.curves.new('Spiral dust filament', 'CURVE')
        curve.dimensions = '3D'
        curve.resolution_u = 2
        curve.bevel_depth = (0.035, 0.060, 0.085)[strand]
        curve.bevel_resolution = 3
        spline = curve.splines.new('POLY')
        count = 180
        spline.points.add(count - 1)
        for i in range(count):
            t = i / (count - 1)
            radius = 1.0 + t * 8.0
            angle = arm * (math.tau / 4.0) + radius * 0.78
            angle += (strand - 1) * 0.075 + math.sin(t * 31.0 + arm) * 0.025
            x = 2.1 + math.cos(angle) * radius
            y = math.sin(angle) * radius * 0.72
            z = -0.10 + strand * 0.07 + math.sin(t * 17.0) * 0.035
            spline.points[i].co = (x, y, z, 1.0)
        obj = bpy.data.objects.new('Spiral nebula filament', curve)
        bpy.context.collection.objects.link(obj)
        obj.data.materials.append(arm_mats[(arm + strand) % len(arm_mats)])

# The nucleus is a flattened glowing sphere with a small, brighter central core.
bpy.ops.mesh.primitive_uv_sphere_add(segments=64, ring_count=32, radius=1.0,
                                     location=(2.1, 0.0, 0.0))
nucleus = bpy.context.object
nucleus.name = 'Galactic nucleus'
nucleus.scale = (1.45, 1.05, 0.24)
nucleus.data.materials.append(core_mat)
bpy.ops.object.shade_smooth()

# Background star field behind the galaxy.
background_groups = [[] for _ in star_mats]
for i in range(2600):
    x = random.uniform(-17.0, 17.0)
    y = random.uniform(-10.0, 10.0)
    z = -1.8 - random.uniform(0.0, 1.0)
    material = random.choices([0, 1, 3, 4], [18, 12, 24, 46])[0]
    background_groups[material].append((x, y, z, random.uniform(0.004, 0.014)))
make_star_mesh('Deep space star field', background_groups)

# A few larger, very faint stars add depth without turning the wallpaper into glitter.
for x, y, z, size in [(-7.5, 3.4, -1.0, 0.055), (10.8, 5.0, -1.2, 0.045),
                      (-11.0, -4.2, -1.1, 0.05), (7.8, -6.0, -1.0, 0.04)]:
    bpy.ops.mesh.primitive_uv_sphere_add(segments=12, ring_count=8, radius=size,
                                         location=(x, y, z))
    obj = bpy.context.object
    obj.name = 'Distant bright star'
    obj.data.materials.append(star_mats[3])

# Lighting gives the galaxy volume while keeping the outer space nearly black.
bpy.ops.object.light_add(type='AREA', location=(2.1, 0.0, 8.0))
key = bpy.context.object
key.name = 'Cool galactic fill'
key.data.energy = 700
key.data.color = (0.30, 0.48, 1.0)
key.data.shape = 'DISK'
key.data.size = 9.0

# Camera: a shallow angle reveals the thickness of the spiral disk.
bpy.ops.object.camera_add(location=(0.0, -15.5, 17.0))
camera = bpy.context.object
camera.name = 'BrightOS galaxy camera'
target = Vector((1.0, 0.0, 0.0))
direction = target - camera.location
camera.rotation_euler = direction.to_track_quat('-Z', 'Y').to_euler()
camera.data.type = 'ORTHO'
camera.data.ortho_scale = 24.5
scene.camera = camera
camera.data.lens = 48

# Subtle glow around the brightest stars and nucleus.
scene.use_nodes = True
nodes = scene.node_tree.nodes
nodes.clear()
render_layers = nodes.new('CompositorNodeRLayers')
glare = nodes.new('CompositorNodeGlare')
glare.glare_type = 'FOG_GLOW'
glare.quality = 'HIGH'
glare.threshold = 1.8
glare.size = 7
composite = nodes.new('CompositorNodeComposite')
scene.node_tree.links.new(render_layers.outputs['Image'], glare.inputs['Image'])
scene.node_tree.links.new(glare.outputs['Image'], composite.inputs['Image'])

scene.render.image_settings.file_format = 'PNG'
scene.render.filepath = '//assets/branding/brightos-wallpaper-3d.png'
scene.render.resolution_x = 1920
scene.render.resolution_y = 1080
scene.render.resolution_percentage = 100
scene.render.film_transparent = False
scene.render.image_settings.color_mode = 'RGB'
scene.render.image_settings.color_depth = '8'
scene.render.resolution_percentage = 100
scene.world.color = (0.003, 0.006, 0.022)

# Save both the editable 3D scene and its rendered wallpaper.
bpy.ops.wm.save_as_mainfile(filepath='//assets/branding/brightos-wallpaper-scene.blend')
bpy.ops.render.render(write_still=True)
