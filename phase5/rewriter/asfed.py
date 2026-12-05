"""A RayQuery mesh shader behind an amplification shader (0.113.0, plan step
6 d): the payload crossing into the mesh shader's split.

Which mesh groups an amplification shader launches, and with what payload,
is known only once it has run. So the shim runs it ONCE, as the compute
shader it is to the split, with each DispatchMesh written to a capture
buffer instead (`as_capture`): the group's mesh grid and its payload. At
submit the shim reads that back and numbers every mesh group of the draw
(f, amplification group by group, x fastest), and writes two tables after
the split's own region of the scratch buffer:

    T, at tb = 32 + N * 4 * (K * NT + G): per mesh group f, 16 bytes:
       its amplification group a, then its group id x, y, z
    P, at pt = tb + 16 * N: 16 bytes {ax, ay, az, A}, the amplification
       grid, then per group a, RB = 16 + PB bytes: its mesh grid mx, my, mz,
       the first f of its groups, then its payload (PB bytes, the payload
       type's own layout)

N, the number of mesh groups, is header word 5. Parts A and Q are compute
shaders over the mesh groups (`asfed_compute`): f is their group, and their
group id and payload come from T and P. Part B runs in the draw behind
`as_replay`, an amplification shader of the shim's that dispatches each
group's mesh grid again with the captured payload and a key after it (the
first f, mx, my), from which B finds f (`asfed_mesh`). The application's
amplification shader runs once, in the capture, with all its effects.
"""

import re

from dxil import Module, split_args
from lower import HANDLE_TYPE
from rayquery import Unsupported

PAY = '%struct.sp_pay'
RESRET = '%dx.types.ResRet.i32'
HDR = 32

_SCALAR = {'i32': (4, 4), 'float': (4, 4), 'i64': (8, 8), 'double': (8, 8)}


def _types(text):
    return dict(re.findall(r'^(%[\w.$"<>-]+) = type (.*)$', text, re.M))


def _parse(s, i=0):
    """A type at s[i:]: ('s', [fields]) / ('a', n, elem) / ('n', name) / scalar; and the end."""
    while s[i] == ' ':
        i += 1
    if s[i] == '{':
        i += 1
        fields = []
        while True:
            while s[i] == ' ':
                i += 1
            if s[i] == '}':
                return ('s', fields), i + 1
            t, i = _parse(s, i)
            fields.append(t)
            while s[i] == ' ':
                i += 1
            if s[i] == ',':
                i += 1
    if s[i] == '[':
        m = re.match(r'\[(\d+) x ', s[i:])
        t, j = _parse(s, i + m.end())
        while s[j] == ' ':
            j += 1
        return ('a', int(m.group(1)), t), j + 1
    m = re.match(r'%[\w.$-]+|[\w]+', s[i:])
    w = m.group(0)
    return (('n', w) if w.startswith('%') else w), i + m.end()


class Layout(object):
    """The payload type's natural layout: its size, alignment and scalar
    leaves (GEP index path, type, byte offset)."""

    def __init__(self, text, name):
        self.name = name
        self.types = _types(text)
        if name not in self.types:
            raise Unsupported('a payload of a type the module does not define: %s' % name)
        self.leaves = []
        self.size, self.align = self._walk(('n', name), [], 0)
        if self.size % 4:
            self.size += 4 - self.size % 4
        if self.size + 16 > 16384:
            raise Unsupported('a payload of %d bytes, past the 16384 a payload may have with the shim\'s key '
                              'after it' % self.size)

    def _walk(self, t, path, off):
        if isinstance(t, str):
            if t not in _SCALAR:
                raise Unsupported('a payload holding a %s (a payload of 32- and 64-bit scalars only)' % t)
            sz, al = _SCALAR[t]
            self.leaves.append((list(path), t, off))
            return sz, al
        if t[0] == 'n':
            if t[1] not in self.types:
                raise Unsupported('a payload of a type the module does not define: %s' % t[1])
            return self._walk(_parse(self.types[t[1]])[0], path, off)
        if t[0] == 'a':
            esz, eal = self._size(t[2])
            for k in range(t[1]):
                self._walk(t[2], path + [k], off + k * esz)
            return esz * t[1], eal
        size, align = 0, 1
        for k, f in enumerate(t[1]):
            fsz, fal = self._size(f)
            if size % fal:
                size += fal - size % fal
            self._walk(f, path + [k], off + size)
            size += fsz
            align = max(align, fal)
        if size % align:
            size += align - size % align
        return size, align

    def _size(self, t):
        if isinstance(t, str):
            if t not in _SCALAR:
                raise Unsupported('a payload holding a %s (a payload of 32- and 64-bit scalars only)' % t)
            return _SCALAR[t]
        if t[0] == 'n':
            return self._size(_parse(self.types[t[1]])[0])
        if t[0] == 'a':
            esz, eal = self._size(t[2])
            return esz * t[1], eal
        size, align = 0, 1
        for f in t[1]:
            fsz, fal = self._size(f)
            if size % fal:
                size += fal - size % fal
            size += fsz
            align = max(align, fal)
        if size % align:
            size += align - size % align
        return size, align

    def type_of(self, t):
        """The parsed type of a type string."""
        return _parse(t)[0]


