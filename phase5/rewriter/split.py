"""A RayQuery compute shader beside groupshared memory, group barriers or wave
ops, split at its query (0.84.0, plan step 5).

A raygen has no thread group and lays its waves out its own way, so such a
shader cannot be hosted as one. It is cut in three compute shaders instead,
run one after another over the same groups:

  A  the shader up to the query. It stores every value the rest needs into
     a scratch buffer, one slot per thread, with a flag saying the thread got
     there (it may have returned first), and, after a barrier, every
     groupshared array part B reads, per group.
  Q  the query alone: an ordinary RayQuery compute shader, which the shim
     lowers as it lowers any. It loads what A left, and stores what B needs.
  B  the shader from where the query's control flow rejoins. Every thread
     copies the groupshared arrays back, a barrier, then a thread that did
     not reach the query returns, and the rest load what they need and go on.

What crosses a cut is one of three kinds. A handle, a system value (thread
and group ids) or a constant buffer read is REBUILT where it is needed: the
same instruction gives the same result in every part, since the groups are
the same and nothing writes a constant buffer during a dispatch. Any other
scalar is STORED and loaded. Anything else (a pointer, an aggregate from a
writable resource, a vector) is refused by name.

The scratch buffer is a RWByteAddressBuffer at u0 in GI_SPACE (shapes from
DXC, phase5/cases/reference/split_scratch_ref.hlsl). Its first three dwords,
which the shim writes, are the dispatch's group counts; then a slot of K
dwords per thread, (group linear index * threads per group + flattened id),
dword 0 the flag; then G dwords per group for the groupshared arrays.

First version: one query region (every query op after the first allocate,
which dominates them), not inside a loop, single entry and single exit: the
nearest block that post-dominates every query op, P, is where it ends, its
phis Q's and the rest B's. Nothing in the region may use groupshared memory,
a barrier or a wave op. Groupshared arrays saved are one-dimensional arrays
of 32-bit scalars, or such scalars.

Runs on NORMALISED text; returns (a, q, b, info) as text.
"""

import re

from dxil import Module, operand_name, split_args
from lower import _resolve_attrs, _is_sm66, _operands, _type_names, HANDLE_TYPE
from rayquery import Unsupported
import asfed

SPACE = 0x7FFF0000
RESRET = '%dx.types.ResRet.i32'
RAB = '%struct.RWByteAddressBuffer'
_QUERY_OPS = set(range(178, 216))
# Rebuilt where needed: handles, system values, constant buffer reads.
_REBUILD_OPS = {57, 59, 160, 216, 217, 218, 93, 94, 95, 96}
_BARRIER = 80
_HDR = 32          # bytes of header: the group counts, the round (0.88.0, at 12), again (at 16)
# A pixel shader (0.91.0, plan step 6): ops only a pixel shader has, which the
# query part, a compute shader, cannot run: inputs, outputs, discard,
# derivatives and what takes them, the sample-rate and quad ops.
_PS_ONLY = {4, 5, 60, 61, 64, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 122, 123, 137, 221}
# What takes a derivative across the quad: a helper lane has no node, so a
# value it loads from one is not its own.
_PS_QUAD = {60, 61, 64, 81, 83, 84, 85, 86, 122, 123}
# Dwords of a node before its fields: x, y, primitive, sample, instance, the
# draw (0.93.0: the command of an indirect draw, which the shim writes to
# header dword 24 before each; SV_PrimitiveID and SV_InstanceID start again
# every command), the emit behind a geometry shader (0.98.0, see gs_key; 0
# without one), next.
_PS_KEY = 8
_TESS_MUL = (40503, 92821, 69069, 1103515245, 134775813, 22695477)
# Pure instructions a pixel shader's later part makes again from its inputs
# rather than loading (0.91.0): what B computes from them a helper lane then
# computes too, so derivatives of them stay right. No division: made again
# it is hoisted, where a zero divisor the original guarded is undefined.
_PURE = ('add ', 'sub ', 'mul ', 'shl ', 'lshr ', 'ashr ', 'and ', 'or ', 'xor ', 'fadd ', 'fsub ',
         'fmul ', 'fdiv ', 'frem ', 'icmp ', 'fcmp ', 'select ', 'zext ', 'sext ', 'trunc ', 'fpext ',
         'fptrunc ', 'fptoui ', 'fptosi ', 'uitofp ', 'sitofp ', 'bitcast ', 'extractvalue ')


def _type_of(instr):
    """The type of the value an instruction defines, as written in the IR."""
    b = instr.body
    cut = b.find(';')
    if cut >= 0:
        b = b[:cut]
    b = b.strip()
    m = re.match(r'^call\s+(?:fast\s+)?(\S+)\s+@', b)
    if m:
        return m.group(1)
    m = re.match(r'^(?:phi|load)\s+(\S+?),?\s', b + ' ')
    if m:
        return m.group(1)
    m = re.match(r'^extractvalue\s+(%[\w.$-]+)\s', b)
    if m:
        suffix = m.group(1).rsplit('.', 1)[-1]
        return {'i32': 'i32', 'f32': 'float', 'f16': 'half', 'i16': 'i16', 'f64': 'double',
                'i64': 'i64', 'i1': 'i1'}.get(suffix)
    if re.match(r'^(?:icmp|fcmp)\s', b):
        return 'i1'
    m = re.match(r'^(?:zext|sext|trunc|uitofp|sitofp|fptoui|fptosi|fpext|fptrunc|bitcast)\s+\S+\s+\S+\s+to\s+(\S+)', b)
    if m:
        return m.group(1)
    m = re.match(r'^select\s+i1\s+[^,]+,\s*(\S+)\s', b)
    if m:
        return m.group(1)
    m = re.match(r'^(?:add|sub|mul|udiv|sdiv|urem|srem|shl|lshr|ashr|and|or|xor|fadd|fsub|fmul|fdiv|frem)'
                 r'(?:\s+(?:nuw|nsw|exact|fast|nnan|ninf|nsz|arcp))*\s+(\S+)\s', b)
    if m:
        return m.group(1)
    return None


_DWORDS = {'i1': 1, 'i16': 1, 'i32': 1, 'half': 1, 'float': 1, 'i64': 2, 'double': 2}
_ALIGN = {'i16': 2, 'half': 2, 'i64': 8, 'double': 8}


def _alloca_shape(instr):
    """(type, elements, element type) of a local variable's alloca: a scalar
    (elements 0) or a one-dimensional array of scalars, as DXC leaves them;
    None for any other."""
    m = re.match(r'^alloca\s+(\[(\d+) x (\w+)\]|(\w+))\s*(?:,|$)', instr.body.strip())
    if not m:
        return None
    if m.group(1).startswith('['):
        n, el = int(m.group(2)), m.group(3)
    else:
        n, el = 0, m.group(4)
    return (m.group(1), n, el) if el in _DWORDS else None


def _postdominators(fn):
    labels = [b.label for b in fn.blocks]
    succ = {b.label: b.successors() for b in fn.blocks}
    exits = [b.label for b in fn.blocks if not succ[b.label]]
    pdom = {l: set(labels) for l in labels}
    for e in exits:
        pdom[e] = {e}
    changed = True
    while changed:
        changed = False
        for l in reversed(labels):
            if l in exits:
                continue
            ss = [pdom[s] for s in succ[l] if s in pdom]
            new = (set.intersection(*ss) if ss else set()) | {l}
            if new != pdom[l]:
                pdom[l] = new
                changed = True
    return pdom


def _reach(fn, start, stop=None):
    """Labels reachable from `start` (included), not passing through `stop`."""
    succ = {b.label: b.successors() for b in fn.blocks}
    seen, stack = {start}, [start]
    while stack:
        cur = stack.pop()
        for s in succ.get(cur, []):
            if s == stop or s in seen:
                continue
            seen.add(s)
            stack.append(s)
    return seen


def _numthreads(text):
    m = re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M)
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    entry = split_args(md[int(m.group(1))])
    props = split_args(md.get(int(entry[4][1:]), '')) if entry[4] != 'null' else []
    for k in range(0, len(props) - 1, 2):
        if props[k] == 'i32 4':
            v = split_args(md[int(props[k + 1][1:])])
            return tuple(int(x.split()[1]) for x in v)
    raise Unsupported('the compute shader declares no numthreads')


_MUTATE = (179, 180, 181, 182, 183)   # TraceRayInline, Proceed, Abort, the two commits
# The committed reads: status, ray t, barycentrics, front face, world to object,
# instance index and id, geometry and primitive index, contribution.
_COMMITTED = (184, 189, 192, 194, 200, 207, 208, 209, 210, 215)


def _end_region(text):
    """Every query op in one block (0.95.0: DXC puts a loop's query in its
    header, which branches out of the loop, so the block after the ops is
    past the whole loop): that block split after its last query op, so the
    region ends there. Tried only where the split would refuse; the text
    unchanged when it does not apply."""
    if 'sp.qe:' in text:
        return text
    m = Module(text)
    fn = m.functions[0]
    qb = [b for b in fn.blocks if any(i.dxop in _QUERY_OPS for i in b.instrs)]
    if len(qb) != 1:
        return text
    b = qb[0]
    last = max(k for k, i in enumerate(b.instrs) if i.dxop in _QUERY_OPS)
    if last + 1 >= len(b.instrs):
        return text
    before, after = {}, {}
    before[b.instrs[last + 1].index] = ['  br label %sp.qe', '', 'sp.qe:']
    for s in b.successors():
        for i in fn.block(s).instrs:
            if i.is_phi:
                after[i.index] = re.sub(r'(,\s*)%s(\s*\])' % re.escape(b.label), r'\g<1>%sp.qe\g<2>',
                                        after.get(i.index, i.line))
    out = []
    for k, l in enumerate(m.lines):
        out += before.get(k, [])
        out.append(after.get(k, l))
    return '\n'.join(out)


def _tighten(text):
    """A barrier, wave op or groupshared access between a query's ops but
    outside its Proceed body (0.89.0): the query's allocation and trace move
    down to just before its next op in their block, and the committed reads
    after its search ends move up to the block where it ends (E, the nearest
    block after every op that changes the query; the state is final there),
    which is then split after them. What sat between lands outside the
    query's region. The text unchanged when nothing moves."""
    m = Module(text)
    fn = m.functions[0]
    lines = m.lines
    pdom = _postdominators(fn)
    dom = fn.dominators()
    block_of = {}
    for b in fn.blocks:
        for i in b.instrs:
            block_of[id(i)] = b
    allocs = [i for b in fn.blocks for i in b.instrs if i.dxop == 178]
    drop, before, after = set(), {}, {}   # line moves: drop, insert before / after a line index
    split_at = []
    for al in allocs:
        h = al.result
        ops = [i for b in fn.blocks for i in b.instrs
               if i.dxop in _QUERY_OPS and (i is al or (len(i.args) > 1 and i.args[1].strip().endswith(' ' + h)))]
        # The allocation and the trace, down to the query's next op in their block.
        for t in [i for i in ops if i.dxop == 179]:
            b = block_of[id(t)]
            k = b.instrs.index(t)
            nxt = next((j for j in b.instrs[k + 1:] if j in ops), None)
            if nxt is None or b.instrs.index(nxt) == k + 1:
                continue
            drop.add(t.index)
            before.setdefault(nxt.index, []).append(t.line)
            if block_of[id(al)] is b and b.instrs.index(al) < k and al.index not in drop:
                drop.add(al.index)
                before[nxt.index].insert(0, al.line)
        # An allocation with nothing of its query after it in its block
        # (0.90.0: a stepped query's search, allocated in the entry): down to
        # just before the query's first trace, which its block dominates.
        ab = block_of[id(al)]
        if al.index not in drop and not any(j in ops for j in ab.instrs[ab.instrs.index(al) + 1:]):
            tr = next((i for i in ops if i.dxop == 179), None)
            if tr is not None and ab.label in dom[block_of[id(tr)].label]:
                drop.add(al.index)
                before.setdefault(tr.index, []).insert(0, al.line)
        # The committed reads after the search, up to where it ends.
        mut = set(block_of[id(i)].label for i in ops if i.dxop in _MUTATE)
        if not mut:
            continue
        cands = set.intersection(*[pdom[l] for l in mut]) - mut
        E = None
        for c in cands:
            if all(o == c or o in pdom[c] for o in cands):
                E = c
        if E is None or any(l in _reach(fn, E) for l in mut):
            continue
        Eb = fn.block(E)
        reads = [i for i in ops if i.dxop not in _MUTATE and i.dxop != 178 and E in dom[block_of[id(i)].label]
                 and i.dxop in _COMMITTED
                 and all('%' not in a for a in i.args[2:])]
        if not reads:
            continue
        first = next(i for i in Eb.instrs if not i.is_phi)
        for r in reads:
            if r is first:
                continue
            drop.add(r.index)
            before.setdefault(first.index, []).append(r.line)
        # E split after them: what follows starts a block of its own.
        rest = [i for i in Eb.instrs if not i.is_phi and i not in reads]
        if rest:
            split_at.append((E, rest[0].index, len(split_at)))
    if not drop and not split_at:
        return text
    renames = {}   # phi incomings from E now come from the new block
    for E, at, n in split_at:
        lab = 'sp.t%d' % n
        before.setdefault(at, []).extend(['  br label %%%s' % lab, '', '%s:' % lab])
        renames[E] = '%' + lab
        for s in fn.block(E).successors():
            for i in fn.block(s).instrs:
                if i.is_phi:
                    after[i.index] = re.sub(r'(,\s*)%s(\s*\])' % re.escape(E), r'\g<1>%s\g<2>' % renames[E],
                                            after.get(i.index, i.line))
    out = []
    for k, l in enumerate(lines):
        out += before.get(k, [])
        if k in drop:
            continue
        out.append(after.get(k, l))
    return '\n'.join(out)


def _pixel(text):
    return re.search(r'^!\d+ = !\{!"ps", i32 \d+, i32 \d+\}', text, re.M) is not None


def _vertex(text):
    return re.search(r'^!\d+ = !\{!"vs", i32 \d+, i32 \d+\}', text, re.M) is not None


def _vs_prepare(text):
    """A vertex shader's key inputs (plan step 6 c): SV_VertexID and
    SV_InstanceID, added past its inputs when it does not read them (system
    values, which nothing before it has to supply). (text, their elements.)
    Its view-id state, which maps inputs to outputs, goes: stale, and
    optional."""
    md, ep, entry = _md(text)
    if entry[2] == 'null':
        raise Unsupported('a vertex shader with no signature')
    sig = split_args(md[int(entry[2][1:])])
    ins = split_args(md[int(sig[0][1:])]) if sig[0] != 'null' else []
    vid = iid = None
    for e in ins:
        f = split_args(md[int(e[1:])])
        if f[3] == 'i8 1':
            vid = int(f[0].split()[1])
        if f[3] == 'i8 2':
            iid = int(f[0].split()[1])
    if vid is None or iid is None:
        nxt = max(md) + 1
        add = ['!%d = !{i32 0}' % nxt, '!%d = !{i32 3, i32 1}' % (nxt + 1)]
        row, ins2, k = _sig_rows(md, ins), list(ins), nxt + 2
        for kind, name in ((1, 'SV_VertexID'), (2, 'SV_InstanceID')):
            if (vid if kind == 1 else iid) is not None:
                continue
            eid = len(ins2)
            add.append('!%d = !{i32 %d, !"%s", i8 5, i8 %d, !%d, i8 0, i32 1, i8 1, i32 %d, i8 0, !%d}'
                       % (k, eid, name, kind, nxt, row, nxt + 1))
            ins2.append('!%d' % k)
            k += 1
            row += 1
            if kind == 1:
                vid = eid
            else:
                iid = eid
        add += ['!%d = !{%s}' % (k, ', '.join(ins2)), '!%d = !{%s}' % (k + 1, ', '.join(['!%d' % k] + sig[1:]))]
        text = _set_node(text, ep, ', '.join(entry[:2] + ['!%d' % (k + 1)] + entry[3:]))
        text = text.rstrip('\n') + '\n' + '\n'.join(add) + '\n'
    text = '\n'.join(l for l in text.split('\n') if not l.startswith('!dx.viewIdState = '))
    return text, vid, iid


def _readnone(text):
    """The dx.op functions the module declares readnone."""
    groups = dict((a, b) for a, b in re.findall(r'^attributes (#\d+) = \{ (.*) \}', text, re.M))
    out = set()
    for name, g in re.findall(r'^declare [^@]*@(dx\.op\.[\w.]+)\([^)]*\) (#\d+)', text, re.M):
        if 'readnone' in groups.get(g, ''):
            out.add(name)
    return out


def _set_node(text, nid, body):
    """Metadata node `nid` given a new body, in place: a node left behind
    naming the function would name one a later pass renames."""
    return '\n'.join('!%d = !{%s}' % (nid, body) if re.match(r'^!%d = ' % nid, l) else l for l in text.split('\n'))


INSTANCE_SEMANTIC = 'DXR_TIER11_INSTANCE'
KEY_SEMANTIC = 'DXR_TIER11_KEY'   # behind a geometry shader (0.98.0): instance, primitive, emit


def _sig_rows(md, elems):
    """The rows a signature's packed elements take."""
    row = 0
    for e in elems:
        f = split_args(md[int(e[1:])])
        start = int(f[8].split()[1])
        if start >= 0:
            row = max(row, start + int(f[6].split()[1]))
    return row


def vs_rows(text):
    """The rows a vertex shader's outputs take (0.92.0): the instance the
    shim adds goes in the first row after them, in both stages."""
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M)
    entry = split_args(md[int(ep.group(1))])
    if entry[2] == 'null':
        return 0
    sig = split_args(md[int(entry[2][1:])])
    return _sig_rows(md, split_args(md[int(sig[1][1:])])) if sig[1] != 'null' else 0


def _ps_prepare_gs(text, gsrows, tess=False):
    """Behind a geometry shader (0.98.0): the key is its DXR_TIER11_KEY (see
    gs_key), added past the pixel shader's inputs and the geometry shader's
    outputs; SV_PrimitiveID is not added (the pixel shader may read it only
    if the geometry shader writes it). (text, SV_Position's element, the
    key's, per sample, its row, behind tessellation (0.99.0) the two
    elements of the triangle's domain points, DXR_TIER11_KEYA and KEYB, in
    the rows after it)."""
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M)
    entry = split_args(md[int(ep.group(1))])
    if entry[2] == 'null':
        raise Unsupported('a pixel shader with no signature')
    sig = split_args(md[int(entry[2][1:])])
    ins = split_args(md[int(sig[0][1:])]) if sig[0] != 'null' else []
    pos = key = row = keya = keyb = None
    per_sample = 'dx.op.sampleIndex' in text or 'dx.op.evalSampleIndex' in text
    for e in ins:
        f = split_args(md[int(e[1:])])
        if f[1] == '!"SV_Position"':
            pos = int(f[0].split()[1])
        if f[1] == '!"%s"' % KEY_SEMANTIC:
            key, row = int(f[0].split()[1]), int(f[8].split()[1])
        if f[1] == '!"%s"' % KEYA_SEMANTIC:
            keya = int(f[0].split()[1])
        if f[1] == '!"%s"' % KEYB_SEMANTIC:
            keyb = int(f[0].split()[1])
        if f[5].split()[1] in ('6', '7'):
            per_sample = True
    if pos is None:
        raise Unsupported('a pixel shader that does not read SV_Position')
    if key is None:
        row = max(_sig_rows(md, ins), gsrows)
        if row > (29 if tess else 31):
            raise Unsupported('a pixel shader whose stages pass 32 rows already')
        nxt = max(md) + 1
        key = len(ins)
        names = [KEY_SEMANTIC] + ([KEYA_SEMANTIC, KEYB_SEMANTIC] if tess else [])
        add = ['!%d = !{i32 0}' % nxt, '!%d = !{i32 3, i32 7}' % (nxt + 1)]
        new = []
        for k, nm in enumerate(names):
            add.append('!%d = !{i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 3, i32 %d, i8 0, !%d}'
                       % (nxt + 2 + k, key + k, nm, nxt, row + k, nxt + 1))
            new.append('!%d' % (nxt + 2 + k))
        if tess:
            keya, keyb = key + 1, key + 2
        m = nxt + 2 + len(names)
        add += ['!%d = !{%s}' % (m, ', '.join(ins + new)),
                '!%d = !{%s}' % (m + 1, ', '.join(['!%d' % m] + sig[1:]))]
        text = _set_node(text, int(ep.group(1)), ', '.join(entry[:2] + ['!%d' % (m + 1)] + entry[3:]))
        text = text.rstrip('\n') + '\n' + '\n'.join(add) + '\n'
    return text, pos, key, per_sample, row, keya, keyb


