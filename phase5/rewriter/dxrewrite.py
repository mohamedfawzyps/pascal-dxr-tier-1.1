#!/usr/bin/env python3
"""Automated RayQuery to TraceRay lowering. Analysis front end.

    python phase5/rewriter/dxrewrite.py analyze <in.ll>
    python phase5/rewriter/dxrewrite.py lower   <in.ll> <out.ll>

Prints what the analysis found, so it can be checked against the hand
lowerings in phase5/hand before any transform is built on top of it. Nothing
here matches on instruction text; every site is found structurally.
"""

import io
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                '..', 'hand'))

from dxil import Module
from llnorm import normalize
import rayquery
import lower
import nvapi


def cmd_analyze(path):
    text = normalize(io.open(path, encoding='utf-8').read())
    try:
        text = nvapi.fold(text)
    except rayquery.Unsupported as e:
        print('\n-- %s --\n   UNSUPPORTED            : %s' % (path, e))
        return 2
    mod = Module(text)
    print('\n-- %s --' % path)
    print('   functions              : %s'
          % ', '.join(f.name for f in mod.functions))

    try:
        q = rayquery.analyze(mod)
    except rayquery.Unsupported as e:
        print('   UNSUPPORTED            : %s' % e)
        return 2

    num, desc = q.pattern()
    print('   entry function         : %s' % q.fn.name)
    print('   query handle           : %s' % q.handle)
    print('   template flags         : %d (%s)'
          % (q.const_flags, rayquery.flag_names(q.const_flags)))
    print('   TraceRayInline flags   : %d (%s)'
          % (q.dyn_flags, rayquery.flag_names(q.dyn_flags)))
    print('   combined ray flags     : %d (%s)'
          % (q.ray_flags, rayquery.flag_names(q.ray_flags)))
    print('   acceleration structure : %s' % q.as_handle)
    ra = q.ray_args
    print('   ray                    : mask %s, tmin %s, tmax %s'
          % (ra['mask'], ra['tmin'], ra['tmax']))
    print('   Proceed calls          : %d in %s'
          % (len(q.proceeds), ', '.join(b.label or '<entry>' for b, _ in q.proceeds)))
    if q.loop:
        header, latch, body = q.loop
        print('   rotated Proceed loop   : header %s, latch %s' % (header, latch))
        print('   any-hit body blocks    : %s'
              % ', '.join(sorted(body - {latch})))
    else:
        print('   rotated Proceed loop   : none')
    print('   commits                : %d' % len(q.commits))
    print('   candidate accessors    : %s'
          % (', '.join(rayquery.KNOWN[i.dxop] for _, i in q.candidate_ops) or 'none'))
    print('   committed accessors    : %s'
          % (', '.join(rayquery.KNOWN[i.dxop] for _, i in q.committed_ops) or 'none'))
    print('   PATTERN                : %d, %s' % (num, desc))
    print('   any-hit shader needed  : %s' % ('yes' if q.needs_anyhit else 'no'))
    return 0


def cmd_lowerraygen(src, raygen, dst, stripped):
    """RayQuery in an application's raygen (0.80.0): see rghost.py."""
    import rghost
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        cs = rghost.raygen_as_cs(text, raygen)
        st = rghost.strip_function(text, raygen)
        mod = Module(nvapi.fold(cs))
        q = rayquery.analyze(mod)
        out = lower.lower(mod, q, rghost.exports(raygen))
        out = rghost.restore_function(out, cs, text, raygen)
    except (rayquery.Unsupported, lower.LowerError) as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    if st is not None:
        with io.open(stripped, 'w', encoding='utf-8', newline='\n') as f:
            f.write(st)
    print('lowered %s -> %s (%s)%s' % (raygen, dst, q.pattern_desc,
                                       '' if st is not None else ", the library's only shader"))
    return 0


def cmd_pointraygen(src, dst, queries, mult):
    """A lowered raygen library made ready for the application's pipeline
    (0.81.0): see point_queries in rghost.py. One scene slot."""
    import rghost
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        out = rghost.point_queries(text, queries, mult)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('pointed %s -> %s' % (src, dst))
    return 0


def cmd_instvs(src, dst, row):
    """The vertex shader before a split pixel shader, writing its instance at
    `row` (0.92.0): see split.instance_vs."""
    import split
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        out = split.instance_vs(text, row)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('instance %s -> %s at row %d (outputs took %d rows)' % (src, dst, row, split.vs_rows(text)))
    return 0


