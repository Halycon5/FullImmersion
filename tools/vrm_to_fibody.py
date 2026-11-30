# Your body for FullImmersion from an RZ Engine avatar (a VRM 1.0: glTF with a humanoid skeleton): the pieces your
# look wears (by the "[Choice = Option]" in each mesh's name), skinned to their joints, as one .fibody.
#
#   python tools/vrm_to_fibody.py <model.vrm> <out.fibody> [Choice=Option ...]
#
# .fibody: "FIBD", u32 version 1, u32 joints, u32 vertices, u32 indices, u32 batches;
#   per joint: i32 parent (a joint, or -1), f32 rest local translation[3] rotation[4] (x y z w) scale[3]
#     (relative to the parent joint; the first's from the model's origin), f32 inverse bind [16] (column-major),
#     u16 length + its humanoid name ("" if none);
#   per vertex: f32 pos[3] normal[3] uv[2], u16 joints[4], f32 weights[4]  (56 bytes);
#   u32 indices; per batch: u32 first, u32 count, f32 rgba[4], u16 length + material name.
import json, re, struct, sys
import numpy as np

src, out = sys.argv[1], sys.argv[2]
look = {'Hands': 'Paw', 'Feet': 'Paw', 'Chest plates': 'Rounded', 'Arm plates': 'Rounded', 'Leg plates': 'Rounded',
        'Face plate': 'Default', 'Eye sockets': 'Default', 'Hair': 'Long', 'Chest fluff': 'Tuft', 'Cheek fluff': 'None',
        'Ears': 'Fox', 'Tail': 'Fox', 'Tails': 'One'}
for a in sys.argv[3:]:
    k, v = a.split('=', 1)
    look[k.strip()] = v.strip()

b = open(src, 'rb').read()
jl = struct.unpack_from('<I', b, 12)[0]
g = json.loads(b[20:20 + jl])
bin_off = 20 + jl + 8
BIN = b[bin_off:]
CT = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}


def acc(i):
    a = g['accessors'][i]
    v = g['bufferViews'][a['bufferView']]
    dt = np.dtype(CT[a['componentType']])
    n, c = a['count'], NC[a['type']]
    start = v.get('byteOffset', 0) + a.get('byteOffset', 0)
    stride = v.get('byteStride', 0) or dt.itemsize * c
    raw = np.frombuffer(BIN, np.uint8, count=stride * (n - 1) + dt.itemsize * c, offset=start)
    arr = np.lib.stride_tricks.as_strided(raw, shape=(n, stride), strides=(stride, 1))[:, :dt.itemsize * c]
    out = np.ascontiguousarray(arr).view(dt).reshape(n, c)
    if a.get('normalized'):
        out = out.astype(np.float32) / np.iinfo(dt).max
    return out


def wears(name):
    m = re.search(r'\[(.*)\]', name)
    if not m:
        return True
    for cond in m.group(1).split('&'):
        k, opts = cond.split('=', 1)
        if look.get(k.strip(), '') not in [o.strip() for o in opts.split('|')]:
            return False
    return True


def trs_mat(n):
    if 'matrix' in n:
        return np.array(n['matrix'], np.float64).reshape(4, 4).T
    t = n.get('translation', [0, 0, 0]); r = n.get('rotation', [0, 0, 0, 1]); s = n.get('scale', [1, 1, 1])
    x, y, z, w = r
    R = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    M = np.eye(4); M[:3, :3] = R * np.array(s); M[:3, 3] = t
    return M


parent = {}
for i, n in enumerate(g['nodes']):
    for c in n.get('children', []):
        parent[c] = i
glob = {}


def world(i):
    if i not in glob:
        glob[i] = (world(parent[i]) if i in parent else np.eye(4)) @ trs_mat(g['nodes'][i])
    return glob[i]


skin = g['skins'][0]
joints = skin['joints']
jindex = {n: k for k, n in enumerate(joints)}
ibm = acc(skin['inverseBindMatrices']).reshape(-1, 4, 4) if 'inverseBindMatrices' in skin else None
human = {}
hb = (g['extensions'].get('VRMC_vrm') or {}).get('humanoid', {}).get('humanBones', {})
for name, v in hb.items():
    human[v['node']] = name


def mat_to_trs(M):
    t = M[:3, 3].copy()
    s = np.linalg.norm(M[:3, :3], axis=0)
    R = M[:3, :3] / s
    w = np.sqrt(max(0, 1 + R[0, 0] + R[1, 1] + R[2, 2])) / 2
    if w > 1e-4:
        x = (R[2, 1] - R[1, 2]) / (4 * w); y = (R[0, 2] - R[2, 0]) / (4 * w); z = (R[1, 0] - R[0, 1]) / (4 * w)
    else:  # 180 degrees: from the largest diagonal
        i = int(np.argmax(np.diag(R)))
        if i == 0:
            x = np.sqrt(max(0, 1 + R[0, 0] - R[1, 1] - R[2, 2])) / 2; y = (R[0, 1] + R[1, 0]) / (4 * x); z = (R[0, 2] + R[2, 0]) / (4 * x); w = (R[2, 1] - R[1, 2]) / (4 * x)
        elif i == 1:
            y = np.sqrt(max(0, 1 + R[1, 1] - R[0, 0] - R[2, 2])) / 2; x = (R[0, 1] + R[1, 0]) / (4 * y); z = (R[1, 2] + R[2, 1]) / (4 * y); w = (R[0, 2] - R[2, 0]) / (4 * y)
        else:
            z = np.sqrt(max(0, 1 + R[2, 2] - R[0, 0] - R[1, 1])) / 2; x = (R[0, 2] + R[2, 0]) / (4 * z); y = (R[1, 2] + R[2, 1]) / (4 * z); w = (R[1, 0] - R[0, 1]) / (4 * z)
    return t, [x, y, z, w], s


