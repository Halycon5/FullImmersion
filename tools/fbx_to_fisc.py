# Converts RP_City8's FBX parts into one .fisc for FullImmersion: triangles grouped by texture, Blender's Z-up
# turned to FullImmersion's Y-up, in metres (a Source unit is an inch; the FBX halves them).
#
#   blender -b --factory-startup -P tools/fbx_to_fisc.py -- <folder with City.fbx ...> <assets\city8\map>
#
# The FBXs and the .fisc stay out of git (assets/ is ignored).
import bpy, struct, json, os, sys

args = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
SRC = args[0] if len(args) > 0 else r'C:\Users\Halycon-5\Desktop\DSKTP\FBXs'
OUT = args[1] if len(args) > 1 else os.path.join(os.path.dirname(__file__), '..', 'assets', 'city8', 'map')
os.makedirs(OUT, exist_ok=True)
K = 0.0508
groups = {}  # texture name -> (vertices, indices)
for part in ['City', 'Exterior', 'Citadel1', 'Citadel2']:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=os.path.join(SRC, part + '.fbx'))
    for o in [x for x in bpy.data.objects if x.type == 'MESH']:
        M = o.matrix_world
        R = M.to_3x3().inverted().transposed()
        me = o.data
        me.calc_normals_split()
        me.calc_loop_triangles()
        uv = me.uv_layers.active.data if me.uv_layers.active else None
        tex_of = []
        for m in me.materials:
            t = ''
            if m and m.use_nodes:
                for n in m.node_tree.nodes:
                    if n.type == 'TEX_IMAGE' and n.image:
                        t = os.path.splitext(os.path.basename(n.image.filepath))[0].lower()
                        break
            tex_of.append(t or (m.name.lower() if m else 'none'))
        for tri in me.loop_triangles:
            t = tex_of[tri.material_index] if tri.material_index < len(tex_of) else 'none'
            g = groups.setdefault(t, ([], []))
            for li in tri.loops:
                l = me.loops[li]
                p = M @ me.vertices[l.vertex_index].co
                n = (R @ l.normal).normalized()
                u, v = (uv[li].uv[0], uv[li].uv[1]) if uv else (0.0, 0.0)
                g[1].append(len(g[0]))
                g[0].append((p.x * K, p.z * K, -p.y * K, n.x, n.z, -n.y, u, 1.0 - v))
verts, idx, batches = [], [], []
for t, (vs, ix) in sorted(groups.items()):
    base, first = len(verts), len(idx)
    verts.extend(vs)
    idx.extend(base + i for i in ix)
    batches.append((t, first, len(ix)))
with open(os.path.join(OUT, 'rp_city8.fisc'), 'wb') as f:
    f.write(b'FISC')
    f.write(struct.pack('<IIII', 1, len(verts), len(idx), len(batches)))
    for v in verts:
        f.write(struct.pack('<8f', *v))
    f.write(struct.pack('<%dI' % len(idx), *idx))
    for t, first, count in batches:
        b = t.encode('utf-8')
        f.write(struct.pack('<IIH', first, count, len(b)))
        f.write(b)
lo = [min(v[i] for v in verts) for i in range(3)]
hi = [max(v[i] for v in verts) for i in range(3)]
json.dump({'verts': len(verts), 'tris': len(idx) // 3, 'lo': lo, 'hi': hi,
           'batches': [[t, c // 3] for t, f0, c in batches]},
          open(os.path.join(OUT, 'rp_city8.json'), 'w'), indent=0)