def cmd_tessstage(kind, src, dst, row_in, row_out):
    """A hull shader passing the instance on, or a domain shader writing its
    domain point (0.99.0): see split.hs_inst and split.ds_tess."""
    import split
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        out = (split.hs_inst if kind == 'hsinst' else split.ds_tess)(text, row_in, row_out)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('%s %s -> %s, in at row %d, out at row %d' % (kind, src, dst, row_in, row_out))
    return 0


def cmd_quiet(src, dst):
    """A stage's UAV writes removed, for a split pixel shader's passes
    before its last (0.103.0): see split.quiet_stage."""
    import split
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        out = split.quiet_stage(text)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('quiet %s -> %s' % (src, dst))
    return 0


def cmd_tessgs(ds, ps, dst, row_tess, row_key, prim, rot=0, all_outputs=False):
    """The pass-through geometry shader the shim adds behind tessellation
    (0.99.0): see split.tess_gs."""
    import split
    dtext = normalize(io.open(ds, encoding='utf-8').read())
    ptext = normalize(io.open(ps, encoding='utf-8').read())
    try:
        out = split.tess_gs(dtext, ptext, row_tess, row_key, prim, rot, all_outputs)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('tessgs %s + %s -> %s, the domain point in at row %d, the key out at row %d' % (ds, ps, dst, row_tess,
                                                                                         row_key))
    return 0


def cmd_gskey(src, dst, row_in, row_out, tess=False):
    """The geometry shader before a split pixel shader, writing the key
    (0.98.0): see split.gs_key."""
    import split
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        out = split.gs_key(text, row_in, row_out, tess)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('key %s -> %s, the instance in at row %d, the key out at row %d (inputs %d rows, outputs %d)'
          % (src, dst, row_in, row_out, split.in_rows(text), split.vs_rows(text)))
    return 0


def cmd_mskey(src, dst, row):
    """The mesh shader before a split pixel shader, writing the key
    (0.108.0): see split.ms_key; `row` the key's row at the pixel shader."""
    import split
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        out = split.ms_key(text, row)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('key %s -> %s, the key out at row %d (outputs %d rows)' % (src, dst, row, split.mesh_rows(text)))
    return 0


def cmd_scratchreg(src, dst, reg):
    """A split part's node pool moved to u`reg` (0.101.0): see
    split.scratch_reg."""
    import split
    text = io.open(src, encoding='utf-8').read()
    try:
        out = split.scratch_reg(text, reg)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('scratchreg %s -> %s, the scratch buffer at u%d' % (src, dst, reg))
    return 0