def _ps_prepare(text, vsrows=0):
    """A pixel shader's key inputs (0.91.0): (text, SV_Position's element,
    SV_PrimitiveID's, the instance's, per sample). SV_PrimitiveID is added
    when the shader does not read it: the rasterizer makes it, so nothing
    before the pixel shader has to. The instance (0.92.0) is a
    nointerpolation input DXR_TIER11_INSTANCE the vertex shader the shim
    rewrites writes (`instance_vs`): SV_PrimitiveID starts again each
    instance. Both go in the first row past the pixel shader's inputs and
    the vertex shader's outputs (`vsrows`), instance then primitive, as DXC
    packs them (shapes from DXC, no geometry shader)."""
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M)
    entry = split_args(md[int(ep.group(1))])
    if entry[2] == 'null':
        raise Unsupported('a pixel shader with no signature')
    sig = split_args(md[int(entry[2][1:])])
    ins = split_args(md[int(sig[0][1:])]) if sig[0] != 'null' else []
    pos = prim = inst = None
    per_sample = 'dx.op.sampleIndex' in text or 'dx.op.evalSampleIndex' in text
    for e in ins:
        f = split_args(md[int(e[1:])])
        name = f[1]
        if name == '!"SV_Position"':
            pos = int(f[0].split()[1])
        if name == '!"SV_PrimitiveID"':
            prim = int(f[0].split()[1])
        if name == '!"%s"' % INSTANCE_SEMANTIC:
            inst, row = int(f[0].split()[1]), int(f[8].split()[1])
        if f[5].split()[1] in ('6', '7'):
            per_sample = True
    if pos is None:
        raise Unsupported('a pixel shader that does not read SV_Position')
    if inst is None:
        row = max(_sig_rows(md, ins), vsrows)
        if row > 31:
            raise Unsupported('a pixel shader whose stages pass 32 rows already')
        nxt = max(md) + 1
        add = ['!%d = !{i32 0}' % nxt, '!%d = !{i32 3, i32 1}' % (nxt + 1)]
        news = []
        inst = len(ins)
        add.append('!%d = !{i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 1, i32 %d, i8 0, !%d}'
                   % (nxt + 2, inst, INSTANCE_SEMANTIC, nxt, row, nxt + 1))
        news.append('!%d' % (nxt + 2))
        if prim is None:
            prim = len(ins) + 1
            add.append('!%d = !{i32 %d, !"SV_PrimitiveID", i8 5, i8 10, !%d, i8 1, i32 1, i8 1, i32 %d, i8 1, !%d}'
                       % (nxt + 3, prim, nxt, row, nxt + 1))
            news.append('!%d' % (nxt + 3))
        add += ['!%d = !{%s}' % (nxt + 4, ', '.join(ins + news)),
                '!%d = !{%s}' % (nxt + 5, ', '.join(['!%d' % (nxt + 4)] + sig[1:]))]
        text = _set_node(text, int(ep.group(1)), ', '.join(entry[:2] + ['!%d' % (nxt + 5)] + entry[3:]))
        text = text.rstrip('\n') + '\n' + '\n'.join(add) + '\n'
    elif prim is None:
        raise Unsupported('a pixel shader with the shim\'s instance input and no SV_PrimitiveID')
    return text, pos, prim, inst, per_sample, row


def in_rows(text):
    """The rows a shader's inputs take (0.98.0)."""
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M)
    entry = split_args(md[int(ep.group(1))])
    if entry[2] == 'null':
        return 0
    sig = split_args(md[int(entry[2][1:])])
    return _sig_rows(md, split_args(md[int(sig[0][1:])])) if sig[0] != 'null' else 0


def _tess_words(tid, nv):
    """A geometry shader's three domain points (0.99.0), from its vertices'
    DXR_TIER11_TESS (element `tid`): u and v of each, zeros past a line's two."""
    o = []
    for v in range(3):
        for c, nm in ((1, 'gu'), (2, 'gv')):
            if v < nv:
                o.append('  %%sp.%s%d = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 %d, i32 %d)  '
                         '; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)' % (nm, v, tid, c, v))
            else:
                o.append('  %%sp.%s%d = add i32 0, 0' % (nm, v))
    return o


def _key_stores(kid, key, tess):
    """The key a geometry shader writes before an emit (0.98.0): KEY at
    element `kid`, behind tessellation (0.99.0) KEYA and KEYB after it."""
    o = []
    rows = [key] + ([('%sp.gu0', '%sp.gv0', '%sp.gu1'), ('%sp.gv1', '%sp.gu2', '%sp.gv2')] if tess else [])
    for e, vals in enumerate(rows):
        for c, v in enumerate(vals):
            o.append('  call void @dx.op.storeOutput.i32(i32 5, i32 %d, i32 0, i8 %d, i32 %s)  '
                     '; StoreOutput(outputSigId,rowIndex,colIndex,value)' % (kid + e, c, v))
    return o


_OV = {'9': ('f32', 'float'), '4': ('i32', 'i32'), '5': ('i32', 'i32'), '8': ('f16', 'half'),
       '2': ('i16', 'i16'), '3': ('i16', 'i16')}


def tess_gs(ds, ps, row_tess, row_key, prim, rot=0, all_outputs=False):
    """The geometry shader the shim adds behind tessellation when there is
    none (0.99.0): a pass-through, one invocation a tessellated triangle (or
    line or point, `prim` 'line' or 'point'), its vertices emitted as one
    strip in the order the pipeline has them without it, so the triangle, its
    winding and its leading vertex stay as they were: input vertex
    (i + n - rot) % n emitted i-th (0.102.0: the 1070 hands a geometry shader
    every tessellated triangle rotated by one, `rot` 1, measured on the device
    by the proxy). It writes what the pixel shader `ps` reads, from the domain
    shader `ds`'s outputs of the same semantic (SV_PrimitiveID, the patch's,
    from its own input), and the key the split reads (DXR_TIER11_KEY at
    `row_key`, KEYA and KEYB after it), the domain shader's DXR_TIER11_TESS at
    `row_tess` its input. With `all_outputs` (0.102.0, stream output declared:
    it may name any of them) also every other output of the domain shader,
    in rows after the key's."""
    dmd, _dep, dentry = _md(ds)
    pmd, _pep, pentry = _md(ps)
    dsig = split_args(dmd[int(dentry[2][1:])])
    douts = split_args(dmd[int(dsig[1][1:])]) if dsig[1] != 'null' else []
    psig = split_args(pmd[int(pentry[2][1:])])
    pins = split_args(pmd[int(psig[0][1:])]) if psig[0] != 'null' else []
    nv = {'line': 2, 'point': 1}.get(prim, 3)
    nodes = []
    memo = {}

    def new(body):
        nid = len(nodes)
        nodes.append('!%d = !{%s}' % (nid, body))
        return nid

    def copy(md, n, src):
        if (src, n) in memo:
            return memo[(src, n)]
        body = re.sub(r'!(\d+)', lambda m: '!%d' % copy(md, int(m.group(1)), src), md[n])
        nid = new(body)
        memo[(src, n)] = nid
        return nid
    vers = re.search(r'^!dx\.version = !\{!(\d+)\}', ds, re.M)
    valv = re.search(r'^!dx\.valver = !\{!(\d+)\}', ds, re.M)
    sm = re.search(r'^!\d+ = !\{!"ds", i32 (\d+), i32 (\d+)\}', ds, re.M)
    n_ver = copy(dmd, int(vers.group(1)), 'd')
    n_val = copy(dmd, int(valv.group(1)), 'd')
    n_sm = new('!"gs", i32 %s, i32 %s' % (sm.group(1), sm.group(2)))
    zero = new('i32 0')
    ins, tid = [], None
    for d in douts:
        f = split_args(dmd[int(d[1:])])
        if f[1] == '!"%s"' % TESS_SEMANTIC:
            tid = int(f[0].split()[1])
        ins.append(copy(dmd, int(d[1:]), 'd'))
    if tid is None:
        raise Unsupported('a domain shader without the shim\'s DXR_TIER11_TESS')
    pid_in = len(ins)
    ins.append(new('i32 %d, !"SV_PrimitiveID", i8 5, i8 10, !%d, i8 0, i32 1, i8 1, i32 -1, i8 -1, null'
                   % (pid_in, zero)))
    outs, copies, pid_out = [], [], None
    for e in pins:
        f = split_args(pmd[int(e[1:])])
        kind = int(f[3].split()[1])
        if kind in (12, 13, 14, 15):
            continue   # made by the rasterizer: sample index, front face, coverage
        if kind not in (0, 3, 4, 5, 6, 7, 10):
            raise Unsupported('a pixel shader behind tessellation reading %s, which a geometry shader cannot write'
                              % f[1])
        oid = len(outs)
        rows, cols = int(f[6].split()[1]), int(f[7].split()[1])
        mask = new('i32 3, i32 %d' % ((1 << cols) - 1))
        sem = copy(pmd, int(f[4][1:]), 'p')
        outs.append(new(', '.join(['i32 %d' % oid, f[1], f[2], f[3], '!%d' % sem] + f[5:10] + ['!%d' % mask])))
        if kind == 10:
            pid_out = oid
            continue
        src = None
        for d in douts:
            g = split_args(dmd[int(d[1:])])
            if g[1] == f[1] and dmd[int(g[4][1:])] == pmd[int(f[4][1:])]:
                src = g
        if src is None:
            raise Unsupported('a pixel shader behind tessellation reading %s, which its domain shader does not '
                              'write' % f[1])
        if int(src[6].split()[1]) < rows or int(src[7].split()[1]) < cols or f[2].split()[1] not in _OV:
            raise Unsupported('a pixel shader behind tessellation reading %s as its domain shader does not '
                              'write it' % f[1])
        copies.append((oid, int(src[0].split()[1]), rows, cols, _OV[f[2].split()[1]]))
    kid = len(outs)
    km = new('i32 3, i32 7')
    for k, nm in enumerate((KEY_SEMANTIC, KEYA_SEMANTIC, KEYB_SEMANTIC)):
        outs.append(new('i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 3, i32 %d, i8 0, !%d'
                        % (kid + k, nm, zero, row_key + k, km)))
    if all_outputs:
        taken = set(c[1] for c in copies)
        row = row_key + 3
        for d in douts:
            g = split_args(dmd[int(d[1:])])
            did = int(g[0].split()[1])
            if did in taken or g[1] == '!"%s"' % TESS_SEMANTIC:
                continue
            kind = int(g[3].split()[1])
            if kind not in (0, 3, 4, 5, 6, 7) or g[2].split()[1] not in _OV:
                raise Unsupported('a domain shader output %s a geometry shader cannot pass on' % g[1])
            oid = len(outs)
            rows, cols = int(g[6].split()[1]), int(g[7].split()[1])
            mask = new('i32 3, i32 %d' % ((1 << cols) - 1))
            sem = copy(dmd, int(g[4][1:]), 'd')
            outs.append(new(', '.join(['i32 %d' % oid, g[1], g[2], g[3], '!%d' % sem] + g[5:8] +
                                      ['i32 %d' % row, g[9], '!%d' % mask])))
            copies.append((oid, did, rows, cols, _OV[g[2].split()[1]]))
            row += rows
    n_in = new(', '.join('!%d' % x for x in ins))
    n_out = new(', '.join('!%d' % x for x in outs))
    n_sig = new('!%d, !%d, null' % (n_in, n_out))
    n_st = new('i32 %d, i32 %d, i32 1, i32 %d, i32 1' % (nv, nv, (1, 3, 5)[nv - 1]))
    n_props = new('i32 0, i64 0, i32 1, !%d' % n_st)
    n_ep = new('void ()* @main, !"main", !%d, null, !%d' % (n_sig, n_props))
    li = '; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)'
    so = '; StoreOutput(outputSigId,rowIndex,colIndex,value)'
    body = ['define void @main() {',
            '  %sp.gp = call i32 @dx.op.primitiveID.i32(i32 108)  ; PrimitiveID()',
            '  %%sp.gi = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 0, i32 0)  %s' % (tid, li)]
    body += _tess_words(tid, nv)
    used = set([('i32', 'i32')])
    for v in range(nv):
        for oid, did, rows, cols, (ov, ty) in copies:
            used.add((ov, ty))
            for r in range(rows):
                for c in range(cols):
                    x = '%%sp.c%d.%d.%d.%d' % (v, oid, r, c)
                    body += ['  %s = call %s @dx.op.loadInput.%s(i32 4, i32 %d, i32 %d, i8 %d, i32 %d)  %s'
                             % (x, ty, ov, did, r, c, (v + nv - rot) % nv, li),
                             '  call void @dx.op.storeOutput.%s(i32 5, i32 %d, i32 %d, i8 %d, %s %s)  %s'
                             % (ov, oid, r, c, ty, x, so)]
        if pid_out is not None:
            body.append('  call void @dx.op.storeOutput.i32(i32 5, i32 %d, i32 0, i8 0, i32 %%sp.gp)  %s'
                        % (pid_out, so))
        body += _key_stores(kid, ('%sp.gi', '%sp.gp', '%d' % v), True)
        body.append('  call void @dx.op.emitStream(i32 97, i8 0)  ; EmitStream(streamId)')
    body += ['  ret void', '}']
    decls = []
    for ov, ty in sorted(used):
        decls += ['', '; Function Attrs: nounwind readnone',
                  'declare %s @dx.op.loadInput.%s(i32, i32, i32, i8, i32) #0' % (ty, ov),
                  '', '; Function Attrs: nounwind',
                  'declare void @dx.op.storeOutput.%s(i32, i32, i32, i8, %s) #1' % (ov, ty)]
    decls += ['', '; Function Attrs: nounwind readnone', 'declare i32 @dx.op.primitiveID.i32(i32) #0',
              '', '; Function Attrs: nounwind', 'declare void @dx.op.emitStream(i32, i8) #1']
    head = [l for l in ds.split('\n') if l.startswith('target ')]
    return '\n'.join(head + [''] + body + decls + ['', 'attributes #0 = { nounwind readnone }',
                                                    'attributes #1 = { nounwind }', '',
                                                    '!dx.version = !{!%d}' % n_ver, '!dx.valver = !{!%d}' % n_val,
                                                    '!dx.shaderModel = !{!%d}' % n_sm,
                                                    '!dx.entryPoints = !{!%d}' % n_ep, ''] + nodes) + '\n'


def gs_key(text, row_in, row_out, tess=False):
    """The geometry shader before a split pixel shader (0.98.0). Its
    primitives overlap at a pixel with one SV_PrimitiveID, and a pixel shader
    behind it can read SV_PrimitiveID only if it writes it, so it writes the
    key: a nointerpolation uint3 DXR_TIER11_KEY at `row_out`, the instance of
    the draw (DXR_TIER11_INSTANCE, which the vertex shader writes at `row_in`,
    of its first vertex), its input SV_PrimitiveID, and its GS instance and
    emit count (instance << 16 | emits so far), written before every emit. A
    triangle's nointerpolation values are its leading vertex's, triangle i of
    a strip's vertex i (measured, WARP and the 1070), so no two of its
    triangles share a key. Behind tessellation (0.99.0, `tess`) the instance
    comes in the domain shader's DXR_TIER11_TESS at `row_in`, and the key goes
    on with the triangle's three domain points in DXR_TIER11_KEYA and KEYB, the
    rows after it: the patch's triangles share its SV_PrimitiveID."""
    if not re.search(r'^!\d+ = !\{!"gs", i32 \d+, i32 \d+\}', text, re.M):
        raise Unsupported('a geometry shader expected')
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M)
    entry = split_args(md[int(ep.group(1))])
    if entry[2] == 'null':
        raise Unsupported('a geometry shader with no signature')
    sig = split_args(md[int(entry[2][1:])])
    ins = split_args(md[int(sig[0][1:])]) if sig[0] != 'null' else []
    outs = split_args(md[int(sig[1][1:])]) if sig[1] != 'null' else []
    # Its state (tag 1 of its properties): input primitive, maximum vertices,
    # active streams, output topology, instances.
    instances, nv = 1, 0
    if entry[4] != 'null':
        props = split_args(md[int(entry[4][1:])])
        for k in range(0, len(props) - 1, 2):
            if props[k] == 'i32 1':
                st = split_args(md[int(props[k + 1][1:])])
                if st[2] != 'i32 1':
                    raise Unsupported('a geometry shader writing a stream other than the first')
                instances = int(st[4].split()[1])
                nv = {'i32 1': 1, 'i32 2': 2, 'i32 3': 3}.get(st[0], 0)
    if tess and not nv:
        raise Unsupported('a geometry shader behind tessellation whose input is not a point, a line or a triangle')
    prim = None
    for e in ins:
        f = split_args(md[int(e[1:])])
        if f[3] == 'i8 10':
            prim = int(f[0].split()[1])
    nxt = max(md) + 1
    add = ['!%d = !{i32 0}' % nxt, '!%d = !{i32 3, i32 1}' % (nxt + 1), '!%d = !{i32 3, i32 7}' % (nxt + 2)]
    iid = len(ins)
    if tess:
        add.append('!%d = !{i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 3, i32 %d, i8 0, !%d}'
                   % (nxt + 3, iid, TESS_SEMANTIC, nxt, row_in, nxt + 2))
    else:
        add.append('!%d = !{i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 1, i32 %d, i8 0, !%d}'
                   % (nxt + 3, iid, INSTANCE_SEMANTIC, nxt, row_in, nxt + 1))
    ins2 = ins + ['!%d' % (nxt + 3)]
    if prim is None:
        add.append('!%d = !{i32 %d, !"SV_PrimitiveID", i8 5, i8 10, !%d, i8 0, i32 1, i8 1, i32 -1, i8 -1, null}'
                   % (nxt + 4, iid + 1, nxt))
        ins2.append('!%d' % (nxt + 4))
    kid = len(outs)
    names = [KEY_SEMANTIC] + ([KEYA_SEMANTIC, KEYB_SEMANTIC] if tess else [])
    new = []
    for k, nm in enumerate(names):
        add.append('!%d = !{i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 3, i32 %d, i8 0, !%d}'
                   % (nxt + 5 + k, kid + k, nm, nxt, row_out + k, nxt + 2))
        new.append('!%d' % (nxt + 5 + k))
    m = nxt + 5 + len(names)
    add += ['!%d = !{%s}' % (m, ', '.join(ins2)),
            '!%d = !{%s}' % (m + 1, ', '.join(outs + new)),
            '!%d = !{%s}' % (m + 2, ', '.join(['!%d' % m, '!%d' % (m + 1)] + sig[2:]))]
    text = _set_node(text, int(ep.group(1)), ', '.join(entry[:2] + ['!%d' % (m + 2)] + entry[3:]))
    lines = [l for l in text.split('\n') if not l.startswith('!dx.viewIdState = ')]
    fi = next(k for k, l in enumerate(lines) if l.startswith('define void @'))
    at = fi + 1
    if lines[at].endswith(':'):
        at += 1
    lines[at:at] = [
        '  %sp.gc = alloca i32, align 4',
        '  store i32 0, i32* %sp.gc, align 4',
        '  %%sp.gi = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 0, i32 0)  '
        '; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)' % iid,
        '  %sp.gp = call i32 @dx.op.primitiveID.i32(i32 108)  ; PrimitiveID()',
        '  %sp.gg = call i32 @dx.op.gsInstanceID.i32(i32 100)  ; GSInstanceID()' if instances > 1
        else '  %sp.gg = add i32 0, 0',
        '  %sp.gh = shl i32 %sp.gg, 16'] + (_tess_words(iid, nv) if tess else [])
    out, n = [], 0
    for l in lines:
        if re.search(r'@dx\.op\.(emitStream|emitThenCutStream)\(i32 (97|99), ', l):
            out += ['  %%sp.gc%d = load i32, i32* %%sp.gc, align 4' % n,
                    '  %%sp.gs%d = or i32 %%sp.gh, %%sp.gc%d' % (n, n)]
            out += _key_stores(kid, ('%sp.gi', '%sp.gp', '%%sp.gs%d' % n), tess)
            out.append(l)
            out += ['  %%sp.gd%d = add i32 %%sp.gc%d, 1' % (n, n), '  store i32 %%sp.gd%d, i32* %%sp.gc, align 4' % n]
            n += 1
            continue
        out.append(l)
    lines = out
    adds = []
    for key, d in (('@dx.op.loadInput.i32(', 'declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #RQNONE'),
                   ('@dx.op.storeOutput.i32(', 'declare void @dx.op.storeOutput.i32(i32, i32, i32, i8, i32) #RQNW'),
                   ('@dx.op.primitiveID.i32(', 'declare i32 @dx.op.primitiveID.i32(i32) #RQNONE'),
                   ('@dx.op.gsInstanceID.i32(', 'declare i32 @dx.op.gsInstanceID.i32(i32) #RQNONE')):
        used = any(key in l and not l.startswith('declare ') for l in lines)
        if used and not any(l.startswith('declare ') and key in l for l in lines):
            adds += ['', '; Function Attrs: ' + _ATTR_TEXT[d.rsplit(' ', 1)[1]], d]
    last = max(k for k, l in enumerate(lines) if l.startswith('declare ') or l == '}')
    lines[last + 1:last + 1] = adds
    return _resolve_attrs('\n'.join(lines).rstrip('\n') + '\n' + '\n'.join(add) + '\n')


def mesh_rows(text):
    """The rows a mesh shader's outputs take at a pixel shader behind it
    (0.108.0): its vertex outputs', then its primitive outputs' (their own
    signature, rows from 0, which the pixel shader sees after the vertex
    rows; measured with DXC). The key goes in the first row after both."""
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M)
    entry = split_args(md[int(ep.group(1))])
    if entry[2] == 'null':
        return 0
    sig = split_args(md[int(entry[2][1:])])
    v = _sig_rows(md, split_args(md[int(sig[1][1:])])) if sig[1] != 'null' else 0
    p = _sig_rows(md, split_args(md[int(sig[2][1:])])) if len(sig) > 2 and sig[2] != 'null' else 0
    return v + p


