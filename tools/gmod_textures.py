# Pulls RP_City8's real textures out of Garry's Mod: the map's Workshop addon (its .bin / .gma, and the
# pakfile inside its .bsp) first, then Half-Life 2's VPKs that ship with GMod. Every texture the .fisc's
# batches name becomes assets/city8/map/<name>.png (largest mip, at most 1024 px). Pillow only.
#
#   python tools/gmod_textures.py <workshop\content\4000> <GarrysMod\sourceengine> <assets\city8\map>
import io, json, lzma, os, struct, sys, zipfile
from PIL import Image

WORKSHOP, SOURCEENGINE, OUT = sys.argv[1:4]
wanted = {b[0] for b in json.load(open(os.path.join(OUT, 'rp_city8.json')))['batches']}
found = {}  # name -> (source, vtf bytes)
vmts = {}   # name -> vmt text


def base(path):
    return os.path.splitext(os.path.basename(path.replace('\\', '/')))[0].lower()


def take(path, data, source):
    p = path.replace('\\', '/').lower()
    if not p.startswith('materials/'):
        return
    n = base(p)
    if p.endswith('.vtf') and n in wanted and n not in found:
        found[n] = (source, data)
    elif p.endswith('.vmt') and n in wanted and n not in vmts:
        vmts[n] = data.decode('latin-1', 'replace')


def read_bsp(data, source):
    ident, version = struct.unpack_from('<4si', data, 0)
    off, length = struct.unpack_from('<ii', data, 8 + 40 * 16)  # lump 40: the pakfile, a zip
    with zipfile.ZipFile(io.BytesIO(data[off:off + length])) as z:
        for i in z.infolist():
            take(i.filename, z.read(i), source + ':pak')