def mesh_payload(text):
    """The payload type a mesh shader reads, or None."""
    m = re.search(r'= call (%[\w.$-]+)\* @dx\.op\.getMeshPayload\.[\w.$-]+\(i32 170\)', text)
    return m.group(1) if m else None


# A payload a mesh shader declares and never reads (0.116.0): DXC leaves no
# getMeshPayload and no type for it, only its size in the mesh state, which
# D3D12 holds to the amplification shader's. It stands as this many dwords.
UNREAD = '%struct.sp_mpay'


def declared_payload(text):
    """The payload bytes a mesh shader's mesh state declares (0 for none)."""
    nid, f = _state(text, 9)
    return int(f[4].split()[1])


def with_unread(text, pb):
    """`text` with the stand-in type of an unread payload of `pb` bytes."""
    if pb % 4:
        raise Unsupported('a mesh shader declaring a payload of %d bytes it never reads, not whole dwords' % pb)
    lines = text.split('\n')
    last = max(k for k, l in enumerate(lines) if re.match(r'^%[\w.$"<>-]+ = type ', l))
    lines.insert(last + 1, '%s = type { [%d x i32] }' % (UNREAD, pb // 4))
    return '\n'.join(lines)


def _sm66(text):
    """Shader Model 6.6 or later, of any kind of shader."""
    m = re.search(r'^!\d+ = !\{!"\w+", i32 (\d+), i32 (\d+)\}', text, re.M)
    return bool(m) and (int(m.group(1)), int(m.group(2))) >= (6, 6)


def _handle(sm66):
    if sm66:
        return ['  %%sp.hb = call %s @dx.op.createHandleFromBinding(i32 217, %%dx.types.ResBind '
                '{ i32 0, i32 0, i32 %d, i8 1 }, i32 0, i1 false)  ; CreateHandleFromBinding(bind,index,'
                'nonUniformIndex)' % (HANDLE_TYPE, 0x7FFF0000),
                '  %%sp.h = call %s @dx.op.annotateHandle(i32 216, %s %%sp.hb, %%dx.types.ResourceProperties '
                '{ i32 4107, i32 0 })  ; AnnotateHandle(res,props)  resource: RWByteAddressBuffer'
                % (HANDLE_TYPE, HANDLE_TYPE)]
    return ['  %%sp.h = call %s @dx.op.createHandle(i32 57, i8 1, i32 @UAVID@, i32 0, i1 false)  '
            '; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)' % HANDLE_TYPE]


def _load(o, at, name):
    o.append('  %s.r = call %s @dx.op.rawBufferLoad.i32(i32 139, %s %%sp.h, i32 %s, i32 undef, i8 1, i32 4)  '
             '; RawBufferLoad(srv,index,elementOffset,mask,alignment)' % (name, RESRET, HANDLE_TYPE, at))
    o.append('  %s = extractvalue %s %s.r, 0' % (name, RESRET, name))


def _store(o, at, v):
    o.append('  call void @dx.op.rawBufferStore.i32(i32 140, %s %%sp.h, i32 %s, i32 undef, i32 %s, i32 undef, '
             'i32 undef, i32 undef, i8 1, i32 4)  ; RawBufferStore(uav,index,elementOffset,value0,value1,'
             'value2,value3,mask,alignment)' % (HANDLE_TYPE, at, v))


def _tables(o, K, NT, G):
    """%sp.nn (N), %sp.tt (T), %sp.pt (P), from the header."""
    _load(o, '20', '%sp.nn')
    o += ['  %%sp.t0 = mul i32 %%sp.nn, %d' % (4 * (K * NT + G)),
          '  %%sp.tt = add i32 %%sp.t0, %d' % HDR,
          '  %sp.t2 = mul i32 %sp.nn, 16',
          '  %sp.pt = add i32 %sp.tt, %sp.t2']


def _leaf_words(o, lay, at, name, k, scalar, res=None):
    """A leaf's value from the words at `at` (an i32 value or constant),
    named `res` when given."""
    if scalar == 'i32':
        r = res or '%%sp.%sw%d' % (name, k)
        _load(o, at, r)
        return r
    if scalar == 'float':
        _load(o, at, '%%sp.%sw%d' % (name, k))
        r = res or '%%sp.%sv%d' % (name, k)
        o.append('  %s = bitcast i32 %%sp.%sw%d to float' % (r, name, k))
        return r
    o.append('  %%sp.%sa%d = add i32 %s, 4' % (name, k, at))
    _load(o, at, '%%sp.%sl%d' % (name, k))
    _load(o, '%%sp.%sa%d' % (name, k), '%%sp.%sh%d' % (name, k))
    o += ['  %%sp.%sx%d = zext i32 %%sp.%sl%d to i64' % (name, k, name, k),
          '  %%sp.%sy%d = zext i32 %%sp.%sh%d to i64' % (name, k, name, k),
          '  %%sp.%sz%d = shl i64 %%sp.%sy%d, 32' % (name, k, name, k),
          '  %%sp.%sq%d = or i64 %%sp.%sx%d, %%sp.%sz%d' % (name, k, name, k, name, k)]
    r = res or ('%%sp.%sv%d' % (name, k) if scalar == 'double' else '%%sp.%sq%d' % (name, k))
    if scalar == 'double':
        o.append('  %s = bitcast i64 %%sp.%sq%d to double' % (r, name, k))
    elif res:
        o.append('  %s = add i64 %%sp.%sq%d, 0' % (r, name, k))
    return r


def _word_stores(o, at, name, k, scalar, v):
    """A leaf's value `v` stored as words at `at`."""
    if scalar == 'i32':
        _store(o, at, v)
        return
    if scalar == 'float':
        o.append('  %%sp.%sb%d = bitcast float %s to i32' % (name, k, v))
        _store(o, at, '%%sp.%sb%d' % (name, k))
        return
    q = v
    if scalar == 'double':
        o.append('  %%sp.%sb%d = bitcast double %s to i64' % (name, k, v))
        q = '%%sp.%sb%d' % (name, k)
    o += ['  %%sp.%sl%d = trunc i64 %s to i32' % (name, k, q),
          '  %%sp.%su%d = lshr i64 %s, 32' % (name, k, q),
          '  %%sp.%sh%d = trunc i64 %%sp.%su%d to i32' % (name, k, name, k),
          '  %%sp.%sa%d = add i32 %s, 4' % (name, k, at)]
    _store(o, at, '%%sp.%sl%d' % (name, k))
    _store(o, '%%sp.%sa%d' % (name, k), '%%sp.%sh%d' % (name, k))


def _path(p):
    return ', '.join('i32 %d' % k for k in p)


def _fn(text):
    m = Module(text)
    return m.functions[0]


def _set_node(text, nid, body):
    return '\n'.join('!%d = !{%s}' % (nid, body) if re.match(r'^!%d = !\{' % nid, l) else l
                     for l in text.split('\n'))


def _props(text):
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = int(re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M).group(1))
    entry = split_args(md[ep])
    return md, ep, entry


def _state(text, tag):
    """The node of the entry's state of `tag` (9 mesh, 10 amplification) and its fields."""
    md, ep, entry = _props(text)
    props = split_args(md[int(entry[4][1:])])
    k = next(k for k in range(0, len(props) - 1, 2) if props[k] == 'i32 %d' % tag)
    nid = int(props[k + 1][1:])
    return nid, split_args(md[nid])


def _with_resources(text):
    """A module with no resources given an empty list, for the scratch
    buffer's record."""
    if not re.search(r'^%dx\.types\.Handle = type ', text, re.M):
        lines = text.split('\n')
        last = max(k for k, l in enumerate(lines) if re.match(r'^%[\w.$"<>-]+ = type ', l))
        lines.insert(last + 1, '%dx.types.Handle = type { i8* }')
        text = '\n'.join(lines)
    if re.search(r'^!dx\.resources = ', text, re.M):
        return text
    md, ep, entry = _props(text)
    nid = max(md) + 1
    entry[3] = '!%d' % nid
    text = _set_node(text, ep, ', '.join(entry))
    lines = text.split('\n')
    at = next(k for k, l in enumerate(lines) if l.startswith('!dx.entryPoints = '))
    lines.insert(at, '!dx.resources = !{!%d}' % nid)
    return '\n'.join(lines).rstrip('\n') + '\n!%d = !{null, null, null, null}\n' % nid


def asfed_compute(text, ptype, K, NT, G, guard):
    """Part A or Q of a mesh shader fed by an amplification shader, a compute
    shader over the draw's mesh groups: its group id and its payload from
    the tables. `guard`: groups past N (A's grid is rounded up) leave."""
    lay = Layout(text, ptype)
    lines = text.split('\n')
    d = next(k for k, l in enumerate(lines) if l.startswith('define void @'))
    end = next(k for k in range(d, len(lines)) if lines[k] == '}')
    body = lines[d + 1:end]
    # The prologue's end: its last line, %sp.tb or %sp.gb.
    pe = max(k for k, l in enumerate(body) if l.startswith(('  %sp.tb = ', '  %sp.gb = ')))
    gz = next(k for k, l in enumerate(body) if l.startswith('  %sp.gz = '))
    o = []
    _tables(o, K, NT, G)
    pre = body[:gz + 1] + o + body[gz + 1:pe + 1]
    pre = ['  %sp.n2 = add i32 %sp.nn, 0' if l.startswith('  %sp.n2 = ') else l for l in pre]
    rest = body[pe + 1:]
    # T and P for this group.
    t = ['  %sp.t1 = mul i32 %sp.gl, 16', '  %sp.ta = add i32 %sp.tt, %sp.t1']
    _load(t, '%sp.ta', '%sp.pa')
    for c in range(3):
        t.append('  %%sp.tg%d = add i32 %%sp.ta, %d' % (c, 4 * (c + 1)))
        _load(t, '%%sp.tg%d' % c, '%%sp.pg%d' % c)
    t += ['  %%sp.t3 = mul i32 %%sp.pa, %d' % (16 + lay.size),
          '  %sp.t4 = add i32 %sp.pt, %sp.t3',
          '  %sp.pb = add i32 %sp.t4, 32']
    # The application's group ids, and its payload: GEPs from the payload
    # pointer become byte offsets, their loads raw loads.
    off = {}
    out = []
    k = 0
    for l in rest:
        m = re.match(r'^  (%[\w.$-]+) = call i32 @dx\.op\.groupId\.i32\(i32 94, i32 ([012])\)', l)
        if m and not m.group(1).startswith('%sp.'):
            out.append('  %s = add i32 %%sp.pg%s, 0' % (m.group(1), m.group(2)))
            continue
        m = re.match(r'^  (%%[\w.$-]+) = call %s\* @dx\.op\.getMeshPayload\.[\w.$-]+\(i32 170\)' % re.escape(ptype), l)
        if m:
            off[m.group(1)] = ('n', ptype)
            out.append('  %s = add i32 0, 0' % m.group(1))
            continue
        m = re.match(r'^  (%[\w.$-]+) = getelementptr (?:inbounds )?(.+?), (.+?)\* (%[\w.$-]+)((?:, i32 [^,]+)*)\s*$', l)
        if m and m.group(4) in off:
            res, base = m.group(1), m.group(4)
            ty = off[base]
            idx = [x.strip()[4:] for x in m.group(5).split(',')[1:]]
            o2 = []
            cur = base
            sz, _ = lay._size(ty)
            for j, ix in enumerate(idx):
                if j == 0:
                    if ix != '0':
                        o2.append('  %%sp.go%d = mul i32 %s, %d' % (k, ix, sz))
                        o2.append('  %%sp.gp%d = add i32 %s, %%sp.go%d' % (k, cur, k))
                        cur = '%%sp.gp%d' % k
                        k += 1
                    continue
                if isinstance(ty, tuple) and ty[0] == 'n':
                    ty = lay.type_of(lay.types[ty[1]])
                if isinstance(ty, tuple) and ty[0] == 's':
                    fo = 0
                    for f in ty[1][:int(ix)]:
                        fsz, fal = lay._size(f)
                        if fo % fal:
                            fo += fal - fo % fal
                        fo += fsz
                    fal = lay._size(ty[1][int(ix)])[1]
                    if fo % fal:
                        fo += fal - fo % fal
                    o2.append('  %%sp.gp%d = add i32 %s, %d' % (k, cur, fo))
                    ty = ty[1][int(ix)]
                elif isinstance(ty, tuple) and ty[0] == 'a':
                    esz = lay._size(ty[2])[0]
                    o2.append('  %%sp.go%d = mul i32 %s, %d' % (k, ix, esz))
                    o2.append('  %%sp.gp%d = add i32 %s, %%sp.go%d' % (k, cur, k))
                    ty = ty[2]
                else:
                    raise Unsupported('a GEP into a payload leaf')
                cur = '%%sp.gp%d' % k
                k += 1
            off[res] = ty
            out += o2
            out.append('  %s = add i32 %s, 0' % (res, cur))
            continue
        m = re.match(r'^  (%[\w.$-]+) = load (i32|float|i64|double), \2\* (%[\w.$-]+)(?:, align \d+)?', l)
        if m and m.group(3) in off:
            o2 = ['  %%sp.la%d = add i32 %%sp.pb, %s' % (k, m.group(3))]
            _leaf_words(o2, lay, '%%sp.la%d' % k, 'm', k, m.group(2), m.group(1))
            k += 1
            out += o2
            continue
        if any(re.search(re.escape(n) + r'\b', l) for n in off):
            raise Unsupported('a payload pointer used other than by a GEP or a load: %s' % l.strip()[:80])
        out.append(l)
    if guard:
        if body and body[0].endswith(':'):
            lab = body[0][:-1]
            pre = pre[1:]
        else:
            # An entry nothing branches to (0.124.0: a part A of one block,
            # its query's Proceed loop in Q): the normaliser left it
            # unlabelled, so the code after the guard takes a label of its own.
            lab = 'sp.pbody'
        new = ['sp.pentry:'] + pre + ['  %sp.pz = icmp uge i32 %sp.gl, %sp.nn',
                                      '  br i1 %%sp.pz, label %%sp.pret, label %%%s' % lab, '', 'sp.pret:',
                                      '  ret void', '', '%s:' % lab] + t + out
    else:
        new = pre + t + out
    lines[d + 1:end] = new
    text = '\n'.join(lines)
    # The payload's declaration goes.
    text = '\n'.join(l for l in text.split('\n')
                     if not re.match(r'^declare %s\* @dx\.op\.getMeshPayload\.' % re.escape(ptype), l))
    return text


def asfed_mesh(text, ptype):
    """Part B of a mesh shader fed by an amplification shader: its payload
    the replay's, the captured one and the key after it; f from the key."""
    lay = Layout(text, ptype)
    lines = text.split('\n')
    key = ['  %%sp.pp = call %s* @dx.op.getMeshPayload.struct.sp_pay(i32 170)  ; GetMeshPayload()' % PAY]
    for c, n in enumerate(('kb', 'kx', 'ky')):
        key += ['  %%sp.%sp = getelementptr inbounds %s, %s* %%sp.pp, i32 0, i32 1, i32 %d' % (n, PAY, PAY, c),
                '  %%sp.%s = load i32, i32* %%sp.%sp, align 4' % (n, n)]
    flat = ['  %sp.l1 = mul i32 %sp.g2, %sp.ky', '  %sp.l2 = add i32 %sp.l1, %sp.g1',
            '  %sp.l3 = mul i32 %sp.l2, %sp.kx', '  %sp.l4 = add i32 %sp.l3, %sp.g0',
            '  %sp.gl = add i32 %sp.l4, %sp.kb']
    at = next(k for k, l in enumerate(lines) if l.startswith('  %sp.l1 = mul i32 %sp.g2, %sp.gy'))
    if not (lines[at + 1].startswith('  %sp.l2 = ') and lines[at + 2].startswith('  %sp.l3 = ') and
            lines[at + 3].startswith('  %sp.gl = ')):
        raise Unsupported('part B with no group flattening where the split puts it')
    lines[at:at + 4] = key + flat
    return _fed_payload(lines, ptype, lay)


def _fed_payload(lines, ptype, lay):
    """A mesh shader's payload reads made reads of field 0 of the shim's
    payload (%sp.pp, which `lines` define), its type and size set."""
    o = []
    for l in lines:
        if l.startswith('  %sp.n2 = '):
            _load(o, '20', '%sp.nn')
            o.append('  %sp.n2 = add i32 %sp.nn, 0')
            continue
        m = re.match(r'^  (%%[\w.$-]+) = call %s\* @dx\.op\.getMeshPayload\.[\w.$-]+\(i32 170\)' % re.escape(ptype), l)
        if m:
            o.append('  %s = getelementptr inbounds %s, %s* %%sp.pp, i32 0, i32 0' % (m.group(1), PAY, PAY))
            continue
        m = re.match(r'^declare %s\* @dx\.op\.getMeshPayload\.[\w.$-]+\(i32\)(.*)$' % re.escape(ptype), l)
        if m:
            o.append('declare %s* @dx.op.getMeshPayload.struct.sp_pay(i32)%s' % (PAY, m.group(1)))
            continue
        o.append(l)
    if not any(l.startswith('declare %s* @dx.op.getMeshPayload.struct.sp_pay(' % PAY) for l in o):
        # Part B reads the payload only for the key: declared here, readonly.
        am = [re.match(r'^attributes (#\d+) = \{ nounwind readonly \}', l) for l in o]
        am = [m for m in am if m]
        if am:
            attr = am[0].group(1)
        else:
            ids = [int(x) for l in o for x in re.findall(r'^attributes #(\d+) = ', l)]
            attr = '#%d' % (max(ids) + 1 if ids else 0)
            last = max(k for k, l in enumerate(o) if l.startswith('attributes #'))
            o.insert(last + 1, 'attributes %s = { nounwind readonly }' % attr)
        last = max(k for k, l in enumerate(o) if l.startswith('declare '))
        o[last + 1:last + 1] = ['', '; Function Attrs: nounwind readonly',
                                'declare %s* @dx.op.getMeshPayload.struct.sp_pay(i32) %s' % (PAY, attr)]
    # The payload type, after the last type.
    last = max(k for k, l in enumerate(o) if re.match(r'^%[\w.$"<>-]+ = type ', l))
    o.insert(last + 1, '%s = type { %s, [4 x i32] }' % (PAY, ptype))
    text = '\n'.join(o)
    nid, f = _state(text, 9)
    f[4] = 'i32 %d' % (lay.size + 16)
    return _set_node(text, nid, ', '.join(f)), lay.size


_DM = re.compile(r'^  call void @dx\.op\.dispatchMesh\.[\w.$-]+\(i32 173, i32 ([^,]+), i32 ([^,]+), i32 ([^,]+), '
                 r'(%[\w.$-]+) addrspace\(3\)\* (?:nonnull )?(@"[^"]+"|@[\w.$-]+)\)')


def _dispatch_mesh(lines):
    hits = [(k, _DM.match(l)) for k, l in enumerate(lines) if _DM.match(l)]
    if len(hits) != 1:
        raise Unsupported('an amplification shader with %d DispatchMesh calls in front of a RayQuery mesh shader'
                          % len(hits))
    return hits[0]


def as_capture(text):
    """The application's amplification shader as a compute shader over its
    own groups, each DispatchMesh written to the capture buffer instead: at
    16 + a * RB its mesh grid and its payload (header: the grid, x and y)."""
    import split as sp
    text, _ = sp._as_as_cs(_with_resources(text))
    sm66 = _sm66(text)
    fn = _fn(text)
    lines = text.split('\n')
    k, m = _dispatch_mesh(lines)
    ptype = m.group(4)
    lay = Layout(text, ptype)
    g = m.group(5)
    body = lines[fn.index + 1:fn.end_index]
    at = k - fn.index - 1
    o = ['  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)']
    _load(o, '0', '%sp.cx')
    _load(o, '4', '%sp.cy')
    for c in range(3):
        o.append('  %%sp.c%d = call i32 @dx.op.groupId.i32(i32 94, i32 %d)  ; GroupId(component)' % (c, c))
    o += ['  %sp.cf1 = mul i32 %sp.c2, %sp.cy', '  %sp.cf2 = add i32 %sp.cf1, %sp.c1',
          '  %sp.cf3 = mul i32 %sp.cf2, %sp.cx', '  %sp.cf = add i32 %sp.cf3, %sp.c0',
          '  %%sp.cr0 = mul i32 %%sp.cf, %d' % (16 + lay.size), '  %sp.cr = add i32 %sp.cr0, 16']
    for c in range(3):
        o.append('  %%sp.cd%d = add i32 %%sp.cr, %d' % (c, 4 * c))
        _store(o, '%%sp.cd%d' % c, m.group(c + 1))
    for j, (path, scalar, off) in enumerate(lay.leaves):
        o += ['  %%sp.cp%d = getelementptr inbounds %s, %s addrspace(3)* %s, i32 0%s' %
              (j, ptype, ptype, g, (', ' + _path(path)) if path else ''),
              '  %%sp.cv%d = load %s, %s addrspace(3)* %%sp.cp%d, align %d' % (j, scalar, scalar, j,
                                                                               _SCALAR[scalar][1]),
              '  %%sp.co%d = add i32 %%sp.cr, %d' % (j, 16 + off)]
        _word_stores(o, '%%sp.co%d' % j, 'c', j, scalar, '%%sp.cv%d' % j)
    body[at:at + 1] = o
    first = 1 if body and body[0].endswith(':') else 0
    body[first:first] = _handle(sm66)
    return sp._module(text, fn, body, sm66), lay.size


def as_capture_part(text):
    """Part B of a RayQuery amplification shader's split (0.118.0, its query
    not in a loop) as the capture in front of a split RayQuery mesh shader:
    its own scratch buffer moved to u1 and its handle renamed (%sp.sh, at 6.6
    %sp.shb), then the capture of as_capture, which takes u0."""
    import split as sp
    if not re.search(r'^!\d+ = !\{!"as", i32 \d+, i32 \d+\}', text, re.M):
        raise Unsupported('the part after the amplification shader\'s query is not an amplification shader')
    text = sp.scratch_reg(text, 1)
    if re.search(r'%sp\.shb?(?![\w.$-])', text):
        raise Unsupported('the part after the amplification shader\'s query already names %sp.sh')
    text = re.sub(r'%sp\.(hb?)(?![\w.$-])', lambda m: '%sp.s' + m.group(1), text)
    return as_capture(text)


def as_replay(text, K, NT, G):
    """An amplification shader of the shim's over the application's grid:
    each group's captured mesh grid dispatched again, its payload the
    captured one with the key after it (the group's first f, mx, my)."""
    import split as sp
    text = _with_resources(text)
    sm66 = _sm66(text)
    fn = _fn(text)
    lines = text.split('\n')
    k, m = _dispatch_mesh(lines)
    ptype = m.group(4)
    lay = Layout(text, ptype)
    o = ['entry:'] + _handle(sm66)
    _tables(o, K, NT, G)
    _load(o, '%sp.pt', '%sp.cx')
    o.append('  %sp.py = add i32 %sp.pt, 4')
    _load(o, '%sp.py', '%sp.cy')
    for c in range(3):
        o.append('  %%sp.c%d = call i32 @dx.op.groupId.i32(i32 94, i32 %d)  ; GroupId(component)' % (c, c))
    o += ['  %sp.cf1 = mul i32 %sp.c2, %sp.cy', '  %sp.cf2 = add i32 %sp.cf1, %sp.c1',
          '  %sp.cf3 = mul i32 %sp.cf2, %sp.cx', '  %sp.cf = add i32 %sp.cf3, %sp.c0',
          '  %%sp.cr0 = mul i32 %%sp.cf, %d' % (16 + lay.size), '  %sp.cr1 = add i32 %sp.cr0, %sp.pt',
          '  %sp.cr = add i32 %sp.cr1, 16']
    for c, n in enumerate(('mx', 'my', 'mz', 'mb')):
        o.append('  %%sp.rd%d = add i32 %%sp.cr, %d' % (c, 4 * c))
        _load(o, '%%sp.rd%d' % c, '%%sp.%s' % n)
    for j, (path, scalar, off) in enumerate(lay.leaves):
        o.append('  %%sp.ro%d = add i32 %%sp.cr, %d' % (j, 16 + off))
        v = _leaf_words(o, lay, '%%sp.ro%d' % j, 'r', j, scalar)
        o += ['  %%sp.rp%d = getelementptr inbounds %s, %s addrspace(3)* @sp.rpay, i32 0, i32 0%s' %
              (j, PAY, PAY, (', ' + _path(path)) if path else ''),
              '  store %s %s, %s addrspace(3)* %%sp.rp%d, align %d' % (scalar, v, scalar, j, _SCALAR[scalar][1])]
    for c, n in enumerate(('mb', 'mx', 'my')):
        o += ['  %%sp.kp%d = getelementptr inbounds %s, %s addrspace(3)* @sp.rpay, i32 0, i32 1, i32 %d' %
              (c, PAY, PAY, c),
              '  store i32 %%sp.%s, i32 addrspace(3)* %%sp.kp%d, align 4' % (n, c)]
    o += ['  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)',
          '  call void @dx.op.dispatchMesh.struct.sp_pay(i32 173, i32 %%sp.mx, i32 %%sp.my, i32 %%sp.mz, '
          '%s addrspace(3)* @sp.rpay)  ; DispatchMesh(threadGroupCountX,threadGroupCountY,threadGroupCountZ,'
          'payload)' % PAY,
          '  ret void']
    # The type, the global and DispatchMesh's declaration of the shim's payload.
    out = []
    for l in lines:
        dm = re.match(r'^declare void @dx\.op\.dispatchMesh\.[\w.$-]+\(i32, i32, i32, i32, %s addrspace\(3\)\*\)(.*)$'
                      % re.escape(ptype), l)
        if dm:
            l = 'declare void @dx.op.dispatchMesh.struct.sp_pay(i32, i32, i32, i32, %s addrspace(3)*)%s' % (PAY,
                                                                                                         dm.group(1))
        out.append(l)
    last = max(k for k, l in enumerate(out) if re.match(r'^%[\w.$"<>-]+ = type ', l))
    out[last + 1:last + 1] = ['%s = type { %s, [4 x i32] }' % (PAY, ptype), '',
                              '@sp.rpay = internal addrspace(3) global %s undef, align %d' % (PAY, max(4, lay.align))]
    text = '\n'.join(out)
    fn = _fn(text)
    text = sp._module(text, fn, o, sm66)
    nid, f = _state(text, 10)
    f[1] = 'i32 %d' % (lay.size + 16)
    return _set_node(text, nid, ', '.join(f)), lay.size


def _spbar(text):
    """#SPBAR resolved as split._module does: the module's own group of
    noduplicate nounwind, or a new one."""
    if '#SPBAR' not in text:
        return text
    body = 'noduplicate nounwind'
    am = re.search(r'^attributes (#\d+) = \{ %s \}' % body, text, re.M)
    if am:
        return text.replace('#SPBAR', am.group(1))
    ids = [int(x) for x in re.findall(r'^attributes #(\d+) = ', text, re.M)]
    nid = max(ids) + 1 if ids else 0
    ls = text.split('\n')
    last = max(k for k, l in enumerate(ls) if l.startswith('attributes #'))
    ls.insert(last + 1, 'attributes #%d = { %s }' % (nid, body))
    return '\n'.join(ls).replace('#SPBAR', '#%d' % nid)


def as_key(text):
    """An amplification shader in front of a mesh shader with no query,
    before a split RayQuery pixel shader (0.122.0): its DispatchMesh's
    payload copied into the shim's (%struct.sp_pay) with four words after
    it, its own group (x | y << 16, z) and the mesh grid it dispatches (x,
    y), from which ms_askey's mesh shader makes a key unique in the draw.
    A group id is below 65536 on each axis."""
    import split as sp
    from lower import _resolve_attrs
    if not re.search(r'^!\d+ = !\{!"as", i32 \d+, i32 \d+\}', text, re.M):
        raise Unsupported('an amplification shader expected')
    lines = text.split('\n')
    k, m = _dispatch_mesh(lines)
    ptype, g = m.group(4), m.group(5)
    lay = Layout(text, ptype)
    if lay.size + 16 > 16384:
        raise Unsupported('an amplification shader whose payload of %d bytes leaves no room for the key '
                          '(16384 bytes at most)' % lay.size)
    o = ['  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)']
    for j, (path, scalar, off) in enumerate(lay.leaves):
        pp = (', ' + _path(path)) if path else ''
        al = _SCALAR[scalar][1]
        o += ['  %%sp.ap%d = getelementptr inbounds %s, %s addrspace(3)* %s, i32 0%s' % (j, ptype, ptype, g, pp),
              '  %%sp.av%d = load %s, %s addrspace(3)* %%sp.ap%d, align %d' % (j, scalar, scalar, j, al),
              '  %%sp.aq%d = getelementptr inbounds %s, %s addrspace(3)* @sp.kpay, i32 0, i32 0%s' % (j, PAY, PAY, pp),
              '  store %s %%sp.av%d, %s addrspace(3)* %%sp.aq%d, align %d' % (scalar, j, scalar, j, al)]
    for c in range(3):
        o.append('  %%sp.a%d = call i32 @dx.op.groupId.i32(i32 94, i32 %d)  ; GroupId(component)' % (c, c))
    o += ['  %sp.ah = shl i32 %sp.a1, 16', '  %sp.aw = or i32 %sp.a0, %sp.ah']
    for c, v in enumerate(('%sp.aw', '%sp.a2', m.group(1).strip(), m.group(2).strip())):
        o += ['  %%sp.ak%d = getelementptr inbounds %s, %s addrspace(3)* @sp.kpay, i32 0, i32 1, i32 %d'
              % (c, PAY, PAY, c),
              '  store i32 %s, i32 addrspace(3)* %%sp.ak%d, align 4' % (v, c)]
    o += ['  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)',
          '  call void @dx.op.dispatchMesh.struct.sp_pay(i32 173, i32 %s, i32 %s, i32 %s, %s addrspace(3)* @sp.kpay)  '
          '; DispatchMesh(threadGroupCountX,threadGroupCountY,threadGroupCountZ,payload)'
          % (m.group(1).strip(), m.group(2).strip(), m.group(3).strip(), PAY)]
    lines[k:k + 1] = o
    out = []
    for l in lines:
        dm = re.match(r'^declare void @dx\.op\.dispatchMesh\.[\w.$-]+\(i32, i32, i32, i32, %s addrspace\(3\)\*\)(.*)$'
                      % re.escape(ptype), l)
        if dm:
            l = 'declare void @dx.op.dispatchMesh.struct.sp_pay(i32, i32, i32, i32, %s addrspace(3)*)%s' % (PAY,
                                                                                                         dm.group(1))
        out.append(l)
    last = max(k for k, l in enumerate(out) if re.match(r'^%[\w.$"<>-]+ = type ', l))
    out[last + 1:last + 1] = ['%s = type { %s, [4 x i32] }' % (PAY, ptype), '',
                              '@sp.kpay = internal addrspace(3) global %s undef, align %d' % (PAY, max(4, lay.align))]
    sp._declare(out, (('@dx.op.groupId.i32(', 'declare i32 @dx.op.groupId.i32(i32, i32) #RQNONE'),
                      ('@dx.op.barrier(', 'declare void @dx.op.barrier(i32, i32) #SPBAR')))
    text = _resolve_attrs(_spbar('\n'.join(out)))
    nid, f = _state(text, 10)
    f[1] = 'i32 %d' % (lay.size + 16)
    return _set_node(text, nid, ', '.join(f))


def ms_askey(text):
    """A mesh shader with no query behind as_key's amplification shader,
    before a split RayQuery pixel shader (0.122.0): its payload field 0 of
    the shim's, and the key's words made from the four after it: the
    amplification group (x | y << 16, z) and the mesh grid, from which the
    mesh group's place in its amplification group's grid (below 2^22). The
    key ms_key then writes: x | y << 16; z | place << 16; the primitive |
    (place >> 16) << 8 (a primitive index is below 256)."""
    import split as sp
    from lower import _resolve_attrs
    if not re.search(r'^!\d+ = !\{!"ms", i32 \d+, i32 \d+\}', text, re.M):
        raise Unsupported('a mesh shader expected')
    ptype = mesh_payload(text)
    if not ptype:
        pb = declared_payload(text)
        if not pb:
            raise Unsupported('a mesh shader declaring no payload behind an amplification shader (D3D12 refuses '
                              'that pipeline: the payload sizes differ)')
        ptype = UNREAD
        text = with_unread(text, pb)
    lay = Layout(text, ptype)
    lines = text.split('\n')
    fi = next(k for k, l in enumerate(lines) if l.startswith('define void @'))
    at = fi + 1
    if lines[at].endswith(':'):
        at += 1
    new = ['  %%sp.pp = call %s* @dx.op.getMeshPayload.struct.sp_pay(i32 170)  ; GetMeshPayload()' % PAY]
    for c in range(4):
        new += ['  %%sp.kw%dp = getelementptr inbounds %s, %s* %%sp.pp, i32 0, i32 1, i32 %d' % (c, PAY, PAY, c),
                '  %%sp.kw%d = load i32, i32* %%sp.kw%dp, align 4' % (c, c)]
    for c in range(3):
        new.append('  %%sp.g%d = call i32 @dx.op.groupId.i32(i32 94, i32 %d)  ; GroupId(component)' % (c, c))
    new += ['  %sp.l1 = mul i32 %sp.g2, %sp.kw3', '  %sp.l2 = add i32 %sp.l1, %sp.g1',
            '  %sp.l3 = mul i32 %sp.l2, %sp.kw2', '  %sp.l4 = add i32 %sp.l3, %sp.g0',
            '  %sp.kgx = add i32 %sp.kw0, 0', '  %sp.kl = shl i32 %sp.l4, 16',
            '  %sp.kgyz = or i32 %sp.kw1, %sp.kl', '  %sp.kh0 = lshr i32 %sp.l4, 16',
            '  %sp.kh = shl i32 %sp.kh0, 8']
    lines[at:at] = new
    text, _ = _fed_payload(lines, ptype, lay)
    lines = text.split('\n')
    sp._declare(lines, (('@dx.op.groupId.i32(', 'declare i32 @dx.op.groupId.i32(i32, i32) #RQNONE'),))
    return _resolve_attrs('\n'.join(lines))