def ms_key(text, row):
    """The mesh shader before a split pixel shader (0.108.0). A pixel shader
    behind a mesh shader sees one primitive's fragments with no id the
    rasterizer makes (SV_PrimitiveID only if the mesh shader writes it), so
    the mesh shader writes the key: a per-primitive nointerpolation uint3
    DXR_TIER11_KEY, the pixel shader's row `row` (its primitive row that less
    the vertex rows), of every primitive it emits indices for: its group (x,
    and y | z << 16: a group id is below 65536 on each axis) and the
    primitive's index. Written beside each EmitIndices, which every drawn
    primitive has, so the validator's rule that SetMeshOutputCounts dominates
    an output holds for these as it does for that."""
    if not re.search(r'^!\d+ = !\{!"ms", i32 \d+, i32 \d+\}', text, re.M):
        raise Unsupported('a mesh shader expected')
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M)
    entry = split_args(md[int(ep.group(1))])
    if entry[2] == 'null':
        raise Unsupported('a mesh shader with no signature')
    sig = split_args(md[int(entry[2][1:])])
    while len(sig) < 3:
        sig.append('null')
    verts = _sig_rows(md, split_args(md[int(sig[1][1:])])) if sig[1] != 'null' else 0
    prims = split_args(md[int(sig[2][1:])]) if sig[2] != 'null' else []
    prow = row - verts
    if prow < _sig_rows(md, prims) or row > 31:
        raise Unsupported('a mesh shader whose outputs leave no row for the key')
    if not re.search(r'@dx\.op\.emitIndices\(i32 169, ', text):
        raise Unsupported('a mesh shader that emits no indices (it draws nothing, and the key would be written '
                          'nowhere)')
    nxt = max(md) + 1
    kid = len(prims)
    add = ['!%d = !{i32 0}' % nxt, '!%d = !{i32 3, i32 7}' % (nxt + 1),
           '!%d = !{i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 3, i32 %d, i8 0, !%d}'
           % (nxt + 2, kid, KEY_SEMANTIC, nxt, prow, nxt + 1),
           '!%d = !{%s}' % (nxt + 3, ', '.join(prims + ['!%d' % (nxt + 2)]))]
    add.append('!%d = !{%s}' % (nxt + 4, ', '.join(sig[:2] + ['!%d' % (nxt + 3)] + sig[3:])))
    text = _set_node(text, int(ep.group(1)), ', '.join(entry[:2] + ['!%d' % (nxt + 4)] + entry[3:]))
    lines = [l for l in text.split('\n') if not l.startswith('!dx.viewIdState = ')]
    fi = next(k for k, l in enumerate(lines) if l.startswith('define void @'))
    at = fi + 1
    if lines[at].endswith(':'):
        at += 1
    # Behind an amplification shader (0.117.0), the part B (or F) asfed.py
    # makes: mesh groups under different amplification groups share their
    # group ids, so the group is its place in the whole draw, %sp.gl, which
    # its entry block defines from the key.
    fed = [k for k, l in enumerate(lines) if l.startswith('  %sp.gl = add i32 %sp.l4, %sp.kb')]
    # Behind an amplification shader with no query in the mesh shader
    # (0.122.0), asfed.ms_askey's: its entry block defines the key's group
    # words and %sp.kh, the high bits of the mesh group's place, which go
    # beside the primitive.
    askey = any(l.startswith('  %sp.kh = shl i32 %sp.kh0, 8') for l in lines)
    if fed:
        lines[fed[0] + 1:fed[0] + 1] = ['  %sp.kgx = add i32 %sp.gl, 0', '  %sp.kgyz = add i32 0, 0']
    elif askey:
        pass
    else:
        lines[at:at] = [
            '  %sp.kgx = call i32 @dx.op.groupId.i32(i32 94, i32 0)  ; GroupId(component)',
            '  %sp.kgy = call i32 @dx.op.groupId.i32(i32 94, i32 1)  ; GroupId(component)',
            '  %sp.kgz = call i32 @dx.op.groupId.i32(i32 94, i32 2)  ; GroupId(component)',
            '  %sp.kgh = shl i32 %sp.kgz, 16',
            '  %sp.kgyz = or i32 %sp.kgy, %sp.kgh']
    out = []
    nk = 0
    for l in lines:
        out.append(l)
        m = re.search(r'@dx\.op\.emitIndices\(i32 169, ([^,]+),', l)
        if m and l.startswith('  '):
            p = m.group(1).strip()
            pv = p.split()[1]
            if askey:
                out.append('  %%sp.kp%d = or i32 %s, %%sp.kh' % (nk, pv))
                pv = '%%sp.kp%d' % nk
                nk += 1
            for c, v in enumerate(('%sp.kgx', '%sp.kgyz', pv)):
                out.append('  call void @dx.op.storePrimitiveOutput.i32(i32 172, i32 %d, i32 0, i8 %d, i32 %s, %s)  '
                           '; StorePrimitiveOutput(outputSigId,rowIndex,colIndex,value,primitiveIndex)'
                           % (kid, c, v, p))
    lines = out
    adds = []
    for key, d in ((() if fed else (('@dx.op.groupId.i32(', 'declare i32 @dx.op.groupId.i32(i32, i32) #RQNONE'),)) +
                   (('@dx.op.storePrimitiveOutput.i32(',
                     'declare void @dx.op.storePrimitiveOutput.i32(i32, i32, i32, i8, i32, i32) #RQNW'),)):
        if not any(l.startswith('declare ') and key in l for l in lines):
            adds += ['', '; Function Attrs: ' + _ATTR_TEXT[d.rsplit(' ', 1)[1]], d]
    last = max(k for k, l in enumerate(lines) if l.startswith('declare ') or l == '}')
    lines[last + 1:last + 1] = adds
    return _resolve_attrs('\n'.join(lines).rstrip('\n') + '\n' + '\n'.join(add) + '\n')


TESS_SEMANTIC = 'DXR_TIER11_TESS'   # a domain shader's (0.99.0): instance, domain u and v
KEYA_SEMANTIC = 'DXR_TIER11_KEYA'   # behind tessellation (0.99.0): the triangle's domain points
KEYB_SEMANTIC = 'DXR_TIER11_KEYB'


def _md(text):
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M)
    return md, int(ep.group(1)), split_args(md[int(ep.group(1))])


def _entry_name(entry):
    return re.search(r'@("[^"]+"|[\w.$-]+)', entry[0]).group(0)


def _insert_at_entry(lines, fname, new):
    fi = next(k for k, l in enumerate(lines) if l.startswith('define void %s(' % fname))
    at = fi + 1
    if lines[at].endswith(':'):
        at += 1
    lines[at:at] = new


def _declare(lines, decls):
    adds = []
    for key, d in decls:
        used = any(key in l and not l.startswith('declare ') for l in lines)
        if used and not any(l.startswith('declare ') and key in l for l in lines):
            adds += ['', '; Function Attrs: ' + _ATTR_TEXT[d.rsplit(' ', 1)[1]], d]
    last = max(k for k, l in enumerate(lines) if l.startswith('declare ') or l == '}')
    lines[last + 1:last + 1] = adds


def hs_inst(text, row_in, row_out):
    """The hull shader before a split pixel shader (0.99.0): the draw's
    instance through it, read from input control point 0 at `row_in` (the
    vertex shader's DXR_TIER11_INSTANCE) and written to every output control
    point at `row_out`, by its control point phase."""
    if not re.search(r'^!\d+ = !\{!"hs", i32 \d+, i32 \d+\}', text, re.M):
        raise Unsupported('a hull shader expected')
    md, ep, entry = _md(text)
    if entry[2] == 'null':
        raise Unsupported('a hull shader with no signature')
    sig = split_args(md[int(entry[2][1:])])
    ins = split_args(md[int(sig[0][1:])]) if sig[0] != 'null' else []
    outs = split_args(md[int(sig[1][1:])]) if sig[1] != 'null' else []
    nxt = max(md) + 1
    iid, oid = len(ins), len(outs)
    add = ['!%d = !{i32 0}' % nxt, '!%d = !{i32 3, i32 1}' % (nxt + 1),
           '!%d = !{i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 1, i32 %d, i8 0, !%d}'
           % (nxt + 2, iid, INSTANCE_SEMANTIC, nxt, row_in, nxt + 1),
           '!%d = !{i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 1, i32 %d, i8 0, !%d}'
           % (nxt + 3, oid, INSTANCE_SEMANTIC, nxt, row_out, nxt + 1),
           '!%d = !{%s}' % (nxt + 4, ', '.join(ins + ['!%d' % (nxt + 2)])),
           '!%d = !{%s}' % (nxt + 5, ', '.join(outs + ['!%d' % (nxt + 3)])),
           '!%d = !{%s}' % (nxt + 6, ', '.join(['!%d' % (nxt + 4), '!%d' % (nxt + 5)] + sig[2:]))]
    text = _set_node(text, ep, ', '.join(entry[:2] + ['!%d' % (nxt + 6)] + entry[3:]))
    lines = [l for l in text.split('\n') if not l.startswith('!dx.viewIdState = ')]
    _insert_at_entry(lines, _entry_name(entry), [
        '  %%sp.hi = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 0, i32 0)  '
        '; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)' % iid,
        '  call void @dx.op.storeOutput.i32(i32 5, i32 %d, i32 0, i8 0, i32 %%sp.hi)  '
        '; StoreOutput(outputSigId,rowIndex,colIndex,value)' % oid])
    _declare(lines, (('@dx.op.loadInput.i32(', 'declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #RQNONE'),
                     ('@dx.op.storeOutput.i32(', 'declare void @dx.op.storeOutput.i32(i32, i32, i32, i8, i32) #RQNW')))
    return _resolve_attrs('\n'.join(lines).rstrip('\n') + '\n' + '\n'.join(add) + '\n')


def ds_tess(text, row_in, row_out):
    """The domain shader before a split pixel shader (0.99.0): it writes a
    uint3 DXR_TIER11_TESS at `row_out`, the draw's instance (control point
    0's, the hull shader's at `row_in`) and its domain location's u and v as
    bits. Every triangle of a patch has the patch's SV_PrimitiveID; its three
    domain points tell it from the others (two triangles of one patch never
    share all three), and (u, v) gives a point in every domain."""
    if not re.search(r'^!\d+ = !\{!"ds", i32 \d+, i32 \d+\}', text, re.M):
        raise Unsupported('a domain shader expected')
    md, ep, entry = _md(text)
    if entry[2] == 'null':
        raise Unsupported('a domain shader with no signature')
    sig = split_args(md[int(entry[2][1:])])
    ins = split_args(md[int(sig[0][1:])]) if sig[0] != 'null' else []
    outs = split_args(md[int(sig[1][1:])]) if sig[1] != 'null' else []
    nxt = max(md) + 1
    iid, oid = len(ins), len(outs)
    add = ['!%d = !{i32 0}' % nxt, '!%d = !{i32 3, i32 1}' % (nxt + 1), '!%d = !{i32 3, i32 7}' % (nxt + 2),
           '!%d = !{i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 1, i32 %d, i8 0, !%d}'
           % (nxt + 3, iid, INSTANCE_SEMANTIC, nxt, row_in, nxt + 1),
           '!%d = !{i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 3, i32 %d, i8 0, !%d}'
           % (nxt + 4, oid, TESS_SEMANTIC, nxt, row_out, nxt + 2),
           '!%d = !{%s}' % (nxt + 5, ', '.join(ins + ['!%d' % (nxt + 3)])),
           '!%d = !{%s}' % (nxt + 6, ', '.join(outs + ['!%d' % (nxt + 4)])),
           '!%d = !{%s}' % (nxt + 7, ', '.join(['!%d' % (nxt + 5), '!%d' % (nxt + 6)] + sig[2:]))]
    text = _set_node(text, ep, ', '.join(entry[:2] + ['!%d' % (nxt + 7)] + entry[3:]))
    lines = [l for l in text.split('\n') if not l.startswith('!dx.viewIdState = ')]
    so = '; StoreOutput(outputSigId,rowIndex,colIndex,value)'
    _insert_at_entry(lines, _entry_name(entry), [
        '  %%sp.ti = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 0, i32 0)  '
        '; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)' % iid,
        '  %sp.tu0 = call float @dx.op.domainLocation.f32(i32 105, i8 0)  ; DomainLocation(component)',
        '  %sp.tv0 = call float @dx.op.domainLocation.f32(i32 105, i8 1)  ; DomainLocation(component)',
        '  %sp.tu = bitcast float %sp.tu0 to i32', '  %sp.tv = bitcast float %sp.tv0 to i32',
        '  call void @dx.op.storeOutput.i32(i32 5, i32 %d, i32 0, i8 0, i32 %%sp.ti)  %s' % (oid, so),
        '  call void @dx.op.storeOutput.i32(i32 5, i32 %d, i32 0, i8 1, i32 %%sp.tu)  %s' % (oid, so),
        '  call void @dx.op.storeOutput.i32(i32 5, i32 %d, i32 0, i8 2, i32 %%sp.tv)  %s' % (oid, so)])
    _declare(lines, (('@dx.op.loadInput.i32(', 'declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #RQNONE'),
                     ('@dx.op.storeOutput.i32(', 'declare void @dx.op.storeOutput.i32(i32, i32, i32, i8, i32) #RQNW'),
                     ('@dx.op.domainLocation.f32(', 'declare float @dx.op.domainLocation.f32(i32, i8) #RQNONE')))
    return _resolve_attrs('\n'.join(lines).rstrip('\n') + '\n' + '\n'.join(add) + '\n')


def instance_vs(text, row):
    """The vertex shader before a split pixel shader (0.92.0), writing its
    SV_InstanceID (added to its inputs when it does not read it) to a
    nointerpolation output DXR_TIER11_INSTANCE at `row`, the row the pixel
    shader's parts read it from: the key of an invocation needs its
    instance, which nothing in a pixel shader gives."""
    if not re.search(r'^!\d+ = !\{!"vs", i32 \d+, i32 \d+\}', text, re.M):
        raise Unsupported('a pixel shader split after a stage that is not a vertex shader')
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M)
    entry = split_args(md[int(ep.group(1))])
    if entry[2] == 'null':
        raise Unsupported('a vertex shader with no signature')
    sig = split_args(md[int(entry[2][1:])])
    ins = split_args(md[int(sig[0][1:])]) if sig[0] != 'null' else []
    outs = split_args(md[int(sig[1][1:])]) if sig[1] != 'null' else []
    iid = None
    for e in ins:
        f = split_args(md[int(e[1:])])
        if f[3] == 'i8 2':
            iid = int(f[0].split()[1])
    nxt = max(md) + 1
    add = ['!%d = !{i32 0}' % nxt, '!%d = !{i32 3, i32 1}' % (nxt + 1)]
    ins2 = ins
    if iid is None:
        iid = len(ins)
        add.append('!%d = !{i32 %d, !"SV_InstanceID", i8 5, i8 2, !%d, i8 0, i32 1, i8 1, i32 %d, i8 0, !%d}'
                   % (nxt + 2, iid, nxt, _sig_rows(md, ins), nxt + 1))
        ins2 = ins + ['!%d' % (nxt + 2)]
    oid = len(outs)
    add += ['!%d = !{i32 %d, !"%s", i8 5, i8 0, !%d, i8 1, i32 1, i8 1, i32 %d, i8 0, !%d}'
            % (nxt + 3, oid, INSTANCE_SEMANTIC, nxt, row, nxt + 1),
            '!%d = !{%s}' % (nxt + 4, ', '.join(ins2)),
            '!%d = !{%s}' % (nxt + 5, ', '.join(outs + ['!%d' % (nxt + 3)])),
            '!%d = !{%s}' % (nxt + 6, ', '.join(['!%d' % (nxt + 4), '!%d' % (nxt + 5)] + sig[2:]))]
    text = _set_node(text, int(ep.group(1)), ', '.join(entry[:2] + ['!%d' % (nxt + 6)] + entry[3:]))
    # The dependence of outputs on inputs: stale now, and optional.
    lines = [l for l in text.split('\n') if not l.startswith('!dx.viewIdState = ')]
    fi = next(k for k, l in enumerate(lines) if l.startswith('define void @'))
    at = fi + 1
    if lines[at].endswith(':'):
        at += 1
    lines[at:at] = ['  %%sp.vi = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 0, i32 undef)  '
                    '; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)' % iid,
                    '  call void @dx.op.storeOutput.i32(i32 5, i32 %d, i32 0, i8 0, i32 %%sp.vi)  '
                    '; StoreOutput(outputSigId,rowIndex,colIndex,value)' % oid]
    adds = []
    for key, d in (('@dx.op.loadInput.i32(', 'declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #RQNONE'),
                   ('@dx.op.storeOutput.i32(', 'declare void @dx.op.storeOutput.i32(i32, i32, i32, i8, i32) #RQNW')):
        if not any(l.startswith('declare ') and key in l for l in lines):
            adds += ['', '; Function Attrs: ' + _ATTR_TEXT[d.rsplit(' ', 1)[1]], d]
    last = max(k for k, l in enumerate(lines) if l.startswith('declare ') or l == '}')
    lines[last + 1:last + 1] = adds
    text = '\n'.join(lines)
    return _resolve_attrs(text.rstrip('\n') + '\n' + '\n'.join(add) + '\n')


# dx.op stores, atomics and counter updates: what a stage writes to a UAV
# (0.103.0): textureStore, bufferStore, bufferUpdateCounter, atomicBinOp,
# atomicCompareExchange, rawBufferStore, textureStoreSample.
_UAV_WRITES = (67, 69, 70, 78, 79, 140, 225)


def quiet_stage(text):
    """A geometry or hull shader for a split pixel shader's passes before
    its last (0.103.0): the same with every UAV write removed. Those stages
    run a fixed number of times, so an application's writes there (a count,
    an append) must happen once, in the last pass, which keeps them. A write
    whose result the stage uses is refused: without it the stage would not
    emit what it does in the last pass. Declarations left unused go too."""
    lines = text.split('\n')
    out, removed = [], 0
    for i, l in enumerate(lines):
        m = re.search(r'@dx\.op\.[\w.]+\(i32 (\d+)[,)]', l)
        if l.startswith('  ') and ' call ' in l and m and int(m.group(1)) in _UAV_WRITES:
            r = re.match(r'^  (%[\w.]+) = ', l)
            if r:
                # Within its own function: a hull shader's two number apart.
                lo = max([k for k in range(i) if lines[k].startswith('define ')] or [0])
                hi = next((k for k in range(i, len(lines)) if lines[k] == '}'), len(lines))
                use = re.compile(re.escape(r.group(1)) + r'(?![\w.])')
                if any(use.search(lines[k]) for k in range(lo, hi) if k != i):
                    raise Unsupported('a stage before a split pixel shader that uses the result of a UAV write '
                                      '(dx.op %s)' % m.group(1))
            removed += 1
            continue
        out.append(l)
    if not removed:
        return text
    body = '\n'.join(out)
    final = []
    for l in out:
        d = re.match(r'^declare .*?(@dx\.op\.[\w.]+)\(', l)
        if d and body.count(d.group(1) + '(') == 1:
            if final and final[-1].startswith('; Function Attrs:'):
                final.pop()
            continue
        final.append(l)
    return '\n'.join(final)


def scratch_reg(text, reg):
    """A split part's scratch buffer (its node pool) at u`reg` in SPACE
    instead of u0: a RayQuery vertex shader's parts beside a RayQuery pixel
    shader's (0.101.0), whose passes have both pools bound at once. The
    handle (%sp.h, or %sp.hb at 6.6) and the resource record move together."""
    lines = text.split('\n')
    handles = records = 0
    bind_old = '%%dx.types.ResBind { i32 0, i32 0, i32 %d, i8 1 }, i32 0, i1 false)' % SPACE
    bind_new = '%%dx.types.ResBind { i32 %d, i32 %d, i32 %d, i8 1 }, i32 %d, i1 false)' % (reg, reg, SPACE, reg)
    rec_old = '%s* undef, !"", i32 %d, i32 0, i32 1, i32 11, ' % (RAB, SPACE)
    rec_new = '%s* undef, !"", i32 %d, i32 %d, i32 1, i32 11, ' % (RAB, SPACE, reg)
    for i, l in enumerate(lines):
        if l.startswith('  %sp.hb = call ') and bind_old in l:
            lines[i] = l.replace(bind_old, bind_new)
            handles += 1
        elif l.startswith('  %sp.h = call ') and '@dx.op.createHandle(i32 57, i8 1, i32 ' in l:
            m = re.match(r'^(  %sp\.h = call \S+ @dx\.op\.createHandle\(i32 57, i8 1, i32 \d+), i32 0, i1 false\)(.*)$', l)
            if not m:
                raise Unsupported('the scratch buffer\'s handle has a shape the register move does not know')
            lines[i] = '%s, i32 %d, i1 false)%s' % (m.group(1), reg, m.group(2))
            handles += 1
        elif l.startswith('!') and rec_old in l:
            lines[i] = l.replace(rec_old, rec_new)
            records += 1
    if handles != 1 or records != 1:
        raise Unsupported('the scratch buffer was not found once (%d handles, %d records) to move it to u%d'
                          % (handles, records, reg))
    return '\n'.join(lines)