jrec = []
for k, n in enumerate(joints):
    p = parent.get(n)
    while p is not None and p not in jindex:
        p = parent.get(p)
    pj = jindex[p] if p is not None else -1
    local = (np.linalg.inv(world(p)) @ world(n)) if p is not None else world(n)
    t, r, s = mat_to_trs(local)
    ib = ibm[k] if ibm is not None else np.linalg.inv(world(n))
    jrec.append((pj, t, r, s, np.asarray(ib, np.float64).reshape(16), human.get(n, '')))
# Parents before children.
order = []
seen = set()


def visit(k):
    if k in seen:
        return
    if jrec[k][0] >= 0:
        visit(jrec[k][0])
    seen.add(k); order.append(k)


for k in range(len(jrec)):
    visit(k)
remap = {old: new for new, old in enumerate(order)}

V, I, B = [], [], []
nverts = 0
mats = g['materials']
for ni, node in enumerate(g['nodes']):
    if 'mesh' not in node:
        continue
    mesh = g['meshes'][node['mesh']]
    if not wears(mesh.get('name', '')):
        continue
    skinned = 'skin' in node
    for p in mesh['primitives']:
        at = p['attributes']
        pos = acc(at['POSITION']).astype(np.float32)
        nrm = acc(at['NORMAL']).astype(np.float32) if 'NORMAL' in at else np.zeros_like(pos)
        uv = acc(at['TEXCOORD_0']).astype(np.float32) if 'TEXCOORD_0' in at else np.zeros((len(pos), 2), np.float32)
        if skinned and 'JOINTS_0' in at:
            jo = np.vectorize(lambda j: remap[j])(acc(at['JOINTS_0']).astype(np.int64)).astype(np.uint16)
            we = acc(at['WEIGHTS_0']).astype(np.float32)
        else:  # rigid to its node: to the nearest joint above it, at weight 1
            q = ni
            while q is not None and q not in jindex:
                q = parent.get(q)
            j = remap[jindex[q]] if q is not None else 0
            # Into model space at rest, then bound like the skin is.
            M = world(ni)
            pos = (pos @ M[:3, :3].T + M[:3, 3]).astype(np.float32)
            nrm = (nrm @ np.linalg.inv(M[:3, :3])).astype(np.float32)
            jo = np.zeros((len(pos), 4), np.uint16); jo[:, 0] = j
            we = np.zeros((len(pos), 4), np.float32); we[:, 0] = 1
        idx = acc(p['indices']).reshape(-1).astype(np.uint32) if 'indices' in p else np.arange(len(pos), dtype=np.uint32)
        rec = np.zeros(len(pos), dtype=[('p', '<f4', 3), ('n', '<f4', 3), ('uv', '<f4', 2), ('j', '<u2', 4), ('w', '<f4', 4)])
        rec['p'] = pos; rec['n'] = nrm; rec['uv'] = uv; rec['j'] = jo; rec['w'] = we
        m = mats[p.get('material', 0)] if 'material' in p else {}
        rgba = m.get('pbrMetallicRoughness', {}).get('baseColorFactor', [0.6, 0.6, 0.6, 1])
        B.append((sum(len(x) for x in I), len(idx), rgba, m.get('name', '')))
        I.append(idx + nverts)
        V.append(rec)
        nverts += len(pos)
# Rigid meshes were moved into model space: their joints bind them there (the inverse bind of a rigid joint is its
# world inverse), so a rigid mesh's vertices stay as they are; skinned ones are already in bind space.
verts = np.concatenate(V); inds = np.concatenate(I)
with open(out, 'wb') as f:
    f.write(b'FIBD'); f.write(struct.pack('<IIIII', 1, len(jrec), len(verts), len(inds), len(B)))
    for old in order:
        pj, t, r, s, ib, name = jrec[old]
        f.write(struct.pack('<i', remap[pj] if pj >= 0 else -1))
        f.write(struct.pack('<10f', *t, *r, *s))
        f.write(struct.pack('<16f', *ib))
        nb = name.encode(); f.write(struct.pack('<H', len(nb))); f.write(nb)
    f.write(verts.tobytes()); f.write(inds.astype('<u4').tobytes())
    for first, count, rgba, name in B:
        nb = name.encode()
        f.write(struct.pack('<II4fH', first, count, *rgba, len(nb))); f.write(nb)
print('joints', len(jrec), 'humanoid', sum(1 for r in jrec if r[5]), 'vertices', len(verts), 'triangles', len(inds) // 3,
      'batches', len(B), 'height', float(verts['p'][:, 1].max()))
