import bpy
import math
from mathutils import noise, Vector

# BrightOS: restrained, physically based dawn landscape.
# No external assets or network downloads are required.

bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.delete(use_global=False)

scene = bpy.context.scene
scene.render.engine = 'CYCLES'
scene.cycles.samples = 48
scene.cycles.use_denoising = True
scene.render.resolution_x = 1920
scene.render.resolution_y = 1080
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = 'PNG'
scene.render.image_settings.color_mode = 'RGBA'
scene.render.filepath = '//assets/branding/brightos-wallpaper-3d.png'
scene.render.film_transparent = False
scene.view_settings.view_transform = 'AgX'
scene.world.color = (0.055, 0.075, 0.11)

def principled(name, color, roughness=0.7, metallic=0.0):
    mat = bpy.data.materials.new(name)
    mat.diffuse_color = (*color, 1)
    mat.use_nodes = True
    bs = mat.node_tree.nodes.get('Principled BSDF')
    bs.inputs['Base Color'].default_value = (*color, 1)
    bs.inputs['Roughness'].default_value = roughness
    bs.inputs['Metallic'].default_value = metallic
    return mat

rock = principled('Weathered slate', (0.105, 0.14, 0.17), 0.92)
far_rock = principled('Distant blue stone', (0.19, 0.25, 0.29), 0.95)
shore = principled('Dark shoreline', (0.035, 0.065, 0.075), 0.88)
water = principled('Still alpine water', (0.025, 0.075, 0.105), 0.22, 0.28)
mark_mat = principled('Soft silver lettering', (0.62, 0.75, 0.82), 0.48, 0.35)

# Fine, restrained surface variation on the water.
water_bs = water.node_tree.nodes.get('Principled BSDF')
water_bs.inputs['IOR'].default_value = 1.333
water_bs.inputs['Coat Weight'].default_value = 0.24
water_bs.inputs['Coat Roughness'].default_value = 0.18
nt = water.node_tree
tex = nt.nodes.new('ShaderNodeTexNoise')
tex.inputs['Scale'].default_value = 3.5
tex.inputs['Detail'].default_value = 3.0
bump = nt.nodes.new('ShaderNodeBump')
bump.inputs['Strength'].default_value = 0.11
bump.inputs['Distance'].default_value = 0.075
nt.links.new(tex.outputs['Fac'], bump.inputs['Height'])
nt.links.new(bump.outputs['Normal'], water_bs.inputs['Normal'])

def ridge(name, y0, y1, base, peaks, material, nx=180, ny=32, roughness=0.22):
    verts, faces = [], []
    for j in range(ny + 1):
        y = y0 + (y1-y0)*j/ny
        for i in range(nx + 1):
            x = -24 + 48*i/nx
            z = base
            for px, height, width in peaks:
                z += height * math.exp(-((x-px)/width)**2)
            n = noise.fractal(Vector((x*0.19, y*0.16, 1.7)), 1.0, 2.0, 3)
            z += n * roughness
            # Fade small terrain detail into the far distance.
            z += 0.12 * math.sin(x*0.7 + y*0.3)
            verts.append((x, y, z))
    for j in range(ny):
        for i in range(nx):
            a = j*(nx+1)+i
            faces.append((a, a+1, a+nx+2, a+nx+1))
    mesh = bpy.data.meshes.new(name+' mesh')
    mesh.from_pydata(verts, [], faces)
    mesh.materials.append(material)
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    for p in mesh.polygons:
        p.use_smooth = True
    solid = obj.modifiers.new('Rock mass', 'SOLIDIFY')
    solid.thickness = 2.0
    bevel = obj.modifiers.new('Soft eroded edges', 'BEVEL')
    bevel.width = 0.12
    bevel.segments = 2
    return obj

# Layered, naturally irregular mountain ridges.
ridge('Far mountain range', 12, 22, 1.4,
      [(-17,4.0,5.5),(-9,6.5,4.4),(-1,4.5,5.5),(8,7.0,5.0),(17,4.2,5.5)],
      far_rock, roughness=0.38)