def _ps_entry(text, outputs, cs_props=None):
    """A pixel shader part's entry: without its outputs (A), or as a compute
    shader (Q): no signature, numthreads(64, 1, 1), the shader model cs."""
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M)
    entry = split_args(md[int(ep.group(1))])
    nxt = max(md) + 1
    add = []
    if cs_props is not None:
        flags = '0'
        if entry[4] != 'null':
            fm = re.search(r'i32 0, i64 (-?\d+)', md[int(entry[4][1:])])
            flags = fm.group(1) if fm else '0'
        # The properties in place too, so the one node carrying the flags is
        # the one the validator's correction finds.
        props = int(entry[4][1:]) if entry[4] != 'null' else nxt + 1
        add = ['!%d = !{i32 64, i32 1, i32 1}' % nxt]
        if entry[4] != 'null':
            text = _set_node(text, props, 'i32 0, i64 %s, i32 4, !%d' % (flags, nxt))
        else:
            add.append('!%d = !{i32 0, i64 %s, i32 4, !%d}' % (props, flags, nxt))
        text = re.sub(r'^(!\d+ = !\{!)"(?:ps|vs)"(, i32 \d+, i32 \d+\})', r'\1"cs"\2', text, flags=re.M)
        # The entry node itself, in place: a node left naming the function
        # would name one the lowering renames.
        text = _set_node(text, int(ep.group(1)), ', '.join(entry[:2] + ['null', entry[3], '!%d' % props]))
        text = '\n'.join(l for l in text.split('\n') if not l.startswith('!dx.viewIdState = '))
        return text.rstrip('\n') + '\n' + '\n'.join(add) + '\n'
    elif not outputs:
        sig = split_args(md[int(entry[2][1:])])
        add = ['!%d = !{%s}' % (nxt, ', '.join([sig[0], 'null'] + sig[2:]))]
        text = _set_node(text, int(ep.group(1)), ', '.join(entry[:2] + ['!%d' % nxt] + entry[3:]))
    else:
        return text
    return text.rstrip('\n') + '\n' + '\n'.join(add) + '\n'


_CONST_INPUT = re.compile(r'@dx\.op\.loadInput\.\w+\(i32 4, i32 \d+, i32 \d+, i8 \d+, i32 undef\)')


def _hoist_inputs(text, names):
    """A draw stage's loads of its inputs at constant places (`names`, their
    results) moved to the start of its function (0.101.0): pure, so legal
    anywhere, and so out of the query region, which runs in compute. DXC at
    6.6 puts some between the trace and the committed reads."""
    lines = text.split('\n')
    moved, rest = [], []
    for l in lines:
        m = re.match(r'^  (%[\w.]+) = call ', l)
        if m and m.group(1) in names and _CONST_INPUT.search(l):
            moved.append(l)
        else:
            rest.append(l)
    fi = next((k for k, l in enumerate(rest) if l.startswith('define void @')), None)
    if fi is None or len(moved) != len(names):
        return text
    at = fi + 1
    if at < len(rest) and rest[at] and rest[at].endswith(':'):
        at += 1
    rest[at:at] = moved
    return '\n'.join(rest)


# Mesh shader ops (0.104.0): setMeshOutputCounts, emitIndices, getMeshPayload,
# storeVertexOutput, storePrimitiveOutput.
_MESH_OPS = (168, 169, 170, 171, 172)


def _mesh(text):
    return re.search(r'^!\d+ = !\{!"ms", i32 \d+, i32 \d+\}', text, re.M) is not None


def _ms_as_cs(text):
    """A mesh shader as the compute shader it is to the split (0.104.0): the
    shader model cs, no signature, its mesh state's numthreads as tag 4, no
    view id state. With what part B needs to be a mesh shader again."""
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = int(re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M).group(1))
    entry = split_args(md[ep])
    if entry[4] == 'null':
        raise Unsupported('a mesh shader with no properties')
    pid = int(entry[4][1:])
    props = split_args(md[pid])
    k = next((k for k in range(0, len(props) - 1, 2) if props[k] == 'i32 9'), None)
    if k is None:
        raise Unsupported('a mesh shader with no mesh state')
    mesh_ref = props[k + 1]
    nt_ref = split_args(md[int(mesh_ref[1:])])[0]
    text = _set_node(text, pid, ', '.join(props[:k] + ['i32 4', nt_ref] + props[k + 2:]))
    text = _set_node(text, ep, ', '.join(entry[:2] + ['null'] + entry[3:]))
    lines = text.split('\n')
    view = [l for l in lines if l.startswith('!dx.viewIdState = ')]
    text = '\n'.join(l for l in lines if not l.startswith('!dx.viewIdState = '))
    text = re.sub(r'^(!\d+ = !\{!)"ms"(, i32 \d+, i32 \d+\})', r'\1"cs"\2', text, flags=re.M)
    return text, (entry[2], mesh_ref, nt_ref, view[0] if view else None)


def _sink_mesh_ops(text):
    """A mesh shader's ops before its query's exit P moved to P (0.104.0:
    SetMeshOutputCounts; 0.105.0: its outputs, vertex and primitive stores
    and EmitIndices), since what runs before P runs in compute. None reads
    the query, and a mesh shader cannot read its outputs back, so only the
    paths matter. One whose block dominates P and is post-dominated by it
    moves as it is: P is on exactly its paths. One in the arm of an if-then
    whose join dominates P (and is post-dominated by it) moves under a flag,
    set by a phi at the join, its operands from the arm phis there too, and
    runs at P where the flag is set. Order kept. Elsewhere refused by name."""
    m = Module(text)
    fn = m.functions[0]
    qblocks, S = [], None
    for b in fn.blocks:
        for i in b.instrs:
            if i.dxop in _QUERY_OPS:
                S = S or b
                if b.label not in qblocks:
                    qblocks.append(b.label)
    if S is None:
        return text
    pdom = _postdominators(fn)
    cands = set.intersection(*[pdom[l] for l in qblocks]) - set(qblocks)
    P = None
    for c in cands:
        if all(o == c or o in pdom[c] for o in cands):
            P = c
    if P is None:
        return text   # the split refuses it by name
    if S.label in _reach(fn, P):
        return text   # the query in a loop (0.106.0): logged for part F instead
    after = _reach(fn, P)
    dom = fn.dominators()
    preds = fn.preds()
    plan = []
    for b in fn.blocks:
        if b.label in after:
            continue
        for i in b.instrs:
            if i.dxop not in (168, 169, 171, 172):
                continue
            if b.label in dom[P] and P in pdom[b.label]:
                plan.append((i.index, None))
                continue
            if i.dxop == 168:
                raise Unsupported('a mesh shader\'s SetMeshOutputCounts on a path its query\'s exit is not on')
            # The arm of an if-then holding it: entered at E from B0, which
            # branches to E or the join J; left through Y, J's other
            # predecessor; every block of it dominated by E, and every path
            # from E to J through this op's block.
            cond = None
            for e in fn.blocks:
                E = e.label
                if E not in dom[b.label] or len(preds[E]) != 1:
                    continue
                B0 = preds[E][0]
                s0 = fn.block(B0).successors()
                if len(s0) != 2 or E not in s0:
                    continue
                J = s0[1] if s0[0] == E else s0[0]
                if J == E or len(preds[J]) != 2 or B0 not in preds[J]:
                    continue
                Y = preds[J][1] if preds[J][0] == B0 else preds[J][0]
                arm = _reach(fn, E, J)
                if (Y not in arm or any(E not in dom[l] for l in arm) or
                        (b.label != E and J in _reach(fn, E, b.label)) or J not in dom[P] or P not in pdom[J]):
                    continue
                cond = (fn.block(Y), B0, J, arm)
                break
            if cond is None:
                raise Unsupported('a mesh output before its query on a path its exit is not on (the next part '
                                  'of plan step 6)')
            plan.append((i.index, cond))
    if not plan:
        return text
    lines = text.split('\n')
    entry_label = False

    def lab(l):
        return l if l is not None else '%bb0'

    def at_block(label):
        blk = fn.block(label)
        at = blk.index if blk.index >= 0 else fn.index
        for i in blk.instrs:
            if i.is_phi:
                at = max(at, i.index)
        return at
    insert, delete, chain, k = {}, set(), [], 0
    for idx, cond in sorted(plan, key=lambda x: x[0]):
        line = lines[idx]
        delete.add(idx)
        if cond is None:
            chain.append(line)
            continue
        y, B0, J, arm = cond
        if B0 is None:
            if fn.block('%bb0') is not None:
                raise Unsupported('a mesh output before its query behind an entry block it cannot name')
            entry_label = True
        call = re.match(r'^(\s*call void @[\w.$]+\()(.*?)(\)(?:\s*;.*)?)$', line)
        if not call:
            raise Unsupported('a mesh output of a shape the move does not know')
        defs = set(i.result for l in arm for i in fn.block(l).instrs if i.result)
        phis = ['  %%sp.mf%d = phi i1 [ true, %s ], [ false, %s ]' % (k, lab(y.label), lab(B0))]
        new = []
        for j, arg in enumerate(split_args(call.group(2))):
            ty, v = arg.rsplit(' ', 1)
            if v in defs:
                name = '%%sp.mv%d.%d' % (k, j)
                phis.append('  %s = phi %s [ %s, %s ], [ undef, %s ]' % (name, ty, v, lab(y.label), lab(B0)))
                new.append('%s %s' % (ty, name))
            else:
                new.append(arg)
        insert.setdefault(at_block(J), []).extend(phis)
        chain += ['  br i1 %%sp.mf%d, label %%sp.mr%d, label %%sp.mj%d' % (k, k, k), '', 'sp.mr%d:' % k,
                  call.group(1) + ', '.join(new) + call.group(3), '  br label %%sp.mj%d' % k, '', 'sp.mj%d:' % k]
        k += 1
    insert.setdefault(at_block(P), []).extend(chain)
    # P's successors now come from its last part.
    renamed = set()
    if k:
        last = '%%sp.mj%d' % (k - 1)
        for sname in fn.block(P).successors():
            blk = fn.block(sname)
            renamed.add(blk.index)
            renamed.update(i.index for i in blk.instrs if i.is_phi)
    out = []
    for n, l in enumerate(lines):
        if n not in delete:
            if n in renamed:
                if ';' in l and l.split(';', 1)[0].rstrip().endswith(':'):
                    head, tail = l.split(';', 1)
                    l = head + ';' + re.sub(re.escape(P) + r'(?![\w.])', last, tail)
                else:
                    l = re.sub(r', ' + re.escape(P) + r' \]', ', %s ]' % last, l)
            out.append(l)
        if n == fn.index and entry_label:
            out.append('bb0:')
        if n in insert:
            out.extend(insert[n])
    return '\n'.join(out)


def _amp(text):
    return re.search(r'^!\d+ = !\{!"as", i32 \d+, i32 \d+\}', text, re.M) is not None


def _as_as_cs(text):
    """An amplification shader as the compute shader it is to the split
    (0.110.0), as a mesh shader is: the shader model cs, its amplification
    state's numthreads (tag 10: numthreads, payload bytes) as tag 4. With what
    part B needs to be an amplification shader again."""
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = int(re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M).group(1))
    entry = split_args(md[ep])
    if entry[4] == 'null':
        raise Unsupported('an amplification shader with no properties')
    pid = int(entry[4][1:])
    props = split_args(md[pid])
    k = next((k for k in range(0, len(props) - 1, 2) if props[k] == 'i32 10'), None)
    if k is None:
        raise Unsupported('an amplification shader with no amplification state')
    amp_ref = props[k + 1]
    nt_ref = split_args(md[int(amp_ref[1:])])[0]
    text = _set_node(text, pid, ', '.join(props[:k] + ['i32 4', nt_ref] + props[k + 2:]))
    text = re.sub(r'^(!\d+ = !\{!)"as"(, i32 \d+, i32 \d+\})', r'\1"cs"\2', text, flags=re.M)
    return text, (amp_ref, nt_ref)


def _cs_as_as(text, back):
    """Part B of an amplification shader's split an amplification shader
    again (0.110.0)."""
    amp_ref, nt_ref = back
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = int(re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M).group(1))
    entry = split_args(md[ep])
    pid = int(entry[4][1:])
    props = split_args(md[pid])
    k = next((k for k in range(0, len(props) - 1, 2) if props[k] == 'i32 4' and props[k + 1] == nt_ref), None)
    if k is None:
        raise Unsupported('the amplification shader\'s part after its query lost its numthreads')
    text = _set_node(text, pid, ', '.join(props[:k] + ['i32 10', amp_ref] + props[k + 2:]))
    # Every thread of an amplification shader runs DispatchMesh (the
    # validator wants it to dominate every exit), so none leaves before the
    # query and B's path for a thread that did never runs; it would be an exit
    # DispatchMesh does not dominate.
    text = text.replace('br i1 %sp.alc, label %sp.bgo, label %sp.bret\n\nsp.bret:\n  ret void\n', 'br label %sp.bgo\n')
    return re.sub(r'^(!\d+ = !\{!)"cs"(, i32 \d+, i32 \d+\})', r'\1"as"\2', text, flags=re.M)


def _cs_as_ms(text, back):
    """Part B of a mesh shader's split a mesh shader again (0.104.0)."""
    sig, mesh_ref, nt_ref, view = back
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    ep = int(re.search(r'^!dx\.entryPoints = !\{!(\d+)\}', text, re.M).group(1))
    entry = split_args(md[ep])
    pid = int(entry[4][1:])
    props = split_args(md[pid])
    k = next((k for k in range(0, len(props) - 1, 2) if props[k] == 'i32 4' and props[k + 1] == nt_ref), None)
    if k is None:
        raise Unsupported('the mesh shader\'s part after its query lost its numthreads')
    text = _set_node(text, pid, ', '.join(props[:k] + ['i32 9', mesh_ref] + props[k + 2:]))
    text = _set_node(text, ep, ', '.join(entry[:2] + [sig] + entry[3:]))
    text = re.sub(r'^(!\d+ = !\{!)"cs"(, i32 \d+, i32 \d+\})', r'\1"ms"\2', text, flags=re.M)
    if view:
        lines = text.split('\n')
        at = next(i for i, l in enumerate(lines) if l.startswith('!dx.entryPoints = '))
        lines.insert(at, view)
        text = '\n'.join(lines)
    return text