def read_gma(data, source):
    assert data[:4] == b'GMAD', 'not a GMA'
    pos = 4
    version = data[pos]; pos += 1
    pos += 16  # steam id, timestamp
    if version > 1:
        while data[pos] != 0:
            pos = data.index(b'\0', pos) + 1
        pos += 1
    for _ in range(3):  # name, description, author
        pos = data.index(b'\0', pos) + 1
    pos += 4
    entries = []
    while True:
        (num,) = struct.unpack_from('<I', data, pos); pos += 4
        if num == 0:
            break
        end = data.index(b'\0', pos)
        name = data[pos:end].decode('latin-1'); pos = end + 1
        size, crc = struct.unpack_from('<qI', data, pos); pos += 12
        entries.append((name, size))
    for name, size in entries:
        blob = data[pos:pos + size]; pos += size
        if name.lower().endswith('.bsp'):
            print('map', name, len(blob) // 1048576, 'MB')
            read_bsp(blob, source)
        else:
            take(name, blob, source)


def scan_workshop():
    for item in sorted(os.listdir(WORKSHOP)):
        for f in os.listdir(os.path.join(WORKSHOP, item)):
            raw = open(os.path.join(WORKSHOP, item, f), 'rb').read()
            if raw[:4] != b'GMAD':
                raw = lzma.decompress(raw, format=lzma.FORMAT_ALONE)
            read_gma(raw, item)


scan_workshop()
print('from the addons:', len(found))


def read_vpk(dir_path):
    d = open(dir_path, 'rb').read()
    sig, ver, tree = struct.unpack_from('<III', d, 0)
    head = 12 if ver == 1 else 28
    pos = head
    stem = dir_path[:-len('_dir.vpk')]
    archives = {}

    def cstr():
        nonlocal pos
        e = d.index(b'\0', pos); s = d[pos:e].decode('latin-1'); pos = e + 1
        return s
    while True:
        ext = cstr()
        if not ext:
            break
        while True:
            folder = cstr()
            if not folder:
                break
            while True:
                name = cstr()
                if not name:
                    break
                crc, pre, arc, off, length, term = struct.unpack_from('<IHHIIH', d, pos); pos += 18
                small = d[pos:pos + pre]; pos += pre
                if ext not in ('vtf', 'vmt') or not folder.lower().startswith('materials'):
                    continue
                n = name.lower()
                if n not in wanted or (ext == 'vtf' and n in found) or (ext == 'vmt' and n in vmts):
                    continue
                if arc == 0x7fff:
                    blob = small + d[head + tree + off:head + tree + off + length]
                else:
                    if arc not in archives:
                        archives[arc] = open('%s_%03d.vpk' % (stem, arc), 'rb')
                    archives[arc].seek(off)
                    blob = small + archives[arc].read(length)
                take(folder + '/' + name + '.' + ext, blob, os.path.basename(stem))


def scan_vpks():
    for v in ['hl2_textures_dir.vpk', 'hl2_misc_dir.vpk', 'content_hl2_dir.vpk', 'content_cstrike_dir.vpk']:
        p = os.path.join(SOURCEENGINE, v)
        if os.path.exists(p):
            read_vpk(p)
            print('after', v, len(found))


scan_vpks()

# Materials that are only a .vmt (blends, patched "_c17" / "_cheap" copies) name their picture with
# $basetexture: fetch those and save them under the material's name.
import re
alias = {}
for n in sorted(wanted - set(found)):
    m = re.search(r'"?\$basetexture"?\s+"?([^"\s]+)', vmts.get(n, ''), re.I)
    if m:
        alias[n] = base(m.group(1))
wanted |= set(alias.values())
scan_workshop()
scan_vpks()
for n, t in alias.items():
    if t in found and n not in found:
        found[n] = found[t]
# VMTs whose $basetexture names another file: fetch those by their own names next time round.
BPP = {0: 4, 1: 4, 2: 3, 3: 3, 12: 4, 16: 4, 11: 4}


def mip_bytes(fmt, w, h):
    if fmt in (13, 20):
        return max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * 8
    if fmt in (14, 15):
        return max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * 16
    return w * h * BPP[fmt]


def decode_vtf(v):
    assert v[:4] == b'VTF\0'
    major, minor, hsize = struct.unpack_from('<III', v, 4)
    w, h, flags, frames, first = struct.unpack_from('<HHIHH', v, 16)
    (fmt,) = struct.unpack_from('<i', v, 52)
    mips = v[56]
    lfmt, lw, lh = struct.unpack_from('<iBB', v, 57)
    faces = 6 if flags & 0x4000 else 1
    start = None
    if minor >= 3:
        (nres,) = struct.unpack_from('<I', v, 68)
        for k in range(nres):
            tag, fl, off = struct.unpack_from('<3sBI', v, 80 + 8 * k)
            if tag == b'\x30\0\0':
                start = off
    if start is None:
        start = hsize + (mip_bytes(lfmt, lw, lh) if lfmt >= 0 and lw else 0)
    for m in range(mips - 1, 0, -1):  # smallest first; skip to the largest
        start += mip_bytes(fmt, max(1, w >> m), max(1, h >> m)) * frames * faces
    data = v[start:start + mip_bytes(fmt, w, h)]
    if fmt in (13, 20):
        im = Image.frombytes('RGBA', (w, h), data, 'bcn', 1)
    elif fmt == 14:
        im = Image.frombytes('RGBA', (w, h), data, 'bcn', 2)
    elif fmt == 15:
        im = Image.frombytes('RGBA', (w, h), data, 'bcn', 3)
    elif fmt == 0:
        im = Image.frombytes('RGBA', (w, h), data)
    elif fmt == 1:
        im = Image.frombytes('RGBA', (w, h), data, 'raw', 'ABGR')
    elif fmt == 2:
        im = Image.frombytes('RGB', (w, h), data)
    elif fmt == 3:
        im = Image.frombytes('RGB', (w, h), data, 'raw', 'BGR')
    elif fmt in (12, 16):
        im = Image.frombytes('RGBA', (w, h), data, 'raw', 'BGRA')
        if fmt == 16:
            im.putalpha(255)
    elif fmt == 11:
        im = Image.frombytes('RGBA', (w, h), data, 'raw', 'ARGB')
    else:
        raise ValueError('format %d' % fmt)
    return im.convert('RGBA')


made, failed = 0, []
for n, (src, v) in sorted(found.items()):
    try:
        im = decode_vtf(v)
        # Alpha is see-through only where the material says so; otherwise it's a shine mask: drop it.
        vmt = vmts.get(n, '').lower()
        if not any(k in vmt for k in ('$alphatest', '$translucent', '"decal"', '$decal')):
            im.putalpha(255)
        if max(im.size) > 1024:
            k = 1024 / max(im.size)
            im = im.resize((max(1, int(im.size[0] * k)), max(1, int(im.size[1] * k))), Image.LANCZOS)
        im.save(os.path.join(OUT, n + '.png'))
        made += 1
    except Exception as e:
        failed.append('%s (%s)' % (n, e))
missing = sorted(n for n in wanted - set(found) if n not in alias.values())
json.dump({'made': made, 'failed': failed, 'missing': missing,
           'vmt': {n: t for n, t in vmts.items()}}, open(os.path.join(OUT, 'textures.json'), 'w'), indent=0)
print('made', made, 'failed', len(failed), 'still missing', len(missing))
print('failed:', ', '.join(failed[:20]))
print('missing:', ' '.join(missing[:120]))