ridge('Near mountain range', 7, 16, 1.0,
      [(-19,3.0,5.0),(-12,5.5,4.2),(-4,3.0,4.8),(5,4.7,4.2),(14,3.6,5.0),(21,4.5,4.5)],
      rock, roughness=0.48)

# A broad, quiet lake fills the foreground.
bpy.ops.mesh.primitive_plane_add(size=200, location=(0, 0, 0.05))
lake = bpy.context.object
lake.name = 'Alpine lake'
lake.data.materials.append(water)

# Low rocky shore edges, kept below the horizon.
for x, y, scale in [(-15,-2,(8,5,0.65)),(15,-1,(7,4,0.55)),(-20,5,(5,4,0.8)),(20,6,(6,4,0.7))]:
    bpy.ops.mesh.primitive_uv_sphere_add(segments=24, ring_count=12, location=(x,y,0.15))
    obj=bpy.context.object
    obj.name='Rounded shoreline rock'
    obj.scale=scale
    obj.data.materials.append(shore)
    bpy.ops.object.shade_smooth()

# Sky and soft dawn lighting.
world = bpy.data.worlds.new('Blue hour sky') if not bpy.data.worlds else bpy.data.worlds[0]
scene.world = world
world.use_nodes = True
bg = world.node_tree.nodes.get('Background')
bg.inputs['Color'].default_value = (0.12, 0.19, 0.28, 1)
bg.inputs['Strength'].default_value = 0.38

bpy.ops.object.light_add(type='SUN', location=(0,-8,12))
sun = bpy.context.object
sun.name='Early morning sun'
sun.rotation_euler=(math.radians(24),math.radians(-18),math.radians(-28))
sun.data.energy=1.4
sun.data.angle=math.radians(12)

bpy.ops.object.light_add(type='AREA', location=(-8,-5,10))
fill=bpy.context.object
fill.name='Cool sky fill'
fill.data.energy=850
fill.data.shape='DISK'
fill.data.size=12
fill.rotation_euler=(math.radians(25),0,math.radians(-22))

# Camera: wide, calm composition with uncluttered space on the left.
bpy.ops.object.camera_add(location=(0,-25,8.2))
camera=bpy.context.object
camera.name='BrightOS wallpaper camera'
target=Vector((0,7,3.0))
camera.rotation_euler=(target-camera.location).to_track_quat('-Z','Y').to_euler()
camera.data.lens=42
scene.camera=camera

# Very subtle title, treated like a quiet desktop signature.
bpy.ops.object.text_add(location=(-8.4,-2.0,0.22), rotation=(math.radians(90),0,0))
title=bpy.context.object
title.name='BrightOS signature'
title.data.body='BrightOS'
title.data.size=0.72
title.data.extrude=0.002
title.data.bevel_depth=0.001
title.data.materials.append(mark_mat)

# A little atmospheric depth without fantasy glow.
scene.use_nodes=True
nodes=scene.node_tree.nodes
links=scene.node_tree.links
nodes.clear()
rl=nodes.new('CompositorNodeRLayers')
gl=nodes.new('CompositorNodeGlare')
gl.glare_type='FOG_GLOW'
gl.threshold=2.2
gl.quality='HIGH'
gl.mix=-0.96
out=nodes.new('CompositorNodeComposite')
links.new(rl.outputs['Image'],gl.inputs['Image'])
links.new(gl.outputs['Image'],out.inputs['Image'])

scene.render.image_settings.color_mode='RGB'
scene.render.filepath='assets/branding/brightos-wallpaper-3d.png'
scene.render.resolution_percentage=100
scene.render.resolution_x=1920
scene.render.resolution_y=1080
bpy.ops.wm.save_as_mainfile(filepath='assets/branding/brightos-wallpaper-scene.blend')
bpy.ops.render.render(write_still=True)