def split(text, tightened=False, vsrows=0, gs=False, tess=False):
    if _amp(text):
        # An amplification shader (0.110.0): split as the compute shader it
        # is, A and Q compute shaders over the same groups, B the
        # amplification shader again, its payload a groupshared struct (saved
        # across the query a field at a time when A writes it).
        cs, back = _as_as_cs(text)
        a, q, b, info = split(cs, tightened, vsrows, gs, tess)
        if info.get('loop'):
            # Its query in a loop (0.111.0): A, Q and B compute shaders in
            # rounds, DispatchMesh logged; part F, the amplification shader,
            # copies the payload back in and calls it.
            for part in (a, q, b):
                if re.search(r'@dx\.op\.[\w.]+\(i32 173,', part):
                    raise Unsupported('an amplification shader\'s DispatchMesh inside its query region, which runs '
                                      'in compute')
            if 'f' not in info:
                raise Unsupported('an amplification shader with its query in a loop and no DispatchMesh')
            info['mesh'] = True
            info['amp'] = True
            info['f'] = _cs_as_as(info['f'], back)
            return a, q, b, info
        for part in (a, q):
            if re.search(r'@dx\.op\.[\w.]+\(i32 173,', part):
                raise Unsupported('an amplification shader\'s DispatchMesh before its query')
        info['mesh'] = True
        info['amp'] = True
        return a, q, _cs_as_as(b, back), info
    if _mesh(text):
        # A mesh shader (0.104.0): split as the compute shader it is, A and Q
        # compute shaders over the same groups, B the mesh shader again,
        # resuming from its thread's node as a compute shader's B does.
        cs, back = _ms_as_cs(text)
        cs = _sink_mesh_ops(cs)
        a, q, b, info = split(cs, tightened, vsrows, gs, tess)
        ptype = asfed.mesh_payload(cs)
        if not ptype:
            # A payload it declares and never reads (0.116.0): behind an
            # amplification shader all the same.
            pb = asfed.declared_payload(text)
            if pb:
                ptype = asfed.UNREAD
                a, q, b = (asfed.with_unread(t, pb) for t in (a, q, b))
                if 'f' in info:
                    info['f'] = asfed.with_unread(info['f'], pb)
        if info.get('loop'):
            # The query in a loop (0.106.0): A, Q and B compute shaders run in
            # rounds, logging every mesh op; part F, the mesh shader, writes
            # them once every thread has left the loop.
            for part in (a, q, b):
                for m in re.finditer(r'@dx\.op\.[\w.]+\(i32 (\d+)', part):
                    if int(m.group(1)) in _MESH_OPS and not (ptype and m.group(1) == '170'):
                        raise Unsupported('a mesh shader op inside its query region, which runs in compute '
                                          '(dx.op %s)' % m.group(1))
            if 'f' not in info:
                raise Unsupported('a mesh shader with its query in a loop writing no output')
            info['mesh'] = True
            if ptype:
                # Behind an amplification shader (0.115.0): A, Q and B, all
                # compute, over the draw's mesh groups in A's rounded-up grid,
                # each leaving past N; part F finds its group from the key.
                NT = info['numthreads'][0] * info['numthreads'][1] * info['numthreads'][2]
                a = asfed.asfed_compute(a, ptype, info['K'], NT, info['G'], True)
                q = asfed.asfed_compute(q, ptype, info['K'], NT, info['G'], True)
                b = asfed.asfed_compute(b, ptype, info['K'], NT, info['G'], True)
                info['f'], info['paybytes'] = asfed.asfed_mesh(_cs_as_ms(info['f'], back), ptype)
                info['asfed'] = True
                return a, q, b, info
            info['f'] = _cs_as_ms(info['f'], back)
            return a, q, b, info
        for part in (a, q):
            for m in re.finditer(r'@dx\.op\.[\w.]+\(i32 (\d+)', part):
                if int(m.group(1)) in _MESH_OPS and not (ptype and m.group(1) == '170'):
                    raise Unsupported('a mesh shader op before its query (dx.op %s): the next part of plan step 6'
                                      % m.group(1))
        info['mesh'] = True
        if ptype:
            # Behind an amplification shader (0.113.0): A and Q over the
            # draw's mesh groups, their group ids and payload from the
            # tables the shim writes at submit; B finds its group from the
            # key the shim's amplification shader puts after the payload.
            NT = info['numthreads'][0] * info['numthreads'][1] * info['numthreads'][2]
            a = asfed.asfed_compute(a, ptype, info['K'], NT, info['G'], True)
            q = asfed.asfed_compute(q, ptype, info['K'], NT, info['G'], False)
            b, info['paybytes'] = asfed.asfed_mesh(_cs_as_ms(b, back), ptype)
            info['asfed'] = True
            return a, q, b, info
        return a, q, _cs_as_ms(b, back), info
    text0 = text
    keyab = None
    if _pixel(text) and (gs or tess):
        # Behind a geometry shader (0.98.0): `vsrows` are its outputs' rows.
        # Behind tessellation (0.99.0) too: the triangle's domain points.
        text, pos_id, key_id, per_sample, inst_row, ka, kb = _ps_prepare_gs(text, vsrows, tess)
        ps_inputs = (pos_id, None, None, key_id)
        if tess:
            keyab = (ka, kb)
    elif _pixel(text):
        text, pos_id, prim_id, inst_id, per_sample, inst_row = _ps_prepare(text, vsrows)
        ps_inputs = (pos_id, prim_id, inst_id, None)
    elif _vertex(text):
        # A vertex shader (plan step 6 c): its key is its vertex, instance and
        # draw.
        text, vs_vid, vs_iid = _vs_prepare(text)
        ps_inputs, per_sample, inst_row = None, False, 0
    else:
        ps_inputs, per_sample = None, False
    m = Module(text)
    if len(m.functions) != 1:
        raise Unsupported('a compute shader with more than one function')
    fn = m.functions[0]
    types = _type_names(text)
    ps = _pixel(text)
    vs = _vertex(text)
    # A draw's stage (pixel 0.91.0, vertex plan step 6 c): the same split over
    # nodes, keyed by invocation.
    draw = ps or vs
    kind = 'pixel' if ps else 'vertex'
    # The node's key dwords: behind tessellation (0.99.0) six more, the
    # triangle's domain points.
    pskey = _PS_KEY + (6 if keyab else 0)
    sm66 = _is_sm66(text) or (draw and re.search(r'^!\d+ = !\{!"(?:ps|vs)", i32 6, i32 ([6-9])\}', text,
                                                 re.M) is not None)
    # A draw's query part runs in compute, 64 nodes a group.
    nt = (64, 1, 1) if draw else _numthreads(text)
    NT = nt[0] * nt[1] * nt[2]

    # The region: from the first query op to P, the nearest block that
    # post-dominates every query op.
    qblocks, first = [], None
    for b in fn.blocks:
        for k, i in enumerate(b.instrs):
            if i.dxop in _QUERY_OPS:
                if first is None:
                    first = (b, k)
                if b.label not in qblocks:
                    qblocks.append(b.label)
    if first is None:
        raise Unsupported('no RayQuery in the shader')
    S, cut1 = first
    dom = fn.dominators()

    def retry(why):
        """Tightened first (0.89.0), and split again; refused if that moves
        nothing."""
        t2 = None if tightened else _tighten(text)
        if t2 is not None and t2 != text:
            return split(t2, True, vsrows, gs, tess)
        t3 = _end_region(text)
        if t3 != text:
            return split(t3, True, vsrows, gs, tess)
        raise Unsupported(why)
    for l in qblocks:
        if S.label not in dom[l]:
            raise Unsupported('a query op the first query does not dominate')
    pdom = _postdominators(fn)
    cands = set.intersection(*[pdom[l] for l in qblocks]) - set(qblocks)
    P = None
    for c in cands:
        if all(o == c or o in pdom[c] for o in cands):
            P = c
    if P is None:
        raise Unsupported('the query region has no single exit')
    R = _reach(fn, S.label, P)
    if S.label in set(s for l in R for s in fn.block(l).successors()):
        # A loop wholly inside the region (0.90.0: a stepped search, which
        # searches again behind an opaque hit): the region starts at its
        # header, the whole loop in Q.
        inner = None
        for h, _latch, body in fn.natural_loops():
            if S.label in body and body <= R and (inner is None or len(body) < len(inner[1])):
                inner = (h, body)
        hb = fn.block(inner[0]) if inner else None
        if hb is None or any(i.is_phi for i in hb.instrs) or hb.label not in R or P in inner[1]:
            return retry('a query inside a loop, beside groupshared memory, barriers or wave ops')
        S, cut1 = hb, 0
        R = _reach(fn, S.label, P)
        for l in qblocks:
            if S.label not in dom[l]:
                raise Unsupported('a query op the first query does not dominate')
    for l in R:
        if S.label not in dom[l]:
            raise Unsupported('a block of the query region the query does not dominate')
    # The query inside a loop (0.88.0): H, the header of the innermost loop
    # holding the query and its exit. B runs from P to the end or back to H,
    # and a thread at H resumes in the next round's A, which runs from H to
    # the query again: every round is A, Q, B.
    loop_h = None
    if S.label in _reach(fn, P):
        best = None
        for h, _latch, body in fn.natural_loops():
            if S.label in body and P in body and (best is None or len(body) < len(best[1])):
                best = (h, body)
        if best is None:
            raise Unsupported('the query is reached again after its exit, outside any loop')
        loop_h = best[0]
        if loop_h == P or (loop_h in R and loop_h != S.label):
            raise Unsupported('a query whose region ends at its loop\'s header')
    Bpart = _reach(fn, P, loop_h)
    if Bpart & R or S.label in Bpart:
        return retry('the query region is reached again after its exit')
    Pb = fn.block(P)
    # B's edges back to H, one resume code each.
    resume = [b.label for b in fn.blocks if b.label in Bpart and loop_h in b.successors()] if loop_h else []
    hreg = set(b.label for b in fn.blocks
               if loop_h and b.label not in R and b.label not in Bpart and loop_h in dom[b.label])
    if loop_h:
        hreg.add(S.label)

    def part(b, k, i):
        if b.label in R:
            return 'A' if (b is S and k < cut1) else 'Q'
        if b.label == P:
            return 'Q' if i.is_phi else 'B'
        if b.label in Bpart:
            return 'B'
        return 'A'

    defs = {}
    where = {}
    home = {}   # the block defining each value
    for b in fn.blocks:
        for k, i in enumerate(b.instrs):
            where[id(i)] = part(b, k, i)
            if i.result:
                defs[i.result] = i
                home[i.result] = b.label
    # A draw stage's inputs loaded at constant places inside the query region
    # (0.101.0): moved to the start of the function, and split again.
    hoist = [i.result for b in fn.blocks for i in b.instrs
             if draw and where[id(i)] == 'Q' and i.dxop == 4 and i.result and _CONST_INPUT.search(i.body)]
    if hoist:
        t2 = _hoist_inputs(text0, set(hoist))
        if t2 != text0:
            return split(t2, tightened, vsrows, gs, tess)
    for b in fn.blocks:
        for k, i in enumerate(b.instrs):
            if where[id(i)] != 'Q':
                continue
            if draw and i.dxop in _PS_ONLY:
                raise Unsupported('a %s shader op inside the query region, which runs in compute '
                                  '(dx.op %d)' % (kind, i.dxop))
            bad = None
            if i.dxop == _BARRIER or (i.callee and re.search(r'dx\.op\.(wave|quad)', i.callee)):
                bad = 'a barrier or wave op inside the query region'
            elif 'addrspace(3)' in i.body:
                bad = 'groupshared memory inside the query region'
            if bad:
                # Between the query's ops, not in its body: tightened (0.89.0).
                t2 = None if tightened else _tighten(text)
                if t2 is not None and t2 != text:
                    return split(t2, True, vsrows, gs, tess)
                raise Unsupported(bad)

    # What each part needs from before it: rebuilt, or stored and loaded.
    rebuild = {'Q': set(), 'B': set()}
    store = {'A': [], 'Q': []}
    loads = {'Q': [], 'B': []}
    carry = {'Q': [], 'B': []}   # local arrays, by their alloca

    pure_calls = _readnone(text) if draw else set()
    memo_b = {}

    def rebuildable_b(d):
        """A pixel shader's B (0.91.0): its inputs, and pure arithmetic on
        what is made again, are made again too."""
        if id(d) in memo_b:
            return memo_b[id(d)]
        memo_b[id(d)] = False
        ok = rebuildable(d) or d.dxop in (4, 90)
        if not ok and (d.body.startswith(_PURE) or (d.callee in pure_calls and d.dxop is not None and
                                                     d.dxop not in _QUERY_OPS)):
            ok = all(o not in defs or rebuildable_b(defs[o]) for o in _operands(d, types))
        memo_b[id(d)] = ok
        return ok

    def pay_ptr(d):
        """A mesh shader's payload, or an address in it (0.113.0): read-only,
        so each part reads it itself."""
        if d.dxop == 170:
            return True
        return d.body.startswith('getelementptr ') and any(
            o in defs and pay_ptr(defs[o]) for o in _operands(d, types)[:1])

    def rebuildable(d, Y=None):
        """Made again in a later part rather than stored: a handle, a cbuffer
        read, a thread or group id, an address in groupshared memory or in a
        local array."""
        if draw and Y == 'B':
            return rebuildable_b(d)
        return d.dxop in _REBUILD_OPS or pay_ptr(d) or (d.body.startswith('extractvalue ') and
                                          defs.get(_operands(d, types)[0], d).dxop in _REBUILD_OPS) or \
            (d.body.startswith('getelementptr ') and 'addrspace(3)' in d.body) or \
            (d.body.startswith(('getelementptr ', 'bitcast ')) and
             any(o in defs and defs[o].body.startswith('alloca ') for o in _operands(d, types)))

    def need(u, Y):
        d = defs.get(u)
        if d is None:
            raise Unsupported('a value with no definition crosses the split: %s' % u)
        X = where[id(d)]
        if X == Y:
            return
        if u in rebuild[Y] or u in loads[Y] or u in carry[Y]:
            return
        # A local array (0.86.0): the later part makes it again in its entry
        # block and fills it from the scratch buffer, A having copied it out.
        if d.body.startswith('alloca '):
            if _alloca_shape(d) is None:
                raise Unsupported('a local variable of a shape the split does not carry: %s' % d.body[:60])
            carry[Y].append(u)
            return
        # A groupshared address is rebuilt (B holds the same arrays, given
        # back from the group area when B reads one A wrote), and so is an
        # address in a local array.
        if rebuildable(d, Y):
            rebuild[Y].add(u)
            for o in _operands(d, types):
                if o in defs:
                    need(o, Y)
            return
        t = _type_of(d)
        if t not in _DWORDS:
            raise Unsupported('a value of type %s crosses the split: %s' % (t, u))
        if u not in store[X]:
            store[X].append(u)
        loads[Y].append(u)

    # A path around the query that joins it at P (0.85.0): `if (c) { query }`
    # and on. Such an edge goes through a block of its own in A that stores
    # the alive flag 2 (Q skips the thread, B resumes it at P) and P's phi
    # values for that edge, so a P phi reads, in Q, only its incomings from
    # the query region.
    around = [b.label for b in fn.blocks
              if b.label not in R and b.label != P and b.label not in Bpart and P in b.successors()
              and not (len(Pb.instrs) == 1 and Pb.instrs[0].body.startswith('ret void'))]

    def operands(b, i):
        if around and b.label == P and i.is_phi:
            return [n for n in (operand_name(v) for v, blk in i.phi_incoming if blk in R) if n]
        return _operands(i, types)

    for b in fn.blocks:
        for k, i in enumerate(b.instrs):
            Y = where[id(i)]
            if Y == 'A':
                continue
            for u in operands(b, i):
                if u in defs and where[id(defs[u])] != Y:
                    need(u, Y)
    helpers = False
    if ps:
        # A derivative in B of a value loaded from a node: a helper lane has
        # none, so the quad would see its neighbour's zeros (0.91.0).
        tainted = set(loads['B'])
        grew = True
        while grew:
            grew = False
            for b in fn.blocks:
                for i in b.instrs:
                    if where[id(i)] == 'B' and i.result and i.result not in tainted and \
                            any(u in tainted for u in operands(b, i)):
                        tainted.add(i.result)
                        grew = True
        # Then helper nodes (0.94.0): A writes its quad neighbours' nodes too,
        # from QuadReadAcross of their words, so a helper lane finds its own.
        for b in fn.blocks:
            for i in b.instrs:
                if where[id(i)] == 'B' and i.dxop in _PS_QUAD and any(u in tainted for u in operands(b, i)):
                    helpers = True

    # The loop (0.88.0). What B stores on a resume edge: H's phi values for
    # it, which B must have. What A reads inside the loop from before it:
    # pure values are hoisted to A's entry, anything else gets a phi at H, the
    # value itself on entering the loop and the stored one on a resume, so A
    # stores it at every exit. A's local arrays used in the loop are carried
    # from round to round.
    hphis = [i for i in fn.block(loop_h).instrs if i.is_phi] if loop_h else []
    if hphis and fn.block(loop_h) is S and cut1 < len(hphis):
        raise Unsupported('a query among its loop header\'s phis')
    for y in resume:
        for i in hphis:
            for v, blk in i.phi_incoming:
                n = operand_name(v)
                if blk == y and n and n in defs and where[id(defs[n])] != 'B':
                    need(n, 'B')
    hoist, outside, looparr = [], [], []

    def hoist_chain(u):
        if u in hoist:
            return
        d = defs[u]
        for o in _operands(d, types):
            if o in defs and home[o] not in hreg and where[id(defs[o])] == 'A':
                if not (rebuildable(defs[o]) or defs[o].body.startswith('alloca ')):
                    raise Unsupported('a value from before the loop the split cannot make again: %s' % o)
                if not defs[o].body.startswith('alloca '):
                    hoist_chain(o)
        hoist.append(u)
    if loop_h:
        for b in fn.blocks:
            if b.label not in hreg:
                continue
            for k, i in enumerate(b.instrs):
                if b is S and k >= cut1:
                    break
                if b.label == loop_h and i.is_phi:
                    continue
                for u in _operands(i, types):
                    if u not in defs or where[id(defs[u])] != 'A' or home[u] in hreg:
                        continue
                    d = defs[u]
                    if d.body.startswith('alloca '):
                        if _alloca_shape(d) is None:
                            raise Unsupported('a local variable of a shape the split does not carry: %s'
                                              % d.body[:60])
                        if u not in looparr:
                            looparr.append(u)
                    elif rebuildable(d):
                        hoist_chain(u)
                    elif u not in outside:
                        outside.append(u)
        for u in list(store['A']):
            if home[u] not in hreg and u not in outside and u not in hoist and not rebuildable(defs[u]):
                outside.append(u)
        for u in outside:
            if _type_of(defs[u]) not in _DWORDS:
                raise Unsupported('a value of type %s from before the loop is read inside it: %s'
                                  % (_type_of(defs[u]), u))
            if u not in store['A']:
                store['A'].append(u)
    field, K = {}, 1
    for u in store['A'] + store['Q']:
        field[u] = K
        K += _DWORDS[_type_of(defs[u])]
    # Local arrays after the scalars, each element its dwords. Q copies one
    # out again when B reads it too.
    carried = []
    for u in carry['Q'] + carry['B']:
        if u not in carried:
            carried.append(u)
            ty, n, el = _alloca_shape(defs[u])
            field[u] = K
            K += max(n, 1) * _DWORDS[el]
    if helpers and carried:
        raise Unsupported('a pixel shader taking a derivative after its query of a value carried across it, '
                          'with a local array carried too: its helper nodes take words, not arrays')
    if loop_h:
        # In a loop every part that uses a local array copies it in and out
        # every round (0.90.0): what one round's Q or B writes the next
        # round's parts read (a stepped query's last candidate, say).
        for u in carried:
            if u not in looparr:
                looparr.append(u)
    for u in looparr:
        if u not in field:
            ty, n, el = _alloca_shape(defs[u])
            field[u] = K
            K += max(n, 1) * _DWORDS[el]
    qout = [u for u in carry['Q'] if u in carry['B'] or u in looparr]
    # H's phi values on each resume edge: a field per value B stores there.
    rvals = []
    for y in resume:
        for i in hphis:
            for v, blk in i.phi_incoming:
                n = operand_name(v)
                if blk == y and n and n in defs and n not in field and n not in rvals:
                    if _type_of(defs[n]) not in _DWORDS:
                        raise Unsupported('a value of type %s goes round the loop: %s' % (_type_of(defs[n]), n))
                    rvals.append(n)
    for u in rvals:
        field[u] = K
        K += _DWORDS[_type_of(defs[u])]
    # A pixel shader's query in a loop (0.95.0): B runs in rounds, and an
    # invocation leaving the loop in a later round would reach the output
    # merger out of its primitive's order, so what B outputs waits in the node
    # for part F, the draw as the application made it: a word saying B
    # finished, one saying it discarded, then each output component it writes.
    # An output A writes, before the query (0.96.0), waits in the node too:
    # B writes it first thing (its own writes after it, as in the shader), or
    # with the query in a loop part F does.
    outw, outs = {}, []
    w_done = w_disc = None
    a_out = draw and any(where[id(i)] == 'A' and i.dxop == 5 for b in fn.blocks for i in b.instrs)
    if draw and (loop_h or a_out):
        if helpers and loop_h:
            raise Unsupported('a pixel shader with its query in a loop taking a derivative after it of a value '
                              'carried across it')
        if loop_h:
            w_done, w_disc = K, K + 1
            K += 2
        for b in fn.blocks:
            for i in b.instrs:
                if i.dxop != 5 or not (where[id(i)] == 'A' or (loop_h and b.label in Bpart)):
                    continue
                m = re.search(r'@dx\.op\.storeOutput\.(\w+)\(i32 5, i32 (\d+), i32 (-?\d+), i8 (\d+), (\w+) ', i.body)
                if not m:
                    raise Unsupported('a %s shader writing an output at a row computed at run time, with its '
                                      'query in a loop' % kind)
                key = (int(m.group(2)), int(m.group(3)), int(m.group(4)))
                if key not in outw:
                    outw[key] = K
                    outs.append(key + (m.group(1), m.group(5)))
                    K += 1

    # A mesh shader's query in a loop (0.106.0): A and B run in compute, in
    # rounds, threads of one group leaving the loop in different ones, so each
    # mesh op is logged in the thread's record, a word per block saying its
    # ops ran and a field per operand computed at run time, and part F, the
    # mesh shader, runs them, in the shader's order. None may be inside a
    # loop, where each pass would write it again.
    # An amplification shader's (0.110.0): its DispatchMesh, logged the same
    # way, its payload saved with the groupshared memory every round uses.
    msites, mgroups = [], []   # (instr, [(arg, type, field or None)]); (label, flag field, [site])
    mesh_ops = bool(loop_h) and any(i.dxop in (168, 169, 171, 172, 173) for b in fn.blocks for i in b.instrs)
    if mesh_ops:
        loops = fn.natural_loops()
        for b in fn.blocks:
            for i in b.instrs:
                if i.dxop not in (168, 169, 171, 172, 173):
                    continue
                if where[id(i)] == 'Q':
                    raise Unsupported('a mesh shader op inside its query region, which runs in compute '
                                      '(dx.op %d)' % i.dxop)
                if any(b.label in body for _h, _l, body in loops):
                    raise Unsupported('a mesh output inside a loop of a mesh shader whose query is in a loop: '
                                      'each pass would write it again (the next part of plan step 6)')
                call = re.match(r'^(\s*call void @[\w.$]+\()(.*?)(\)(?:\s*;.*)?)$', i.line)
                if not call:
                    raise Unsupported('a mesh output of a shape the log does not know')
                if not mgroups or mgroups[-1][0] != b.label:
                    for g in mgroups:
                        if g[0] in _reach(fn, b.label):
                            raise Unsupported('mesh ops in an order the log cannot keep')
                    mgroups.append((b.label, K, []))
                    K += 1
                args = []
                for j, arg in enumerate(split_args(call.group(2))):
                    ty, v = arg.rsplit(' ', 1)
                    if v.startswith('%'):
                        if ty not in _DWORDS:
                            raise Unsupported('a mesh op operand of type %s computed at run time' % ty)
                        args.append((ty, v, K))
                        K += _DWORDS[ty]
                    else:
                        args.append((ty, v, None))
                i.line = '  call void @sp.mlog(i32 %d)' % len(msites)
                mgroups[-1][2].append(len(msites))
                msites.append((call, args))

    # Groupshared arrays part B reads that part A wrote: saved per group.
    # DXC leaves every one a scalar or a one-dimensional array of scalars
    # (vectors and nested arrays flattened, structs one array a field;
    # phase5/cases/reference/split_shapes_ref.hlsl).
    # A struct (0.110.0): an amplification shader's payload, which DXC keeps
    # whole (DispatchMesh takes a pointer to it); saved a field at a time,
    # each field a scalar or a one-dimensional array of scalars, through a
    # constant getelementptr to it.
    structs = dict(re.findall(r'^(%"[^"]+"|%[\w.$-]+) = type \{ (.*) \}\s*$', text, re.M))
    shape = r'(\[(\d+) x (i32|float|half|i16|double|i64)\]|i32|float|half|i16|double|i64)'
    gs = []
    for line in text.split('\n'):
        gm = re.match(r'^(@"[^"]+"|@[\w.$-]+) = (?:external )?addrspace\(3\) global ' + shape, line)
        sm = re.match(r'^(@"[^"]+"|@[\w.$-]+) = (?:external )?addrspace\(3\) global (%"[^"]+"|%[\w.$-]+)[, ]', line)
        if gm:
            gs.append((gm.group(1), gm.group(1), gm.group(2), int(gm.group(3)) if gm.group(3) else 0,
                       gm.group(4) or gm.group(2)))
        elif sm and sm.group(2) in structs:
            for f, fty in enumerate(split_args(structs[sm.group(2)])):
                fm = re.match('^' + shape + '$', fty)
                if not fm:
                    raise Unsupported('a groupshared struct with a field of a shape the split does not save: %s'
                                      % line[:80])
                sty = sm.group(2)
                gs.append((sm.group(1), 'getelementptr inbounds (%s, %s addrspace(3)* %s, i32 0, i32 %d)'
                           % (sty, sty, sm.group(1), f), fm.group(1), int(fm.group(2)) if fm.group(2) else 0,
                           fm.group(3) or fm.group(1)))
        elif re.match(r'^@\S+ = .*addrspace\(3\) global', line):
            raise Unsupported('a groupshared variable of a shape the split does not save: %s' % line[:80])
    texts = {'A': [], 'B': []}
    for b in fn.blocks:
        for k, i in enumerate(b.instrs):
            if where[id(i)] in texts:
                texts[where[id(i)]].append(i.body)
            if i.result in rebuild['B']:
                texts['B'].append(i.body)
    saved, G = [], 0
    for nm, g, ty, n, el in gs:
        inA, inB = any(nm in l for l in texts['A']), any(nm in l for l in texts['B'])
        if (inA and inB) or (loop_h and (inA or inB)):   # in a loop, every round's parts
            saved.append((g, ty, n, el, G))
            G += max(n, 1) * _DWORDS[el]

    tmp = [0]

    def fresh(p):
        tmp[0] += 1
        return '%%sp.%s%d' % (p, tmp[0])

    def raw_load(o, off, name):
        r = fresh('r')
        o.append('  %s = call %s @dx.op.rawBufferLoad.i32(i32 139, %s %%sp.h, i32 %s, i32 undef, i8 1, i32 4)'
                 '  ; RawBufferLoad(srv,index,elementOffset,mask,alignment)' % (r, RESRET, HANDLE_TYPE, off))
        o.append('  %s = extractvalue %s %s, 0' % (name, RESRET, r))

    def raw_store(o, off, v):
        o.append('  call void @dx.op.rawBufferStore.i32(i32 140, %s %%sp.h, i32 %s, i32 undef, i32 %s, '
                 'i32 undef, i32 undef, i32 undef, i8 1, i32 4)  ; RawBufferStore(uav,index,elementOffset,'
                 'value0,value1,value2,value3,mask,alignment)' % (HANDLE_TYPE, off, v))

    def addr(o, f):
        a = fresh('a')
        o.append('  %s = add i32 %%sp.tb, %d' % (a, 4 * f))
        return a

    # Helper nodes (0.94.0): the words each block of A leaves its node with,
    # by field (0 the alive flag), made phis at sp.ajoin and written there.
    hcol = [None]
    hblocks = {}

    def collect(label):
        if helpers:
            hcol[0] = hblocks[label] = {}

    def put(o, f, v):
        if hcol[0] is not None:
            hcol[0][f] = v
        else:
            raw_store(o, addr(o, f) if f else '%sp.tb', v)

    def to_words(o, u, t):
        if t == 'i32':
            return [u]
        if t == 'float':
            w = fresh('w'); o.append('  %s = bitcast float %s to i32' % (w, u)); return [w]
        if t in ('i1', 'i16'):
            w = fresh('w'); o.append('  %s = zext %s %s to i32' % (w, t, u)); return [w]
        if t == 'half':
            f = fresh('w'); o.append('  %s = fpext half %s to float' % (f, u))
            w = fresh('w'); o.append('  %s = bitcast float %s to i32' % (w, f)); return [w]
        v = u
        if t == 'double':
            v = fresh('w'); o.append('  %s = bitcast double %s to i64' % (v, u))
        lo = fresh('w'); o.append('  %s = trunc i64 %s to i32' % (lo, v))
        sh = fresh('w'); o.append('  %s = lshr i64 %s, 32' % (sh, v))
        hi = fresh('w'); o.append('  %s = trunc i64 %s to i32' % (hi, sh))
        return [lo, hi]

    def from_words(o, u, t, ws):
        if t == 'i32':
            o.append('  %s = add i32 %s, 0' % (u, ws[0]))
        elif t == 'float':
            o.append('  %s = bitcast i32 %s to float' % (u, ws[0]))
        elif t == 'i1':
            o.append('  %s = icmp ne i32 %s, 0' % (u, ws[0]))
        elif t == 'i16':
            o.append('  %s = trunc i32 %s to i16' % (u, ws[0]))
        elif t == 'half':
            f = fresh('w'); o.append('  %s = bitcast i32 %s to float' % (f, ws[0]))
            o.append('  %s = fptrunc float %s to half' % (u, f))
        else:
            lo = fresh('w'); o.append('  %s = zext i32 %s to i64' % (lo, ws[0]))
            hi = fresh('w'); o.append('  %s = zext i32 %s to i64' % (hi, ws[1]))
            hs = fresh('w'); o.append('  %s = shl i64 %s, 32' % (hs, hi))
            if t == 'i64':
                o.append('  %s = or i64 %s, %s' % (u, lo, hs))
            else:
                v = fresh('w'); o.append('  %s = or i64 %s, %s' % (v, lo, hs))
                o.append('  %s = bitcast i64 %s to double' % (u, v))

    def atomic(o, name, code, off, v):
        o.append('  %s = call i32 @dx.op.atomicBinOp.i32(i32 78, %s %%sp.h, i32 %d, i32 %s, i32 undef, '
                 'i32 undef, i32 %s)  ; AtomicBinOp(handle,atomicOp,offset0,offset1,offset2,newValue)'
                 % (name, HANDLE_TYPE, code, off, v))

    def ps_prologue(o, which):
        """A pixel shader's node (0.91.0). The header: the node count at 0
        (node 0 is all zeros, the one a lookup that finds nothing reads),
        the pool's capacity at 4, the hash mask at 8; the list heads from
        32, mask + 1 of them; then the nodes, each its key (x, y, primitive,
        sample), the next node, and its K fields. A allocates and links one
        an invocation; Q takes node tid + 1; B finds its own by key."""
        raw_load(o, '4', '%sp.cap')
        raw_load(o, '8', '%sp.mask')
        o += ['  %sp.m1 = shl i32 %sp.mask, 2', '  %%sp.nb = add i32 %%sp.m1, %d' % (_HDR + 4)]
        stride = 4 * (K + pskey)
        if which == 'Q':
            o.append('  %sp.tid = call i32 @dx.op.threadId.i32(i32 93, i32 0)  ; ThreadId(component)')
            o.append('  %sp.n1 = add i32 %sp.tid, 1')
            raw_load(o, '0', '%sp.cnt')
            o += ['  %sp.q1 = icmp ult i32 %sp.n1, %sp.cnt', '  %sp.q2 = icmp ult i32 %sp.n1, %sp.cap',
                  '  %sp.q3 = and i1 %sp.q1, %sp.q2', '  %sp.n = select i1 %sp.q3, i32 %sp.n1, i32 0',
                  '  %%sp.s1 = mul i32 %%sp.n, %d' % stride, '  %sp.s2 = add i32 %sp.nb, %sp.s1',
                  '  %%sp.tb = add i32 %%sp.s2, %d' % (4 * pskey)]
            return
        if which == 'A':
            # Pass 0 counts the invocations, so the pool can be sized: the
            # mode at 12 is 1, and A does nothing else.
            raw_load(o, '12', '%sp.mode')
            o += ['  %sp.cm = icmp eq i32 %sp.mode, 1', '  br i1 %sp.cm, label %sp.acount, label %sp.anode', '',
                  'sp.acount:']
            # With helper nodes (0.94.0) an invocation writes 4.
            atomic(o, '%sp.c0', 0, '0', '4' if helpers else '1')
            o += ['  ret void', '', 'sp.anode:']
        li = '; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)'
        if vs:
            # A vertex shader's (plan step 6 c): its vertex and instance.
            o.append('  %%sp.kx = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 0, i32 undef)  %s'
                     % (vs_vid, li))
            o.append('  %%sp.ki = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 0, i32 undef)  %s'
                     % (vs_iid, li))
            o += ['  %sp.ky = add i32 0, 0', '  %sp.kp = add i32 0, 0', '  %sp.kq = add i32 0, 0']
            gkey = prim = inst = None
        else:
            pos, prim, inst, gkey = ps_inputs
            o.append('  %%sp.px = call float @dx.op.loadInput.f32(i32 4, i32 %d, i32 0, i8 0, i32 undef)  %s' % (pos, li))
            o.append('  %%sp.py = call float @dx.op.loadInput.f32(i32 4, i32 %d, i32 0, i8 1, i32 undef)  %s' % (pos, li))
        if vs:
            pass
        elif gkey is None:
            o.append('  %%sp.kp = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 0, i32 undef)  %s' % (prim, li))
            o.append('  %%sp.ki = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 0, i32 undef)  %s' % (inst, li))
            o.append('  %sp.kq = add i32 0, 0')
        else:
            # Behind a geometry shader (0.98.0): its key, instance, primitive
            # and emit.
            o.append('  %%sp.kp = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 1, i32 undef)  %s' % (gkey, li))
            o.append('  %%sp.ki = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 0, i32 undef)  %s' % (gkey, li))
            o.append('  %%sp.kq = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 2, i32 undef)  %s' % (gkey, li))
        if per_sample:
            o.append('  %sp.ks = call i32 @dx.op.sampleIndex.i32(i32 90)  ; SampleIndex()')
        else:
            o.append('  %sp.ks = add i32 0, 0')
        # The draw (0.93.0): the command of an indirect draw, a root constant
        # at b0 in the split's space (0.94.0), set per command. Through the
        # pool's header (0.93.0) part B read it stale by a plain load on the
        # 1070, and by an atomic a helper lane reads nothing defined; a
        # constant is defined for every lane of the draw.
        if sm66:
            o.append('  %%sp.cb0 = call %s @dx.op.createHandleFromBinding(i32 217, %%dx.types.ResBind '
                     '{ i32 0, i32 0, i32 %d, i8 2 }, i32 0, i1 false)  ; CreateHandleFromBinding(bind,index,'
                     'nonUniformIndex)' % (HANDLE_TYPE, SPACE))
            o.append('  %%sp.cb = call %s @dx.op.annotateHandle(i32 216, %s %%sp.cb0, %%dx.types.ResourceProperties '
                     '{ i32 13, i32 4 })  ; AnnotateHandle(res,props)  resource: CBuffer' % (HANDLE_TYPE, HANDLE_TYPE))
        else:
            o.append('  %%sp.cb = call %s @dx.op.createHandle(i32 57, i8 2, i32 @CBVID@, i32 0, i1 false)  '
                     '; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)' % HANDLE_TYPE)
        o.append('  %%sp.cr = call %%dx.types.CBufRet.i32 @dx.op.cbufferLoadLegacy.i32(i32 59, %s %%sp.cb, i32 0)  '
                 '; CBufferLoadLegacy(handle,regIndex)' % HANDLE_TYPE)
        o.append('  %sp.kd = extractvalue %dx.types.CBufRet.i32 %sp.cr, 0')
        if not vs:
            o += ['  %sp.kx = fptoui float %sp.px to i32', '  %sp.ky = fptoui float %sp.py to i32']
        o += ['  %sp.k1 = mul i32 %sp.kx, 73856093', '  %sp.k2 = mul i32 %sp.ky, 19349663',
              '  %sp.k3 = xor i32 %sp.k1, %sp.k2', '  %sp.k4 = xor i32 %sp.k3, %sp.kp',
              '  %sp.k6 = mul i32 %sp.ki, 83492791', '  %sp.k7 = xor i32 %sp.k4, %sp.k6',
              '  %sp.k8 = mul i32 %sp.kd, 50331653', '  %sp.k9 = xor i32 %sp.k7, %sp.k8',
              '  %sp.k10 = mul i32 %sp.kq, 12582917', '  %sp.k11 = xor i32 %sp.k9, %sp.k10']
        keys = ('%sp.kx', '%sp.ky', '%sp.kp', '%sp.ks', '%sp.ki', '%sp.kd', '%sp.kq')
        last = '%sp.k11'
        if keyab:
            # Behind tessellation (0.99.0): the triangle's domain points.
            for t in range(6):
                o.append('  %%sp.kt%d = call i32 @dx.op.loadInput.i32(i32 4, i32 %d, i32 0, i8 %d, i32 undef)  '
                         '; LoadInput(inputSigId,rowIndex,colIndex,gsVertexAxis)' % (t, keyab[t // 3], t % 3))
            # Their part of the hash apart (kw5), for helper nodes: a
            # neighbour's hash is its own x and y with the rest as the lane's.
            o += ['  %%sp.kz%d = mul i32 %%sp.kt%d, %d' % (t, t, _TESS_MUL[t]) for t in range(6)]
            o.append('  %sp.kw1 = xor i32 %sp.kz0, %sp.kz1')
            o += ['  %%sp.kw%d = xor i32 %%sp.kw%d, %%sp.kz%d' % (t, t - 1, t) for t in range(2, 6)]
            o.append('  %sp.kwk = xor i32 %sp.k11, %sp.kw5')
            last = '%sp.kwk'
            keys = keys + tuple('%%sp.kt%d' % t for t in range(6))
        o += ['  %%sp.kh = and i32 %s, %%sp.mask' % last, '  %sp.k5 = shl i32 %sp.kh, 2',
              '  %%sp.ho = add i32 %%sp.k5, %d' % _HDR]
        if which == 'A':
            # A query in a loop (0.95.0): round 0 allocates the node, a later
            # round finds it by key, as B does, and resumes from it.
            tb = '%sp.tba' if loop_h else '%sp.tb'
            if loop_h:
                raw_load(o, '24', '%sp.rnd')
                o += ['  %sp.rn0 = icmp eq i32 %sp.rnd, 0',
                      '  br i1 %sp.rn0, label %sp.analloc, label %sp.anfind', '', 'sp.analloc:']
            atomic(o, '%sp.n0', 0, '0', '4' if helpers else '1')
            o += ['  %sp.ok = icmp ult i32 %sp.n0, %sp.cap', '  %sp.n = select i1 %sp.ok, i32 %sp.n0, i32 %sp.cap',
                  '  %%sp.s1 = mul i32 %%sp.n, %d' % stride, '  %sp.nd = add i32 %sp.nb, %sp.s1',
                  '  %s = add i32 %%sp.nd, %d' % (tb, 4 * pskey)]
            for k, v in enumerate(keys):
                a = fresh('a'); o.append('  %s = add i32 %%sp.nd, %d' % (a, 4 * k))
                raw_store(o, a, v)
            # A node past the pool's end is never linked: its head is a
            # spare dword of the header.
            o.append('  %sp.hl = select i1 %sp.ok, i32 %sp.ho, i32 20')
            atomic(o, '%sp.hp', 8, '%sp.hl', '%sp.n')
            a = fresh('a'); o.append('  %s = add i32 %%sp.nd, %d' % (a, 4 * len(keys)))
            raw_store(o, a, '%sp.hp')
            if loop_h:
                o += ['  br label %sp.anj', '', 'sp.anfind:']
                find(o, keys, stride, 'sp.anfind', lambda x: 'sp.af' + x)
                o += ['  br label %sp.anj', '', 'sp.anj:',
                      '  %sp.tb = phi i32 [ %sp.tba, %sp.analloc ], [ %sp.aftb, %sp.afbz ]']
            return
        # B (and F, 0.95.0): walk the list for the node of this pixel,
        # primitive, sample, instance and draw.
        find(o, keys, stride, 'sp.bentry', lambda x: 'sp.' + x)

    def find(o, keys, stride, entry, n):
        # The lookup, its names through `n`: B's are sp.bl, sp.tb and so on.
        raw_load(o, '%sp.ho', '%' + n('f0'))
        o += ['  br label %%%s' % n('bl'), '', '%s:' % n('bl'),
              '  %%%s = phi i32 [ %%%s, %%%s ], [ %%%s, %%%s ]' % (n('bn'), n('f0'), entry, n('bx'), n('bc')),
              '  %%%s = icmp eq i32 %%%s, -1' % (n('be'), n('bn')),
              '  br i1 %%%s, label %%%s, label %%%s' % (n('be'), n('bz'), n('bk')), '', '%s:' % n('bk'),
              '  %%%s = mul i32 %%%s, %d' % (n('s1'), n('bn'), stride),
              '  %%%s = add i32 %%sp.nb, %%%s' % (n('nd'), n('s1'))]
        eqs = []
        for k, v in enumerate(keys):
            a = fresh('a'); o.append('  %s = add i32 %%%s, %d' % (a, n('nd'), 4 * k))
            w = fresh('l'); raw_load(o, a, w)
            e = fresh('k'); o.append('  %s = icmp eq i32 %s, %s' % (e, w, v)); eqs.append(e)
        o += ['  %%%s = and i1 %s, %s' % (n('e1'), eqs[0], eqs[1]),
              '  %%%s = and i1 %%%s, %s' % (n('e2'), n('e1'), eqs[2]),
              '  %%%s = and i1 %%%s, %s' % (n('e3'), n('e2'), eqs[3]),
              '  %%%s = and i1 %%%s, %s' % (n('e4'), n('e3'), eqs[4]),
              '  %%%s = and i1 %%%s, %s' % (n('e5'), n('e4'), eqs[5]),
              '  %%%s = and i1 %%%s, %s' % (n('e6'), n('e5'), eqs[6])]
        for k in range(7, len(keys)):
            o.append('  %%%s = and i1 %%%s, %s' % (n('e%d' % k), n('e%d' % (k - 1)), eqs[k]))
        o += ['  br i1 %%%s, label %%%s, label %%%s' % (n('e%d' % (len(keys) - 1)), n('bz'), n('bc')), '',
              '%s:' % n('bc')]
        a = fresh('a'); o.append('  %s = add i32 %%%s, %d' % (a, n('nd'), 4 * len(keys)))
        raw_load(o, a, '%' + n('bx'))
        o += ['  br label %%%s' % n('bl'), '', '%s:' % n('bz'),
              '  %%%s = phi i32 [ 0, %%%s ], [ %%%s, %%%s ]' % (n('bf'), n('bl'), n('bn'), n('bk')),
              '  %%%s = mul i32 %%%s, %d' % (n('s3'), n('bf'), stride),
              '  %%%s = add i32 %%sp.nb, %%%s' % (n('s4'), n('s3')),
              '  %%%s = add i32 %%%s, %d' % (n('tb'), n('s4'), 4 * pskey)]

    def prologue(o, which='A'):
        if draw:
            handle_only(o)
            ps_prologue(o, which)
            return
        handle_only(o)
        compute_prologue(o)

    def handle_only(o):
        if sm66:
            o.append('  %%sp.hb = call %s @dx.op.createHandleFromBinding(i32 217, %%dx.types.ResBind '
                     '{ i32 0, i32 0, i32 %d, i8 1 }, i32 0, i1 false)  ; CreateHandleFromBinding(bind,index,'
                     'nonUniformIndex)' % (HANDLE_TYPE, SPACE))
            o.append('  %%sp.h = call %s @dx.op.annotateHandle(i32 216, %s %%sp.hb, %%dx.types.ResourceProperties '
                     '{ i32 4107, i32 0 })  ; AnnotateHandle(res,props)  resource: RWByteAddressBuffer'
                     % (HANDLE_TYPE, HANDLE_TYPE))
        else:
            o.append('  %%sp.h = call %s @dx.op.createHandle(i32 57, i8 1, i32 @UAVID@, i32 0, i1 false)  '
                     '; CreateHandle(resourceClass,rangeId,index,nonUniformIndex)' % HANDLE_TYPE)

    def compute_prologue(o):
        raw_load(o, '0', '%sp.gx')
        raw_load(o, '4', '%sp.gy')
        raw_load(o, '8', '%sp.gz')
        for c in range(3):
            o.append('  %%sp.g%d = call i32 @dx.op.groupId.i32(i32 94, i32 %d)  ; GroupId(component)' % (c, c))
        o.append('  %sp.fi = call i32 @dx.op.flattenedThreadIdInGroup.i32(i32 96)  ; FlattenedThreadIdInGroup()')
        o += ['  %sp.l1 = mul i32 %sp.g2, %sp.gy', '  %sp.l2 = add i32 %sp.l1, %sp.g1',
              '  %sp.l3 = mul i32 %sp.l2, %sp.gx', '  %sp.gl = add i32 %sp.l3, %sp.g0',
              '  %%sp.s1 = mul i32 %%sp.gl, %d' % NT, '  %sp.sl = add i32 %sp.s1, %sp.fi',
              '  %%sp.s2 = mul i32 %%sp.sl, %d' % (4 * K), '  %%sp.tb = add i32 %%sp.s2, %d' % _HDR]
        if G:
            o += ['  %sp.n1 = mul i32 %sp.gx, %sp.gy', '  %sp.n2 = mul i32 %sp.n1, %sp.gz',
                  '  %%sp.n3 = mul i32 %%sp.n2, %d' % (4 * K * NT), '  %%sp.n4 = add i32 %%sp.n3, %d' % _HDR,
                  '  %%sp.n5 = mul i32 %%sp.gl, %d' % (4 * G), '  %sp.gb = add i32 %sp.n4, %sp.n5']

    def body_lines(b, keep):
        out = []
        for k, i in enumerate(b.instrs):
            if keep(k, i):
                out.append(i.line)
        return out

    def header(b, fallback):
        return b.header_line if b.header_line else fallback + ':'

    def rebuilt(o, Y):
        for b in fn.blocks:
            for i in b.instrs:
                if i.result in rebuild[Y]:
                    o.append(i.line)

    def load_all(o, Y):
        for u in loads[Y]:
            t = _type_of(defs[u])
            ws = []
            for d in range(_DWORDS[t]):
                w = fresh('l')
                raw_load(o, addr(o, field[u] + d), w)
                ws.append(w)
            from_words(o, u, t, ws)

    def load_as(o, u, name):
        """Value u's field, loaded under another name."""
        t = _type_of(defs[u])
        ws = []
        for d in range(_DWORDS[t]):
            w = fresh('l')
            raw_load(o, addr(o, field[u] + d), w)
            ws.append(w)
        from_words(o, name, t, ws)

    def copy_array(o, out, pred, base, g, ty, n, el, off, strided, asp):
        """Copies one array (or scalar, n 0) between memory and the scratch
        buffer at base + 4 * off, each element its dwords: out from memory,
        else in. `strided`: thread fi takes elements fi, fi + NT, ... (a
        group's copy in); otherwise every element. Returns the block it
        leaves the code in."""
        dw = _DWORDS[el]
        al = _ALIGN.get(el, 4)
        pty = '%s%s*' % (el, ' addrspace(3)' if asp else '')

        def words_at(a):
            ats = [a]
            for k in range(1, dw):
                ak = fresh('a'); o.append('  %s = add i32 %s, %d' % (ak, a, 4 * k)); ats.append(ak)
            return ats

        def move(p, a):
            if out:
                v = fresh('x'); o.append('  %s = load %s, %s %s, align %d' % (v, el, pty, p, al))
                for at, w in zip(words_at(a), to_words(o, v, el)):
                    raw_store(o, at, w)
            else:
                ws = []
                for at in words_at(a):
                    w = fresh('l'); raw_load(o, at, w); ws.append(w)
                v = fresh('x'); from_words(o, v, el, ws)
                o.append('  store %s %s, %s %s, align %d' % (el, v, pty, p, al))
        if not n:
            a = fresh('a'); o.append('  %s = add i32 %s, %d' % (a, base, 4 * off))
            move(g, a)
            return pred
        lab = fresh('c')[1:]
        start = '%sp.fi' if strided else '0'
        step = NT if strided else 1
        if strided:
            c0 = fresh('k'); o.append('  %s = icmp ult i32 %%sp.fi, %d' % (c0, n))
            o.append('  br i1 %s, label %%%s, label %%%s.done' % (c0, lab, lab))
        else:
            o.append('  br label %%%s' % lab)
        o += ['', '%s:' % lab]
        i, inx = fresh('i'), fresh('i')
        o.append('  %s = phi i32 [ %s, %%%s ], [ %s, %%%s ]' % (i, start, pred, inx, lab))
        p = fresh('p')
        o.append('  %s = getelementptr %s, %s%s* %s, i32 0, i32 %s' % (p, ty, ty, ' addrspace(3)' if asp else '', g, i))
        if dw == 1:
            q = fresh('a'); o.append('  %s = add i32 %s, %d' % (q, i, off))
        else:
            m = fresh('a'); o.append('  %s = mul i32 %s, %d' % (m, i, dw))
            q = fresh('a'); o.append('  %s = add i32 %s, %d' % (q, m, off))
        q2 = fresh('a'); o.append('  %s = shl i32 %s, 2' % (q2, q))
        a = fresh('a'); o.append('  %s = add i32 %s, %s' % (a, base, q2))
        move(p, a)
        o.append('  %s = add i32 %s, %d' % (inx, i, step))
        c = fresh('k'); o.append('  %s = icmp ult i32 %s, %d' % (c, inx, n))
        o.append('  br i1 %s, label %%%s, label %%%s.done' % (c, lab, lab))
        o += ['', '%s.done:' % lab]
        return lab + '.done'

    def gs_copy(o, out, pred):
        """Copies each saved groupshared array between groupshared memory and
        the scratch buffer: A every element (any thread may be the one left),
        B strided."""
        for g, ty, n, el, off in saved:
            pred = copy_array(o, out, pred, '%sp.gb', g, ty, n, el, off, not out, True)
        return pred

    def local_copy(o, out, pred, which):
        """Copies the thread's local arrays `which` (allocas) between the
        array and its fields in the scratch buffer."""
        for u in which:
            ty, n, el = _alloca_shape(defs[u])
            pred = copy_array(o, out, pred, '%sp.tb', u, ty, n, el, field[u], False, False)
        return pred

    barrier = '  call void @dx.op.barrier(i32 80, i32 9)  ; Barrier(barrierMode)'

    # A path that leaves part A for a return without the query (an early
    # return) joins the query's path at sp.ajoin instead, so every thread of
    # the group takes A's barrier; it leaves the alive flag 0, so Q and B
    # return for it, as the original did.
    # A path that joins past P (0.87.0), the else of an `if` holding the
    # query: through a block of its own in A storing alive 3 + k, then B
    # resumes it at that block, T, through a block standing in for the A
    # block in T's phis.
    leave = set()
    past = []   # (the A block, the B block it goes to)
    for b in fn.blocks:
        if b.label in R or b.label == P or b.label in Bpart:
            continue
        for s in b.successors():
            if s == P and b.label in around:
                continue
            if s == P or s in Bpart:
                t = fn.block(s)
                if len(t.instrs) == 1 and t.instrs[0].body.startswith('ret void'):
                    leave.add(s)
                elif s != P and (b.label, s) not in past:
                    past.append((b.label, s))
                else:
                    raise Unsupported('a path around the query that rejoins where it cannot resume')

    def retarget(line, b):
        for s in leave:
            line = re.sub(r'label %s(?![\w.$-])' % re.escape(s), 'label %sp.ajoin', line)
        if b.label in around:
            line = re.sub(r'label %s(?![\w.$-])' % re.escape(P), 'label %%sp.lv%d' % around.index(b.label), line)
        for k, (x, t) in enumerate(past):
            if x == b.label:
                line = re.sub(r'label %s(?![\w.$-])' % re.escape(t), 'label %%sp.lx%d' % k, line)
        return line

    def past_block(k):
        """The edge k past P: alive 3 + k, and what B reads from A that this
        edge reaches (a value it does not reach is not read on this path)."""
        x = past[k][0]
        o = ['sp.lx%d:' % k]
        collect('sp.lx%d' % k)
        put(o, 0, '%d' % (3 + k))
        for u in store['A']:
            if (u in loads['B'] or u in outside) and home[u] in dom[x]:
                ws = to_words(o, u, _type_of(defs[u]))
                for d, w in enumerate(ws):
                    put(o, field[u] + d, w)
        hcol[0] = None
        local_copy(o, True, 'sp.lx%d' % k, carry['B'] + [u for u in looparr if u not in carry['B']])
        o += ['  br label %sp.ajoin', '']
        return o

    def leave_block(b):
        """The edge from `b` around the query to P: alive 2, what B reads
        from A, and P's phis as that edge gives them."""
        o = ['sp.lv%d:' % around.index(b.label)]
        collect('sp.lv%d' % around.index(b.label))
        put(o, 0, '2')
        for u in store['A']:
            if u not in loads['B'] and u not in outside:
                continue
            if home[u] not in dom[b.label]:
                continue   # not read on this path: past it, past_block's edge
            ws = to_words(o, u, _type_of(defs[u]))
            for d, w in enumerate(ws):
                put(o, field[u] + d, w)
        for u in store['Q']:
            d = defs[u]
            if home[u] != P or not d.is_phi:
                raise Unsupported('a value of the query region B reads is not a phi where it rejoins: %s' % u)
            vals = [v for v, blk in d.phi_incoming if blk == b.label]
            ws = to_words(o, vals[0].strip(), _type_of(d))
            for k, w in enumerate(ws):
                put(o, field[u] + k, w)
        hcol[0] = None
        local_copy(o, True, 'sp.lv%d' % around.index(b.label),
                   carry['B'] + [u for u in looparr if u not in carry['B']])
        o += ['  br label %sp.ajoin', '']
        return o

    def helper_nodes(A):
        """Helper nodes (0.94.0), at sp.ajoin, where every path of A meets
        and the quad has come together again: the words each path left, as
        phis; this lane's node written from them; then a node for each of
        its quad neighbours, its key and words read across the quad. A helper
        lane runs A as the others do, only its writes are dropped, so what is
        read across is exactly what it holds; a live neighbour's node comes
        out twice, the same both times, and either copy is found."""
        preds, cur = [], None
        for l in A:
            m = re.match(r'^([\w.$-]+):', l)
            if m:
                cur = m.group(1)
            elif l.startswith('  '):
                preds += [cur] * len(re.findall(r'label %sp\.ajoin(?![\w.$-])', l))
        words = sorted(set([0]).union(*[set(d) for d in hblocks.values()]))
        o = []
        for w in words:
            o.append('  %%sp.hw%d = phi i32 %s' % (w, ', '.join(
                '[ %s, %%%s ]' % (hblocks.get(p, {}).get(w, '0'), p) for p in preds)))
        for w in words:
            put(o, w, '%%sp.hw%d' % w)
        stride = 4 * (K + pskey)
        for j in (1, 2, 3):
            q, h = j - 1, '%%sp.hn%d' % j
            o += ['  %sx = call float @dx.op.quadOp.f32(i32 123, float %%sp.px, i8 %d)  ; QuadOp(value,op)' % (h, q),
                  '  %sy = call float @dx.op.quadOp.f32(i32 123, float %%sp.py, i8 %d)  ; QuadOp(value,op)' % (h, q),
                  '  %skx = fptoui float %sx to i32' % (h, h), '  %sky = fptoui float %sy to i32' % (h, h),
                  '  %s1 = mul i32 %skx, 73856093' % (h, h), '  %s2 = mul i32 %sky, 19349663' % (h, h),
                  '  %s3 = xor i32 %s1, %s2' % (h, h, h), '  %s4 = xor i32 %s3, %%sp.kp' % (h, h),
                  '  %s7 = xor i32 %s4, %%sp.k6' % (h, h), '  %s9 = xor i32 %s7, %%sp.k8' % (h, h),
                  '  %sb = xor i32 %s9, %%sp.k10' % (h, h)]
            hl = '%sb' % h
            if keyab:
                o += ['  %sw = xor i32 %s, %%sp.kw5' % (h, hl)]
                hl = '%sw' % h
            o += ['  %sh = and i32 %s, %%sp.mask' % (h, hl), '  %s5 = shl i32 %sh, 2' % (h, h),
                  '  %so = add i32 %s5, %d' % (h, h, _HDR), '  %sm = add i32 %%sp.n0, %d' % (h, j),
                  '  %sok = icmp ult i32 %sm, %%sp.cap' % (h, h),
                  '  %sn = select i1 %sok, i32 %sm, i32 %%sp.cap' % (h, h, h),
                  '  %ss = mul i32 %sn, %d' % (h, h, stride), '  %sd = add i32 %%sp.nb, %ss' % (h, h)]
            keys = ('%skx' % h, '%sky' % h, '%sp.kp', '%sp.ks', '%sp.ki', '%sp.kd', '%sp.kq') + (
                tuple('%%sp.kt%d' % t for t in range(6)) if keyab else ())
            for k, v in enumerate(keys):
                a = fresh('a'); o.append('  %s = add i32 %sd, %d' % (a, h, 4 * k))
                raw_store(o, a, v)
            o.append('  %sl = select i1 %sok, i32 %so, i32 20' % (h, h, h))
            atomic(o, '%sp' % h, 8, '%sl' % h, '%sn' % h)
            a = fresh('a'); o.append('  %s = add i32 %sd, %d' % (a, h, 4 * len(keys)))
            raw_store(o, a, '%sp' % h)
            o.append('  %st = add i32 %sd, %d' % (h, h, 4 * pskey))
            for w in words:
                v = '%sw%d' % (h, w)
                o.append('  %s = call i32 @dx.op.quadOp.i32(i32 123, i32 %%sp.hw%d, i8 %d)  ; QuadOp(value,op)'
                         % (v, w, q))
                a = fresh('a'); o.append('  %s = add i32 %st, %d' % (a, h, 4 * w))
                raw_store(o, a, v)
        k = A.index('@SPHELPERS@')
        return A[:k] + o + A[k + 1:]

    def mlog(o, line):
        """A mesh op logged (0.106.0): its block's word set, each operand
        computed at run time in its field. True when `line` was one."""
        m = re.match(r'^  call void @sp\.mlog\(i32 (\d+)\)$', line)
        if not m:
            return False
        n = int(m.group(1))
        for _l, flag, sites in mgroups:
            if sites[0] == n:
                raw_store(o, addr(o, flag), '1')
        for ty, v, f in msites[n][1]:
            if f is not None:
                for d, w in enumerate(to_words(o, v, ty)):
                    raw_store(o, addr(o, f + d), w)
        return True

    def a_line(o, line):
        """A line of part A: an output it writes (0.96.0) goes to its word in
        the node, B or F writing it later."""
        if mlog(o, line):
            return
        if a_out:
            m = re.search(r'@dx\.op\.storeOutput\.\w+\(i32 5, i32 (\d+), i32 (-?\d+), i8 (\d+), (\w+) ([^)]+)\)',
                          line)
            if m:
                ws = to_words(o, m.group(5).strip(), m.group(4))
                raw_store(o, addr(o, outw[(int(m.group(1)), int(m.group(2)), int(m.group(3)))]), ws[0])
                return
        o.append(line)

    # --- A ---
    rc0 = 3 + len(past)   # the first resume code

    def loop_a():
        """A in a loop (0.88.0): its own entry, holding the local arrays, the
        prologue and the pure values the loop reads from before it, then the
        round: the first enters at the shader's entry, a later one copies
        groupshared memory in and resumes each thread a resume edge left at H,
        through a block standing in for that edge in H's phis."""
        ren_pat = re.compile('(%s)(?![\\w.$-])' % '|'.join(re.escape(u) for u in sorted(outside, key=len, reverse=True))) \
            if outside else None

        def ren(line):
            return ren_pat.sub(lambda m: '%sp.h.' + m.group(1)[1:], line) if ren_pat else line
        skip = set(id(defs[u]) for u in hoist)
        allocas = [i for b in fn.blocks for i in b.instrs if i.body.startswith('alloca ')]
        skip |= set(id(i) for i in allocas)
        o = ['sp.aentry:'] + [i.line for i in allocas]
        prologue(o)
        o += [defs[u].line for u in hoist]
        # A pixel shader's round is at 24 (0.95.0): 12 is its count mode.
        raw_load(o, '24' if draw else '12', '%sp.rd')
        o += ['  %sp.rc = icmp eq i32 %sp.rd, 0', '  br i1 %sp.rc, label %sp.afirst, label %sp.aresume', '',
              'sp.afirst:']
        raw_store(o, '%sp.tb', '0')
        for _l, flag, _s in mgroups:
            raw_store(o, addr(o, flag), '0')
        entry = fn.blocks[0]
        elab = entry.label[1:] if entry.header_line else 'sp.a0'
        o += ['  br label %%%s' % elab, '', 'sp.aresume:']
        if saved:
            gs_copy(o, False, 'sp.aresume')
            o.append(barrier)
        raw_load(o, '%sp.tb', '%sp.al')
        o.append('  switch i32 %%sp.al, label %%sp.ajoin [ %s ]'
                 % ' '.join('i32 %d, label %%sp.ares%d' % (rc0 + k, k) for k in range(len(resume))))
        apred = []
        for k, y in enumerate(resume):
            o += ['', 'sp.ares%d:' % k]
            got = set()
            for i in hphis:
                for v, blk in i.phi_incoming:
                    n = operand_name(v)
                    if blk == y and n and n in defs and n not in got:
                        got.add(n)
                        load_as(o, n, '%%sp.r%d.%s' % (k, n[1:]))
            for u in outside:
                load_as(o, u, '%%sp.o%d.%s' % (k, u[1:]))
            pr = local_copy(o, False, 'sp.ares%d' % k, looparr)
            o.append('  br label %s' % loop_h)
            apred.append(pr)
        o.append('')
        hpreds = fn.preds()[loop_h]
        for bi, b in enumerate(fn.blocks):
            if b.label in R and b is not S:
                continue
            if b.label == P or b.label in Bpart:
                continue
            o.append(b.header_line if b.header_line else 'sp.a0:')
            inloop = b.label in hreg
            instrs = [i for k, i in enumerate(b.instrs) if not (b is S and k >= cut1)]
            if b.label == loop_h:
                for i in instrs:
                    if not i.is_phi:
                        continue
                    ins = []
                    for v, blk in i.phi_incoming:
                        if blk in resume:
                            kk = resume.index(blk)
                            n = operand_name(v)
                            ins.append(('%%sp.r%d.%s' % (kk, n[1:]) if n and n in defs else v.strip(), '%' + apred[kk]))
                        else:
                            ins.append((ren(v.strip()) if blk in hreg else v.strip(), blk))
                    o.append('%s %s' % (i.line[:i.line.index('[')].rstrip(),
                                        ', '.join('[ %s, %s ]' % x for x in ins)))
                # Each value from before the loop gets a phi of its own.
                for u in outside:
                    ins = ['[ %s, %s ]' % (u if pp not in hreg else '%sp.h.' + u[1:], pp)
                           for pp in hpreds if pp not in resume]
                    ins += ['[ %%sp.o%d.%s, %%%s ]' % (kk, u[1:], apred[kk]) for kk in range(len(resume))]
                    o.append('  %%sp.h.%s = phi %s %s' % (u[1:], _type_of(defs[u]), ', '.join(ins)))
                instrs = [i for i in instrs if not i.is_phi]
            for i in instrs:
                if id(i) in skip:
                    continue
                line = retarget(i.line, b)
                if line.strip() == 'ret void':
                    raw_store(o, '%sp.tb', '0')
                    line = '  br label %sp.ajoin'
                a_line(o, ren(line) if inloop else line)
            if b is S:
                tail = ['  br label %sp.atail', '', 'sp.atail:']
                raw_store(tail, '%sp.tb', '1')
                for u in store['A']:
                    if home[u] not in dom[S.label]:
                        continue
                    ws = to_words(tail, u, _type_of(defs[u]))
                    for d, w in enumerate(ws):
                        raw_store(tail, addr(tail, field[u] + d), w)
                local_copy(tail, True, 'sp.atail', carried + [u for u in looparr if u not in carried])
                tail += ['  br label %sp.ajoin', '', 'sp.ajoin:']
                if saved:
                    tail.append(barrier)
                    gs_copy(tail, True, 'sp.ajoin')
                tail.append('  ret void')
                o += [ren(l) for l in tail]
            o.append('')
            extra = []
            if b.label in around:
                extra += leave_block(b)
            for k, (x, _t) in enumerate(past):
                if x == b.label:
                    extra += past_block(k)
            o += [ren(l) for l in extra] if inloop else extra
        return o

    if loop_h:
        A = loop_a()
    else:
        A = []
        if draw:
            # A draw's prologue branches (pass 0 counts), so it has an
            # entry of its own before the shader's.
            entry = fn.blocks[0]
            A.append('sp.aentry:')
            prologue(A)
            raw_store(A, '%sp.tb', '0')
            A += ['  br label %%%s' % (entry.label[1:] if entry.header_line else 'sp.a0'), '']
        for bi, b in enumerate(fn.blocks):
            if b.label in R and b is not S:
                continue
            if b.label == P or b.label in Bpart:
                continue
            if b.header_line:
                A.append(b.header_line)
            elif bi == 0 and draw:
                A.append('sp.a0:')
            if bi == 0 and not draw:
                prologue(A)
                raw_store(A, '%sp.tb', '0')
            if b is S:
                for l in body_lines(b, lambda k, i: k < cut1):
                    a_line(A, l)
                A.append('  br label %sp.atail')
                A += ['', 'sp.atail:']
                collect('sp.atail')
                put(A, 0, '1')
                for u in store['A']:
                    if home[u] not in dom[S.label]:
                        continue   # read only on a path past P (0.87.0)
                    ws = to_words(A, u, _type_of(defs[u]))
                    for d, w in enumerate(ws):
                        put(A, field[u] + d, w)
                hcol[0] = None
                local_copy(A, True, 'sp.atail', carried)
                A += ['  br label %sp.ajoin', '', 'sp.ajoin:']
                if helpers:
                    A.append('@SPHELPERS@')
                if saved:
                    A.append(barrier)
                    gs_copy(A, True, 'sp.ajoin')
                A.append('  ret void')
            else:
                for l in body_lines(b, lambda k, i: True):
                    a_line(A, retarget(l, b))
            A.append('')
            if b.label in around:
                A += leave_block(b)
            for k, (x, _t) in enumerate(past):
                if x == b.label:
                    A += past_block(k)
    if helpers:
        A = helper_nodes(A)

    # --- Q ---
    Q = ['sp.qentry:'] + [defs[u].line for u in carry['Q']]
    prologue(Q, 'Q')
    raw_load(Q, '%sp.tb', '%sp.al')
    Q += ['  %sp.alc = icmp eq i32 %sp.al, 1', '  br i1 %sp.alc, label %sp.qgo, label %sp.qret', '',
          'sp.qret:', '  ret void', '', 'sp.qgo:']
    load_all(Q, 'Q')
    local_copy(Q, False, 'sp.qgo', carry['Q'])
    rebuilt(Q, 'Q')
    sl = S.label[1:] if S.label else 'sp.s'
    Q += ['  br label %%%s' % sl, '', '%s:' % sl]
    Q += body_lines(S, lambda k, i: k >= cut1)
    Q.append('')
    for b in fn.blocks:
        if b.label in R and b is not S:
            Q.append(b.header_line.split(';')[0].rstrip())
            Q += body_lines(b, lambda k, i: True)
            Q.append('')
    # A block header's "; preds =" comment can name a block Q does not have
    # (the entry, one around the query), which the normaliser would take for
    # a reference: Q's headers go without.
    Q.append(Pb.header_line.split(';')[0].rstrip())
    for i in Pb.instrs:
        if not i.is_phi:
            continue
        keep = [(v, blk) for v, blk in i.phi_incoming if blk in R]
        if len(keep) == len(i.phi_incoming):
            Q.append(i.line)
        else:   # the incomings around the query are part A's
            Q.append('%s %s' % (i.line[:i.line.index('[')].rstrip(),
                                ', '.join('[ %s, %s ]' % (v.strip(), blk) for v, blk in keep)))
    for u in store['Q']:
        ws = to_words(Q, u, _type_of(defs[u]))
        for d, w in enumerate(ws):
            raw_store(Q, addr(Q, field[u] + d), w)
    local_copy(Q, True, P[1:], qout)
    Q += ['  ret void', '']

    # --- B ---
    Bt = ['sp.bentry:'] + [defs[u].line for u in carry['B']]
    prologue(Bt, 'B')
    pred = 'sp.bentry'
    if saved:
        pred = gs_copy(Bt, False, pred)
        Bt.append(barrier)
    raw_load(Bt, '%sp.tb', '%sp.al')
    Bt += ['  %sp.alc = icmp ne i32 %sp.al, 0', '  br i1 %sp.alc, label %sp.bgo, label %sp.bret', '',
           'sp.bret:'] + (
        # A pixel shader's invocation with no node, or one that did not reach
        # the query: discarded in A, so discarded here, its values zeros (a
        # helper lane goes on with them, for its neighbours' derivatives).
        # A vertex shader's has nothing to discard: pass 1 runs every vertex
        # of the draw, so none is without a node.
        ['  call void @dx.op.discard(i32 82, i1 true)  ; Discard(condition)', '  br label %sp.bgo']
        if ps and not loop_h else ['  br label %sp.bjoin' if loop_h else '  ret void']) + ['', 'sp.bgo:']
    load_all(Bt, 'B')
    local_copy(Bt, False, 'sp.bgo', carry['B'])
    rebuilt(Bt, 'B')
    if a_out and not loop_h:
        # What A output (0.96.0), first thing: B's own writes come after, as
        # in the shader.
        for sid, row, col, ov, ty in outs:
            w = fresh('w')
            raw_load(Bt, addr(Bt, outw[(sid, row, col)]), w)
            v = fresh('v')
            from_words(Bt, v, ty, [w])
            Bt.append('  call void @dx.op.storeOutput.%s(i32 5, i32 %d, i32 %d, i8 %d, %s %s)  '
                      '; StoreOutput(outputSigId,rowIndex,colIndex,value)' % (ov, sid, row, col, ty, v))
    if past:
        Bt.append('  switch i32 %%sp.al, label %%%s [ %s ]' % (
            P[1:], ' '.join('i32 %d, label %%sp.bgx%d' % (3 + k, k) for k in range(len(past)))))
        for k, (_x, t) in enumerate(past):
            Bt += ['', 'sp.bgx%d:' % k, '  br label %s' % t]
        Bt += ['', Pb.header_line]
    else:
        Bt += ['  br label %%%s' % P[1:], '', Pb.header_line]
    def bloop(lines, label):
        """In a loop (0.88.0) B ends every way at sp.bjoin, which takes the
        barrier before groupshared memory is copied out: a return leaves the
        thread done, an edge back to H goes through its resume block."""
        if not loop_h:
            return lines
        out = []
        for l in lines:
            if label in resume:
                l = re.sub(r'label %s(?![\w.$-])' % re.escape(loop_h), 'label %%sp.bres%d' % resume.index(label), l)
            if mlog(out, l):
                continue
            if draw:
                # A pixel shader (0.95.0): its outputs and its discard wait in
                # the node for part F; finishing says so.
                m = re.search(r'@dx\.op\.storeOutput\.\w+\(i32 5, i32 (\d+), i32 (-?\d+), i8 (\d+), (\w+) ([^)]+)\)',
                              l)
                if m:
                    ws = to_words(out, m.group(5).strip(), m.group(4))
                    raw_store(out, addr(out, outw[(int(m.group(1)), int(m.group(2)), int(m.group(3)))]), ws[0])
                    continue
                m = re.search(r'@dx\.op\.discard\(i32 82, i1 ([^)]+)\)', l)
                if m:
                    w = fresh('w'); out.append('  %s = zext i1 %s to i32' % (w, m.group(1).strip()))
                    atomic(out, fresh('d'), 2, addr(out, w_disc), w)
                    continue
            if l.strip() == 'ret void':
                if draw:
                    raw_store(out, addr(out, w_done), '1')
                raw_store(out, '%sp.tb', '0')
                l = '  br label %sp.bjoin'
            out.append(l)
        return out
    Bt += bloop([i.line for i in Pb.instrs if not i.is_phi], P)
    Bt.append('')
    for b in fn.blocks:
        if b.label in Bpart and b.label != P:
            Bt.append(b.header_line)
            lines = body_lines(b, lambda k, i: True)
            for k, (x, t) in enumerate(past):
                if t == b.label:   # T's phis: the A block's edge comes from sp.bgxK now
                    lines = [re.sub(r'(,\s*)%s(\s*\])' % re.escape(x), r'\g<1>%%sp.bgx%d\g<2>' % k, l)
                             if l.lstrip().startswith('%') and ' = phi ' in l else l for l in lines]
            Bt += bloop(lines, b.label)
            Bt.append('')
    if loop_h:
        for k, y in enumerate(resume):
            # The edge k back to H: the resume code, H's phi values for this
            # edge, the loop's local arrays, and another round wanted.
            Bt.append('sp.bres%d:' % k)
            raw_store(Bt, '%sp.tb', '%d' % (rc0 + k))
            got = set()
            for i in hphis:
                for v, blk in i.phi_incoming:
                    n = operand_name(v)
                    if blk == y and n and n in defs and n not in got:
                        got.add(n)
                        ws = to_words(Bt, n, _type_of(defs[n]))
                        for d, w in enumerate(ws):
                            raw_store(Bt, addr(Bt, field[n] + d), w)
            local_copy(Bt, True, 'sp.bres%d' % k, [u for u in carry['B'] if u in looparr])
            raw_store(Bt, '16', '1')
            Bt += ['  br label %sp.bjoin', '']
        Bt.append('sp.bjoin:')
        if saved:
            Bt.append(barrier)
            gs_copy(Bt, True, 'sp.bjoin')
        Bt += ['  ret void', '']

    info = {'K': K, 'G': G, 'numthreads': nt, 'stored': len(store['A']) + len(store['Q']),
            'saved': [g for g, _t, _n, _e, _o in saved], 'loop': bool(loop_h)}
    if mesh_ops:
        # Part F of a mesh shader's query in a loop (0.106.0): each block's
        # logged ops, where its word is set, in the shader's order.
        # SetMeshOutputCounts has to dominate every output, so every thread
        # runs it, once, first: with the counts a thread that logged it
        # leaves in groupshared memory (they are the group's, the same in
        # every thread that calls it), 0 and 0 when none did, as in a group
        # that returned before it.
        F = ['sp.bentry:']
        prologue(F, 'B')
        n0 = next((n for n, (c, _a) in enumerate(msites) if '@dx.op.setMeshOutputCounts(' in c.group(1)), None)
        nd = [n for n, (c, _a) in enumerate(msites) if '@dx.op.dispatchMesh.' in c.group(1)]

        def operand(ty, v, f):
            if f is None:
                return v
            ws = []
            for d in range(_DWORDS[ty]):
                w = fresh('l')
                raw_load(F, addr(F, f + d), w)
                ws.append(w)
            u = fresh('m')
            from_words(F, u, ty, ws)
            return u
        if nd:
            # An amplification shader's (0.110.0): its payload copied back in
            # from the last round's save, then DispatchMesh by every thread
            # (the validator wants it to dominate every exit), its operands
            # the thread's own logged ones (the group's, uniform).
            if len(nd) > 1 or len(msites) > 1:
                raise Unsupported('an amplification shader with its query in a loop and more than one DispatchMesh')
            if saved:
                gs_copy(F, False, 'sp.bentry')
                F.append(barrier)
            call, args = msites[nd[0]]
            F.append(call.group(1) + ', '.join('%s %s' % (ty, operand(ty, v, f)) for ty, v, f in args) + call.group(3))
            mgroups = []
        if n0 is not None:
            g0 = next(g for g, (_l, _f, sites) in enumerate(mgroups) if n0 in sites)
            F += ['  %sp.mp0 = getelementptr [2 x i32], [2 x i32] addrspace(3)* @sp.mcount, i32 0, i32 0',
                  '  %sp.mp1 = getelementptr [2 x i32], [2 x i32] addrspace(3)* @sp.mcount, i32 0, i32 1',
                  '  %sp.mz = icmp eq i32 %sp.fi, 0', '  br i1 %sp.mz, label %sp.mzs, label %sp.mzb', '', 'sp.mzs:',
                  '  store i32 0, i32 addrspace(3)* %sp.mp0, align 4', '  store i32 0, i32 addrspace(3)* %sp.mp1, align 4',
                  '  br label %sp.mzb', '', 'sp.mzb:', barrier]
            raw_load(F, addr(F, mgroups[g0][1]), '%sp.mzf')
            F += ['  %sp.mzc = icmp ne i32 %sp.mzf, 0', '  br i1 %sp.mzc, label %sp.mzw, label %sp.mzr', '', 'sp.mzw:']
            for k in (1, 2):
                F.append('  store i32 %s, i32 addrspace(3)* %%sp.mp%d, align 4' % (operand(*msites[n0][1][k]), k - 1))
            F += ['  br label %sp.mzr', '', 'sp.mzr:', barrier,
                  '  %sp.mn0 = load i32, i32 addrspace(3)* %sp.mp0, align 4',
                  '  %sp.mn1 = load i32, i32 addrspace(3)* %sp.mp1, align 4',
                  msites[n0][0].group(1) + 'i32 168, i32 %sp.mn0, i32 %sp.mn1' + msites[n0][0].group(3)]
        for g, (_l, flag, sites) in enumerate(mgroups):
            sites = [n for n in sites if n != n0]
            if not sites:
                continue
            raw_load(F, addr(F, flag), '%%sp.mw%d' % g)
            F += ['  %%sp.mc%d = icmp ne i32 %%sp.mw%d, 0' % (g, g),
                  '  br i1 %%sp.mc%d, label %%sp.mr%d, label %%sp.mj%d' % (g, g, g), '', 'sp.mr%d:' % g]
            for n in sites:
                call, args = msites[n]
                F.append(call.group(1) + ', '.join('%s %s' % (ty, operand(ty, v, f)) for ty, v, f in args) +
                         call.group(3))
            F += ['  br label %%sp.mj%d' % g, '', 'sp.mj%d:' % g]
        F += ['  ret void', '']
        ft = _module(text, fn, F, sm66).split('\n')
        if n0 is not None:
            at = next(k for k, l in enumerate(ft) if l.startswith('define '))
            ft.insert(at, '@sp.mcount = addrspace(3) global [2 x i32] undef, align 4')
        info['f'] = '\n'.join(ft)
    if draw:
        info['pixel'] = True
        info['inst_row'] = inst_row
        if vs:
            info['vertex'] = True
        if loop_h:
            # Part F (0.95.0): the draw as the application made it, each
            # invocation writing what B left in its node, or discarding.
            F = ['sp.bentry:']
            prologue(F, 'B')
            raw_load(F, addr(F, w_done), '%sp.fd')
            raw_load(F, addr(F, w_disc), '%sp.fx')
            F += ['  %sp.fd1 = icmp ne i32 %sp.fd, 0', '  %sp.fx1 = icmp eq i32 %sp.fx, 0',
                  '  %sp.fok = and i1 %sp.fd1, %sp.fx1', '  br i1 %sp.fok, label %sp.fout, label %sp.fdis', '',
                  'sp.fdis:'] + (['  call void @dx.op.discard(i32 82, i1 true)  ; Discard(condition)'] if ps else []) + [
                  '  ret void', '', 'sp.fout:']
            for sid, row, col, ov, ty in outs:
                w = fresh('w')
                raw_load(F, addr(F, outw[(sid, row, col)]), w)
                v = fresh('v')
                from_words(F, v, ty, [w])
                F.append('  call void @dx.op.storeOutput.%s(i32 5, i32 %d, i32 %d, i8 %d, %s %s)  '
                         '; StoreOutput(outputSigId,rowIndex,colIndex,value)' % (ov, sid, row, col, ty, v))
            F += ['  ret void', '']
            info['f'] = _module(text, fn, F, sm66)
            # B writes no output in a loop: it goes without them, as A does.
            return (_ps_entry(_module(text, fn, A, sm66), False), _ps_entry(_module(text, fn, Q, sm66), True, True),
                    _ps_entry(_module(text, fn, Bt, sm66), False), info)
        return (_ps_entry(_module(text, fn, A, sm66), False), _ps_entry(_module(text, fn, Q, sm66), True, True),
                _module(text, fn, Bt, sm66), info)
    return (_module(text, fn, A, sm66), _module(text, fn, Q, sm66), _module(text, fn, Bt, sm66), info)


def _module(text, fn, body, sm66):
    """The module with `body` as its function, the scratch buffer declared."""
    lines = text.split('\n')
    head = lines[:fn.index + 1]
    tail = lines[fn.end_index:]
    while body and body[-1] == '':
        body.pop()
    out = head + body + tail
    # Declarations, types and the scratch buffer's record.
    import rghost
    have = '\n'.join(out)
    decls = [
        ('@dx.op.rawBufferLoad.i32(', 'declare %s @dx.op.rawBufferLoad.i32(i32, %s, i32, i32, i8, i32) #RQRO'
         % (RESRET, HANDLE_TYPE)),
        ('@dx.op.rawBufferStore.i32(', 'declare void @dx.op.rawBufferStore.i32(i32, %s, i32, i32, i32, i32, '
         'i32, i32, i8, i32) #RQNW' % HANDLE_TYPE),
        ('@dx.op.groupId.i32(', 'declare i32 @dx.op.groupId.i32(i32, i32) #RQNONE'),
        ('@dx.op.flattenedThreadIdInGroup.i32(', 'declare i32 @dx.op.flattenedThreadIdInGroup.i32(i32) #RQNONE'),
        ('@dx.op.barrier(', 'declare void @dx.op.barrier(i32, i32) #SPBAR'),
        # A pixel shader's parts (0.91.0).
        ('@dx.op.atomicBinOp.i32(', 'declare i32 @dx.op.atomicBinOp.i32(i32, %s, i32, i32, i32, i32, i32) #RQNW'
         % HANDLE_TYPE),
        ('@dx.op.threadId.i32(', 'declare i32 @dx.op.threadId.i32(i32, i32) #RQNONE'),
        ('@dx.op.loadInput.f32(', 'declare float @dx.op.loadInput.f32(i32, i32, i32, i8, i32) #RQNONE'),
        ('@dx.op.loadInput.i32(', 'declare i32 @dx.op.loadInput.i32(i32, i32, i32, i8, i32) #RQNONE'),
        ('@dx.op.sampleIndex.i32(', 'declare i32 @dx.op.sampleIndex.i32(i32) #RQNONE'),
        ('@dx.op.discard(', 'declare void @dx.op.discard(i32, i1) #RQNW'),
        # Helper nodes (0.94.0).
        ('@dx.op.quadOp.f32(', 'declare float @dx.op.quadOp.f32(i32, float, i8) #RQNW'),
        ('@dx.op.quadOp.i32(', 'declare i32 @dx.op.quadOp.i32(i32, i32, i8) #RQNW'),
        # The draw's root constant (0.94.0).
        ('@dx.op.cbufferLoadLegacy.i32(', 'declare %%dx.types.CBufRet.i32 @dx.op.cbufferLoadLegacy.i32(i32, '
         '%s, i32) #RQRO' % HANDLE_TYPE),
    ]
    if sm66:
        decls += [('@dx.op.createHandleFromBinding(', 'declare %s @dx.op.createHandleFromBinding(i32, '
                   '%%dx.types.ResBind, i32, i1) #RQNONE' % HANDLE_TYPE),
                  ('@dx.op.annotateHandle(', 'declare %s @dx.op.annotateHandle(i32, %s, '
                   '%%dx.types.ResourceProperties) #RQNONE' % (HANDLE_TYPE, HANDLE_TYPE))]
    else:
        decls += [('@dx.op.createHandle(', 'declare %s @dx.op.createHandle(i32, i8, i32, i32, i1) #RQRO'
                   % HANDLE_TYPE)]
    adds = []
    for key, d in decls:
        declared = any(l.startswith('declare ') and key in l for l in out)
        if not declared and ('call ' in have and key in have):
            adds += ['', '; Function Attrs: ' + _ATTR_TEXT[d.rsplit(' ', 1)[1]], d]
    out = rghost._drop_unused_declarations(out)
    # A groupshared variable this part no longer touches is an unused
    # internal declaration.
    fbody = '\n'.join(body)
    out = [l for l in out
           if not (re.match(r'^(@"[^"]+"|@[\w.$-]+) = .*addrspace\(3\) global', l) and
                   re.match(r'^(@"[^"]+"|@[\w.$-]+)', l).group(1) not in fbody)]
    at = max(k for k, l in enumerate(out) if l.startswith('declare ') or l == '}')
    out[at + 1:at + 1] = adds
    types = []
    for t, d in [(RESRET, '%s = type { i32, i32, i32, i32, i32 }' % RESRET)] + (
            [('%dx.types.ResBind', '%dx.types.ResBind = type { i32, i32, i32, i8 }'),
             ('%dx.types.ResourceProperties', '%dx.types.ResourceProperties = type { i32, i32 }')]
            if sm66 else []) + [(RAB, '%s = type { i32 }' % RAB)] + (
            [('%dx.types.CBufRet.i32', '%dx.types.CBufRet.i32 = type { i32, i32, i32, i32 }'),
             (DRAWCB, '%s = type { i32 }' % DRAWCB)] if '%sp.cb ' in have else []):
        if not any(l.startswith(t + ' = type') for l in out):
            types.append(d)
    last_type = max(k for k, l in enumerate(out) if re.match(r'^%[\w."<>, -]+ = type ', l))
    out[last_type + 1:last_type + 1] = types
    text2 = '\n'.join(out)
    text2 = _drop_unused_resources(text2, fbody, sm66)
    text2 = _scratch_record(text2)
    if '%sp.cb ' in text2:
        text2 = _draw_record(text2)
    if '#SPBAR' in text2:
        bm = re.search(r'^declare void @dx\.op\.barrier\(i32, i32\) (#\d+)', text2, re.M)
        body = 'noduplicate nounwind'
        am = re.search(r'^attributes (#\d+) = \{ %s \}' % body, text2, re.M)
        if am:
            text2 = text2.replace('#SPBAR', am.group(1))
        else:
            ids = [int(x) for x in re.findall(r'^attributes #(\d+) = ', text2, re.M)]
            nid = max(ids) + 1 if ids else 0
            ls = text2.split('\n')
            last = max(k for k, l in enumerate(ls) if l.startswith('attributes #'))
            ls.insert(last + 1, 'attributes #%d = { %s }' % (nid, body))
            text2 = '\n'.join(ls).replace('#SPBAR', '#%d' % nid)
    return _resolve_attrs(text2)


# What the "; Function Attrs:" line before an added declaration says, which
# the lowering reads when it drops a declaration it no longer needs.
_ATTR_TEXT = {'#RQRO': 'nounwind readonly', '#RQNW': 'nounwind', '#RQNONE': 'nounwind readnone',
              '#SPBAR': 'noduplicate nounwind'}


def _drop_unused_resources(text, fbody, sm66):
    """A resource the part makes no handle for leaves its records, the rest
    renumbered (at 6.5 their handles' range ids with them): lowered into a
    library an unused one is an unused global, which the validator refuses."""
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    res = re.search(r'^!dx\.resources = !\{!(\d+)\}', text, re.M)
    if not res:
        return text
    rid = int(res.group(1))
    groups = split_args(md[rid])
    nodes = {}
    remap = {}
    for c, g in enumerate(groups):
        if g == 'null':
            continue
        recs = split_args(md[int(g[1:])])
        kept = []
        for r in recs:
            f = split_args(md[int(r[1:])])
            old = int(f[0].split()[1])
            if sm66:
                lo, space = f[4].split()[1], f[3].split()[1]
                used = re.search(r'%%dx\.types\.ResBind \{ i32 %s, i32 [^,]+, i32 %s, i8 %d \}' % (lo, space, c),
                                 fbody) or (lo == '0' and space == '0' and c == 0 and
                                            '%dx.types.ResBind zeroinitializer' in fbody)
            else:
                used = re.search(r'@dx\.op\.createHandle\(i32 57, i8 %d, i32 %d,' % (c, old), fbody)
            if not used:
                continue
            new = len(kept)
            kept.append(r)
            remap[(c, old)] = new
            if new != old:
                nodes[int(r[1:])] = ', '.join(['i32 %d' % new] + f[1:])
        if len(kept) != len(recs):
            if kept:
                nodes[int(g[1:])] = ', '.join(kept)
            else:
                groups[c] = 'null'
    nodes[rid] = ', '.join(groups)
    out = []
    for l in text.split('\n'):
        m = re.match(r'^!(\d+) = !\{', l)
        if m and int(m.group(1)) in nodes:
            l = '!%s = !{%s}' % (m.group(1), nodes[int(m.group(1))])
        out.append(l)
    text = '\n'.join(out)
    if not sm66:
        text = re.sub(r'(@dx\.op\.createHandle\(i32 57, i8 (\d), i32 )(\d+),',
                      lambda m: '%s%d,' % (m.group(1), remap.get((int(m.group(2)), int(m.group(3))),
                                                                 int(m.group(3)))),
                      text)
    return text


DRAWCB = '%sp.drawcb'


def _draw_record(text):
    """The draw's root constant's CBV record (0.94.0), b0 in the split's
    space, 4 bytes, after the module's own CBVs (shape from DXC)."""
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    nxt = max(md) + 1
    res = re.search(r'^!dx\.resources = !\{!(\d+)\}', text, re.M)
    rid = int(res.group(1))
    groups = split_args(md[rid])
    cbvs = [] if groups[2] == 'null' else split_args(md[int(groups[2][1:])])
    added = ['!%d = !{i32 %d, %s* undef, !"", i32 %d, i32 0, i32 1, i32 4, null}' % (nxt, len(cbvs), DRAWCB, SPACE),
             '!%d = !{%s}' % (nxt + 1, ', '.join(cbvs + ['!%d' % nxt]))]
    text = text.replace('@CBVID@', str(len(cbvs)))
    groups[2] = '!%d' % (nxt + 1)
    text = '\n'.join('!%d = !{%s}' % (rid, ', '.join(groups)) if re.match(r'^!%d = !\{' % rid, l) else l
                     for l in text.split('\n'))
    return text.rstrip('\n') + '\n' + '\n'.join(added) + '\n'


def _scratch_record(text):
    """The scratch buffer's UAV record, after the module's own UAVs; the
    handle at 6.5 names its range id."""
    md = dict((int(a), b) for a, b in re.findall(r'^!(\d+) = (?:distinct )?!\{(.*)\}\s*$', text, re.M))
    nxt = [max(md) + 1]
    added = []

    def node(body):
        nid = nxt[0]
        nxt[0] += 1
        added.append('!%d = !{%s}' % (nid, body))
        return nid

    def rewrite(t, nid, body):
        return '\n'.join('!%d = !{%s}' % (nid, body) if re.match(r'^!%d = !\{' % nid, l) else l
                         for l in t.split('\n'))

    res = re.search(r'^!dx\.resources = !\{!(\d+)\}', text, re.M)
    if not res:
        raise Unsupported('a compute shader with no resources')
    rid = int(res.group(1))
    groups = split_args(md[rid])
    uavs = [] if groups[1] == 'null' else split_args(md[int(groups[1][1:])])
    rec = node('i32 %d, %s* undef, !"", i32 %d, i32 0, i32 1, i32 11, i1 false, i1 false, i1 false, null'
               % (len(uavs), RAB, SPACE))
    text = text.replace('@UAVID@', str(len(uavs)))
    lst = node(', '.join(uavs + ['!%d' % rec]))
    groups[1] = '!%d' % lst
    text = rewrite(text, rid, ', '.join(groups))
    return text.rstrip('\n') + '\n' + '\n'.join(added) + '\n'