def cmd_split(src, a, q, b, vsrows=0, gs=False, tess=False):
    """A RayQuery compute shader beside groupshared memory, barriers or wave
    ops, split at its query (0.84.0): see split.py. `vsrows`: the rows the
    vertex shader's outputs take, for a pixel shader (0.92.0)."""
    import split
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        # Folded first, as the proxy does: the NVAPI fold and the stepping of
        # a query whose Proceed body the split must run in compute (0.90.0).
        parts = split.split(nvapi.fold(text), vsrows=vsrows, gs=gs, tess=tess)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    for path, t in zip((a, q, b), parts[:3]):
        with io.open(path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(t)
    i = parts[3]
    if 'f' in i:   # a pixel shader's query in a loop: part F beside B (0.95.0)
        with io.open(b + '.f', 'w', encoding='utf-8', newline='\n') as f:
            f.write(i['f'])
    print('split %s: %d dwords a thread (%d values stored), %d a group (%s)%s'
          % (src, i['K'], i['stored'], i['G'], ', '.join(i['saved']) or 'no groupshared saved',
             ', in a loop' if i.get('loop') else '') +
          (', the instance at row %d' % i['inst_row'] if i.get('pixel') else ''))
    return 0


def cmd_lower(src, dst):
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        mod = Module(nvapi.fold(text))
        q = rayquery.analyze(mod)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    try:
        out = lower.lower(mod, q)
    except (rayquery.Unsupported, lower.LowerError) as e:
        # A traceback is not "failing loudly" in any useful sense. Anything the
        # lowering cannot do has to come out as a refusal the caller can read.
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    io.open(dst, 'w', encoding='utf-8', newline='\n').write(out)
    print('lowered %s -> %s (pattern %d, %s)'
          % (src, dst, q.pattern_num, q.pattern_desc))
    return 0


def cmd_ascapture(src, dst):
    """The amplification shader in front of a split RayQuery mesh shader as
    a compute shader writing its DispatchMesh to the capture buffer
    (0.113.0): see asfed.py."""
    import asfed
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        out, pb = asfed.as_capture(text)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('capture %s: payload %d bytes' % (src, pb))
    return 0


def cmd_aspartcapture(src, dst):
    """Part B of a RayQuery amplification shader's split as the capture in
    front of a split RayQuery mesh shader (0.118.0): see asfed.py."""
    import asfed
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        out, pb = asfed.as_capture_part(text)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('part capture %s: payload %d bytes' % (src, pb))
    return 0


def cmd_asreplay(src, dst, K, NT, G):
    """The shim's amplification shader for the draw of a split RayQuery
    mesh shader's part B (0.113.0): see asfed.py."""
    import asfed
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        out, pb = asfed.as_replay(text, K, NT, G)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('replay %s: payload %d bytes' % (src, pb))
    return 0


def cmd_askey(src, dst):
    """An amplification shader in front of a mesh shader with no query,
    before a split RayQuery pixel shader (0.122.0): see asfed.as_key."""
    import asfed
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        out = asfed.as_key(text)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('amplification key %s -> %s' % (src, dst))
    return 0


def cmd_msaskey(src, dst, row):
    """The mesh shader behind it (0.122.0): asfed.ms_askey, then
    split.ms_key at `row`."""
    import asfed
    import split
    text = normalize(io.open(src, encoding='utf-8').read())
    try:
        out = split.ms_key(asfed.ms_askey(text), row)
    except rayquery.Unsupported as e:
        sys.stderr.write('REFUSED: %s\n' % e)
        return 2
    with io.open(dst, 'w', encoding='utf-8', newline='\n') as f:
        f.write(out)
    print('mesh key behind an amplification shader %s -> %s, at row %d' % (src, dst, row))
    return 0


def main(argv):
    if len(argv) >= 4 and argv[1] == 'askey':
        return cmd_askey(argv[2], argv[3])
    if len(argv) >= 5 and argv[1] == 'msaskey':
        return cmd_msaskey(argv[2], argv[3], int(argv[4]))
    if len(argv) >= 3 and argv[1] == 'analyze':
        return cmd_analyze(argv[2])
    if len(argv) >= 4 and argv[1] == 'lower':
        return cmd_lower(argv[2], argv[3])
    if len(argv) >= 6 and argv[1] == 'lowerraygen':
        return cmd_lowerraygen(argv[2], argv[3], argv[4], argv[5])
    if len(argv) >= 6 and argv[1] == 'split':
        return cmd_split(argv[2], argv[3], argv[4], argv[5], int(argv[6]) if len(argv) >= 7 else 0,
                         len(argv) >= 8 and argv[7] == 'gs', len(argv) >= 8 and argv[7] == 'tess')
    if len(argv) >= 5 and argv[1] == 'scratchreg':
        return cmd_scratchreg(argv[2], argv[3], int(argv[4]))
    if len(argv) >= 5 and argv[1] == 'mskey':
        return cmd_mskey(argv[2], argv[3], int(argv[4]))
    if len(argv) >= 6 and argv[1] == 'gskey':
        return cmd_gskey(argv[2], argv[3], int(argv[4]), int(argv[5]), len(argv) >= 7 and argv[6] == 'tess')
    if len(argv) >= 6 and argv[1] in ('hsinst', 'dstess'):
        return cmd_tessstage(argv[1], argv[2], argv[3], int(argv[4]), int(argv[5]))
    if len(argv) >= 4 and argv[1] == 'quiet':
        return cmd_quiet(argv[2], argv[3])
    if len(argv) >= 8 and argv[1] == 'tessgs':
        # 0.102.0: [rot] [all]
        return cmd_tessgs(argv[2], argv[3], argv[4], int(argv[5]), int(argv[6]), argv[7],
                          int(argv[8]) if len(argv) > 8 else 0, len(argv) > 9 and argv[9] == 'all')
    if len(argv) >= 5 and argv[1] == 'instvs':
        return cmd_instvs(argv[2], argv[3], int(argv[4]))
    if len(argv) >= 4 and argv[1] == 'ascapture':
        return cmd_ascapture(argv[2], argv[3])
    if len(argv) >= 4 and argv[1] == 'aspartcapture':
        return cmd_aspartcapture(argv[2], argv[3])
    if len(argv) >= 7 and argv[1] == 'asreplay':
        return cmd_asreplay(argv[2], argv[3], int(argv[4]), int(argv[5]), int(argv[6]))
    if len(argv) >= 6 and argv[1] == 'pointraygen':
        return cmd_pointraygen(argv[2], argv[3], int(argv[4]), int(argv[5]))
    print(__doc__)
    return 1


if __name__ == '__main__':
    sys.exit(main(sys.argv))
