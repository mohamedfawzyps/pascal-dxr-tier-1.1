#!/usr/bin/env python3
"""Prove the analysis refuses what it should refuse.

The brief is explicit: detect the cases with no valid lowering and fail loudly
rather than produce wrong output. An analysis that never says no is worth as
little as one that never finds anything, so each refusal is provoked here by
mutating a known-good input.

    python phase5/rewriter/test_reject.py
"""

import io
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, '..', 'hand'))

from dxil import Module
from llnorm import normalize
import rayquery
import lower
import nvapi

OPAQUE = os.path.join('phase5', 'dxil', 'rayquery_opaque.ll')
ALPHA = os.path.join('phase5', 'dxil', 'rayquery_alpha.ll')
INDEP = os.path.join('phase5', 'cases', 'rayquery_indep.ll')
IDS = os.path.join('phase5', 'cases', 'rayquery_ids.ll')


def load(path):
    return normalize(io.open(path, encoding='utf-8').read())


def expect_ok(name, text):
    try:
        q = rayquery.analyze(Module(text))
        print('  ok       %-34s pattern %d' % (name, q.pattern()[0]))
        return True
    except rayquery.Unsupported as e:
        print('  FAILED   %-34s unexpectedly refused: %s' % (name, e))
        return False


def expect_reject(name, text, must_mention):
    try:
        rayquery.analyze(Module(text))
        print('  FAILED   %-34s was ACCEPTED, should have been refused' % name)
        return False
    except rayquery.Unsupported as e:
        if must_mention.lower() not in str(e).lower():
            print('  FAILED   %-34s refused for the wrong reason: %s'
                  % (name, e))
            return False
        print('  refused  %-34s %s' % (name, str(e).split('.')[0][:52]))
        return True


def expect_attrs(name, text):
    """The generated shaders must carry the module's OWN attribute numbers.

    Every shader this project wrote is numbered #0 readnone, #1 nounwind,
    #2 nounwind readonly by DXC, and the lowering hardcoded those. A real
    Unreal module numbers #1 and #2 the other way round and has no #3 at all,
    so AnyHitNull came out marked #3 with no such group, IgnoreHit was
    therefore not noreturn, and the `unreachable` after it was rejected by the
    validator. The message named the instruction, not the attribute.

    Nothing in the suite could catch that, because every input here agrees
    with the hardcoded numbers. This rewrites them the other way round first.
    """
    swapped = (text.replace('attributes #1 = { nounwind }',
                            'attributes #1 = { nounwind readonly }')
                   .replace('attributes #2 = { nounwind readonly }',
                            'attributes #2 = { nounwind }'))
    if swapped == text:
        print('  FAILED   %-34s the input did not have the numbering this '
              'rewrites; the check applied to nothing' % name)
        return False
    m = Module(swapped)
    q = rayquery.analyze(m)
    out = lower.lower(m, q)

    groups = dict((b.strip(), int(n))
                  for n, b in re.findall(
                      r'(?m)^attributes #(\d+) = \{ (.*) \}$', out))
    want = {'AnyHitNull': 'noreturn nounwind',
            'AnyHit': 'nounwind',
            'ClosestHit': 'nounwind'}
    for fn, body in want.items():
        if body not in groups:
            print('  FAILED   %-34s no attribute group for %r' % (name, body))
            return False
        mm = re.search(r'(?m)^define void @%s\(.*\) #(\d+) \{$' % fn, out)
        if not mm:
            continue
        if int(mm.group(1)) != groups[body]:
            print('  FAILED   %-34s %s is #%s, but %r is #%d'
                  % (name, fn, mm.group(1), body, groups[body]))
            return False
    print('  ok       %-34s attribute groups resolved, not assumed' % name)
    return True


def expect_pattern(name, text, want):
    """Accepted AND classified as `want`.

    Plain acceptance is too weak for a case that used to be refused: falling
    back to a NEIGHBOURING pattern would still be accepted and would still be
    wrong.
    """
    try:
        q = rayquery.analyze(Module(text))
        got = q.pattern()[0]
        if got != want:
            print('  FAILED   %-34s pattern %d, expected %d' % (name, got, want))
            return False
        print('  ok       %-34s pattern %d' % (name, got))
        return True
    except rayquery.Unsupported as e:
        print('  FAILED   %-34s unexpectedly refused: %s' % (name, e))
        return False


def expect_lower_reject(name, text, must_mention):
    """Refused by the LOWERING rather than by the analysis.

    Some refusals live in lower.py, because they are about whether the loop
    body can be transplanted rather than about what the query does. They were
    not covered here at all until a new one needed proving reachable.
    """
    try:
        m = Module(nvapi.fold(text))   # the pre-passes, as the product runs them
        q = rayquery.analyze(m)
        lower.lower(m, q)
        print('  FAILED   %-34s was LOWERED, should have been refused' % name)
        return False
    except rayquery.Unsupported as e:
        if must_mention.lower() not in str(e).lower():
            print('  FAILED   %-34s refused for the wrong reason: %s' % (name, e))
            return False
        print('  refused  %-34s %s' % (name, str(e).split(';')[0][:52]))
        return True


def expect_lower_ok(name, text):
    """LOWERED, where it used to be refused."""
    try:
        m = Module(nvapi.fold(text))   # the pre-passes, as the product runs them
        lower.lower(m, rayquery.analyze(m))
        print('  ok       %-34s lowered' % name)
        return True
    except rayquery.Unsupported as e:
        print('  FAILED   %-34s refused: %s' % (name, e))
        return False


DXRW = os.path.join('phase5out', 'dxrw.exe')


def raygen_checks(f, path, fn='RayGen'):
    """lowerraygen in both rewriters, compared, and both outputs validated."""
    import subprocess
    import tempfile
    import rghost
    name = '%s RayQuery (%s)' % ('raygen' if fn == 'RayGen' else fn, f)
    d = tempfile.mkdtemp()
    py = [os.path.join(d, 'p_low.ll'), os.path.join(d, 'p_strip.ll')]
    cc = [os.path.join(d, 'c_low.ll'), os.path.join(d, 'c_strip.ll')]
    r1 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'),
                         'lowerraygen', path, fn] + py, capture_output=True, text=True)
    r2 = subprocess.run([DXRW, 'lowerraygen', path, fn] + cc, capture_output=True, text=True)
    if r1.returncode or r2.returncode:
        print('  FAILED   %-34s %s %s' % (name, r1.stderr.strip()[:60], r2.stderr.strip()[:60]))
        return False
    same = all(io.open(a, encoding='utf-8').read() == io.open(b, encoding='utf-8').read()
               for a, b in zip(py, cc))
    valid = []
    for k, p in enumerate(py):
        text = io.open(p, encoding='utf-8').read()
        for attempt in range(2):
            with io.open(p, 'w', encoding='utf-8', newline='\n') as h:
                h.write(text)
            r = subprocess.run([os.path.join('phase5out', 'dxilrt.exe'), 'asm', p, p + '.dxil'],
                               capture_output=True, text=True)
            said = r.stdout + r.stderr
            if 'validated and signed ok' in said:
                valid.append(True)
                break
            fixed = rghost.fix_flags(text, said) if k == 1 else None
            if fixed is None:
                valid.append(False)
                break
            text = fixed
        else:
            valid.append(False)
    low = io.open(py[0], encoding='utf-8').read()
    # A closest-hit or miss (0.82.0) traces nothing of its own here, and gets
    # its parameters back.
    own = fn == 'RayGen'
    shaped = ('define void @%s(' % fn in low and 'dxr11_rq_%s_' % fn in low and
              (not own or '@dx.op.traceRay.struct.Pay(' in low) and 'rayQuery_' not in low and
              (own or 'define void @%s()' % fn not in low))
    # pointraygen (0.81.0): the lowered library as the proxy hands it to the
    # driver, the miss index read at run time and the lowered call alone
    # pointed at the shim's scene copy.
    pp, pc = os.path.join(d, 'p_pt.ll'), os.path.join(d, 'c_pt.ll')
    # The lowered call's multiplier, as the lowering wrote it (1 with record data).
    mm = re.search(r'call void @dx\.op\.traceRay\.struct\.Payload\(i32 157, [^,]+, i32 [^,]+, '
                   r'i32 [^,]+, i32 [^,]+, i32 (\d+),', low)
    mult = mm.group(1) if mm else '0'
    slots = []
    r3 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'),
                         'pointraygen', py[0], pp, '1', mult] + slots, capture_output=True, text=True)
    r4 = subprocess.run([DXRW, 'pointraygen', cc[0], pc, '1', mult] + slots, capture_output=True, text=True)
    pointed = not r3.returncode and not r4.returncode and \
        io.open(pp, encoding='utf-8').read() == io.open(pc, encoding='utf-8').read()
    if pointed:
        pt = io.open(pp, encoding='utf-8').read()
        r = subprocess.run([os.path.join('phase5out', 'dxilrt.exe'), 'asm', pp, pp + '.dxil'],
                           capture_output=True, text=True)
        pointed = ('validated and signed ok' in r.stdout + r.stderr and '@dxr11.tlas' in pt and
                   ', i32 %rgq.r0, i32 %rgq.tot0, i32 %rgq.ms0' in pt and
                   '%rgq.r0 = add i32 %rgq.base0, ' in pt and
                   '@dxr11.gi' in pt and (not own or '@dx.op.traceRay.struct.Pay(' in pt))
    good = same and all(valid) and shaped and pointed
    print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', name,
                             ('identical, both valid, the app\'s TraceRay kept, pointed' if own else
                              'identical, both valid, its signature back, pointed') if good else
                             'identical=%s valid=%s shaped=%s pointed=%s' % (same, valid, shaped, pointed)))
    return good


def instvs_checks(f, path, row, cmd='instvs', rows=None):
    """The vertex shader before a split pixel shader, passing the instance on
    (0.92.0), in both rewriters: identical and valid. `cmd` gskey, a geometry
    shader writing the key (0.98.0), `rows` its two rows."""
    import subprocess
    import tempfile
    d = tempfile.mkdtemp()
    py, cc = os.path.join(d, 'p.ll'), os.path.join(d, 'c.ll')
    args = [str(r) for r in (rows if rows else [row])]
    r1 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), cmd, path, py] + args,
                        capture_output=True, text=True)
    r2 = subprocess.run([DXRW, cmd, path, cc] + args, capture_output=True, text=True)
    name = '%s (%s)' % ('instance vs' if cmd == 'instvs' else 'gs key', f)
    if r1.returncode or r2.returncode:
        print('  FAILED   %-34s %s %s' % (name, r1.stderr.strip()[:60], r2.stderr.strip()[:60]))
        return False
    same = io.open(py, encoding='utf-8').read() == io.open(cc, encoding='utf-8').read()
    r = subprocess.run([os.path.join('phase5out', 'dxilrt.exe'), 'asm', py, py + '.dxil'], capture_output=True, text=True)
    valid = 'validated and signed ok' in r.stdout + r.stderr
    good = same and valid
    print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', name,
                             'identical, valid, the instance at row %d' % row if good else
                             'identical=%s valid=%s' % (same, valid)))
    return good


def stage_checks(name, cmd, inputs, args, fix=False):
    """A stage before a split pixel shader rewritten by both rewriters
    (0.99.0: the hull and domain shaders, the pass-through geometry shader,
    a geometry shader behind tessellation): identical and valid. The output
    goes after the `inputs`, the `args` after it."""
    import subprocess
    import tempfile
    d = tempfile.mkdtemp()
    py, cc = os.path.join(d, 'p.ll'), os.path.join(d, 'c.ll')
    r1 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), cmd] + inputs + [py] +
                        args, capture_output=True, text=True)
    r2 = subprocess.run([DXRW, cmd] + inputs + [cc] + args, capture_output=True, text=True)
    if r1.returncode or r2.returncode:
        print('  FAILED   %-34s %s %s' % (name, r1.stderr.strip()[:60], r2.stderr.strip()[:60]))
        return False
    same = io.open(py, encoding='utf-8').read() == io.open(cc, encoding='utf-8').read()
    r = subprocess.run([os.path.join('phase5out', 'dxilrt.exe'), 'asm', py, py + '.dxil'], capture_output=True, text=True)
    valid = 'validated and signed ok' in r.stdout + r.stderr
    # A split's part (0.109.0) still declares the module flags of the shader
    # it came from; the proxy corrects them from the validator, as
    # split_checks does.
    if fix and not valid:
        import rghost
        text = rghost.fix_flags(io.open(py, encoding='utf-8').read(), r.stdout + r.stderr)
        if text is not None:
            fixed = py + '.fixed.ll'
            with io.open(fixed, 'w', encoding='utf-8', newline='\n') as h:
                h.write(text)
            r = subprocess.run([os.path.join('phase5out', 'dxilrt.exe'), 'asm', fixed, fixed + '.dxil'],
                               capture_output=True, text=True)
            valid = 'validated and signed ok' in r.stdout + r.stderr
    good = same and valid
    print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', name,
                             'identical, valid' if good else 'identical=%s valid=%s' % (same, valid)))
    return good, py


def split_checks(f, path, vsrows=None, gs=False):
    """The split at a query (0.84.0) in both rewriters, compared; all three
    parts valid; the query part lowered by both and valid too. `vsrows`: a
    pixel shader's, the rows its vertex shader's outputs take (0.92.0). `gs`
    True behind a geometry shader (0.98.0), 'tess' behind tessellation
    (0.99.0)."""
    import subprocess
    import tempfile
    import rghost
    d = tempfile.mkdtemp()
    py = [os.path.join(d, 'p_%s.ll' % p) for p in 'aqb']
    cc = [os.path.join(d, 'c_%s.ll' % p) for p in 'aqb']
    extra = ([str(vsrows)] if vsrows is not None else []) + ([gs if isinstance(gs, str) else 'gs'] if gs else [])
    r1 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'split', path] + py +
                        extra, capture_output=True, text=True)
    r2 = subprocess.run([DXRW, 'split', path] + cc + extra, capture_output=True, text=True)
    name = 'split (%s%s%s)' % (f, ', vs rows %d' % vsrows if vsrows is not None else '',
                               ', tess' if gs == 'tess' else '')
    if r1.returncode or r2.returncode:
        print('  FAILED   %-34s %s %s' % (name, r1.stderr.strip()[:60], r2.stderr.strip()[:60]))
        return False
    # A pixel shader's query in a loop (0.95.0): part F beside B, compared
    # and validated too.
    if os.path.isfile(py[2] + '.f') or os.path.isfile(cc[2] + '.f'):
        py.append(py[2] + '.f')
        cc.append(cc[2] + '.f')
    same = all(os.path.isfile(a) and os.path.isfile(b) and
               io.open(a, encoding='utf-8').read() == io.open(b, encoding='utf-8').read() for a, b in zip(py, cc))

    def valid(p):
        text = io.open(p, encoding='utf-8').read()
        for attempt in range(2):
            with io.open(p, 'w', encoding='utf-8', newline='\n') as h:
                h.write(text)
            r = subprocess.run([os.path.join('phase5out', 'dxilrt.exe'), 'asm', p, p + '.dxil'],
                               capture_output=True, text=True)
            said = r.stdout + r.stderr
            if 'validated and signed ok' in said:
                return True
            text = rghost.fix_flags(text, said)
            if text is None:
                return False
        return False
    parts = [valid(p) for p in py]
    ql = [os.path.join(d, 'p_ql.ll'), os.path.join(d, 'c_ql.ll')]
    l1 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'lower', py[1], ql[0]],
                        capture_output=True, text=True)
    l2 = subprocess.run([DXRW, 'lower', py[1], ql[1]], capture_output=True, text=True)
    lowered = not l1.returncode and not l2.returncode and \
        io.open(ql[0], encoding='utf-8').read() == io.open(ql[1], encoding='utf-8').read() and valid(ql[0])
    good = same and all(parts) and lowered
    print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', name,
                             'identical, %s parts valid, the query part lowered and valid'
                             % ('four' if len(py) == 4 else 'three') if good else
                             'identical=%s parts=%s lowered=%s' % (same, parts, lowered)))
    return good


def scratch_reg_checks(f, path):
    """A RayQuery vertex shader's split parts with their node pool moved to u1
    (0.101.0, beside a RayQuery pixel shader): both rewriters' moves
    compared, every moved part valid, the moved query part lowered by both
    and valid; and a module with no scratch buffer refused alike."""
    import subprocess
    import tempfile
    import rghost
    d = tempfile.mkdtemp()
    parts = [os.path.join(d, 's_%s.ll' % p) for p in 'aqb']
    r = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'split', path] + parts,
                       capture_output=True, text=True)
    name = 'scratch at u1 (%s)' % f
    if r.returncode:
        print('  FAILED   %-34s %s' % (name, r.stderr.strip()[:60]))
        return False
    if os.path.isfile(parts[2] + '.f'):
        parts.append(parts[2] + '.f')
    same, valid = True, True

    def check(p):
        text = io.open(p, encoding='utf-8').read()
        for attempt in range(2):
            with io.open(p, 'w', encoding='utf-8', newline='\n') as h:
                h.write(text)
            r = subprocess.run([os.path.join('phase5out', 'dxilrt.exe'), 'asm', p, p + '.dxil'],
                               capture_output=True, text=True)
            said = r.stdout + r.stderr
            if 'validated and signed ok' in said:
                return True
            text = rghost.fix_flags(text, said)
            if text is None:
                return False
        return False
    moved = []
    for p in parts:
        py, cc = p + '.py.ll', p + '.cc.ll'
        r1 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'scratchreg', p, py,
                             '1'], capture_output=True, text=True)
        r2 = subprocess.run([DXRW, 'scratchreg', p, cc, '1'], capture_output=True, text=True)
        if r1.returncode or r2.returncode:
            print('  FAILED   %-34s %s %s' % (name, r1.stderr.strip()[:60], r2.stderr.strip()[:60]))
            return False
        same = same and io.open(py, encoding='utf-8').read() == io.open(cc, encoding='utf-8').read()
        moved.append(py)
    valid = all(check(p) for p in moved)
    ql = [os.path.join(d, 'p_ql.ll'), os.path.join(d, 'c_ql.ll')]
    l1 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'lower', moved[1], ql[0]],
                        capture_output=True, text=True)
    l2 = subprocess.run([DXRW, 'lower', moved[1], ql[1]], capture_output=True, text=True)
    lowered = not l1.returncode and not l2.returncode and \
        io.open(ql[0], encoding='utf-8').read() == io.open(ql[1], encoding='utf-8').read() and check(ql[0])
    at_u1 = all(', i32 2147418112, i32 1, i32 1, i32 11, ' in io.open(p, encoding='utf-8').read() for p in moved)
    # A module with no scratch buffer: the original shader.
    r1 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'scratchreg', path,
                         os.path.join(d, 'x1.ll'), '1'], capture_output=True, text=True)
    r2 = subprocess.run([DXRW, 'scratchreg', path, os.path.join(d, 'x2.ll'), '1'], capture_output=True, text=True)
    refused = r1.returncode == 2 and r2.returncode == 2 and r1.stderr.strip() == r2.stderr.strip()
    good = same and valid and lowered and at_u1 and refused
    print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', name,
                             'identical, %d parts valid at u1, the query part lowered and valid, no pool refused'
                             % len(moved) if good else
                             'identical=%s valid=%s lowered=%s u1=%s refused=%s' % (same, valid, lowered, at_u1,
                                                                                    refused)))
    return good


def split_refuses(name, text, must_mention):
    """Both rewriters refuse a split, with the same message."""
    import subprocess
    import tempfile
    d = tempfile.mkdtemp()
    src = os.path.join(d, 'in.ll')
    with io.open(src, 'w', encoding='utf-8', newline='\n') as h:
        h.write(text)
    outs = [os.path.join(d, x) for x in ('a.ll', 'q.ll', 'b.ll')]
    r1 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'split', src] + outs,
                        capture_output=True, text=True)
    r2 = subprocess.run([DXRW, 'split', src] + outs, capture_output=True, text=True)
    good = r1.returncode == 2 and r2.returncode == 2 and must_mention in r1.stderr and \
        r1.stderr.strip() == r2.stderr.strip()
    print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', name,
                             'refused by both: %s' % must_mention if good else
                             'py=%r cpp=%r' % (r1.stderr.strip()[:80], r2.stderr.strip()[:80])))
    return good


def cpp_agrees(name, text, must_mention=None, forbid=None):
    """The C++ port gives the same verdict. Byte-identity compares OUTPUTS, so
    it cannot see a refusal one side has and the other lacks; that is how the
    C++ once lost a Python refusal and nothing noticed. None means it must
    lower, and `forbid`, a pattern, must then not appear in what it wrote."""
    if not os.path.isfile(DXRW):
        print('  FAILED   %-34s %s missing, build_rewriter.bat' % (name, DXRW))
        return False
    import subprocess
    import tempfile
    d = tempfile.mkdtemp()
    src, dst = os.path.join(d, 'in.ll'), os.path.join(d, 'out.ll')
    with io.open(src, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    r = subprocess.run([DXRW, 'lower', src, dst], capture_output=True, text=True)
    said = (r.stdout + r.stderr).strip()
    if must_mention is None:
        good = r.returncode == 0
        if good and forbid:
            with io.open(dst, encoding='utf-8') as f:
                left = re.search(forbid, f.read())
            if left:
                good, said = False, 'left in place: ' + left.group(0)
    else:
        good = r.returncode != 0 and must_mention.lower() in said.lower()
    print('  %s %-34s C++ %s' % ('ok      ' if good else 'FAILED  ', name,
                                 'agrees' if good else 'disagrees: ' + said[:80]))
    return good


def main():
    if not os.path.isfile(OPAQUE):
        sys.exit('run build_phase5.bat first')
    opaque, alpha = load(OPAQUE), load(ALPHA)
    ok = []

    print('\n-- known-good inputs must still pass --')
    ok.append(expect_ok('rayquery_opaque', opaque))
    ok.append(expect_ok('rayquery_alpha', alpha))
    # The independently written shader reads a RESOURCE inside the Proceed
    # loop, which the isolation check used to refuse. A resource handle is not
    # caller state, so this must be accepted; refusing it would block the most
    # common real alpha test there is.
    if os.path.isfile(INDEP):
        ok.append(expect_ok('rayquery_indep (resource in loop)', load(INDEP)))
    if os.path.isfile(IDS):
        ok.append(expect_ok('rayquery_ids (instance + primitive)', load(IDS)))

    # Normalising twice must change nothing. A library the shim rewrote is
    # disassembled and normalised again (the GeometryIndex() variant), and
    # until 0.56.0 an entry block a phi names got its label a second time,
    # which the assembler refuses as "expected instruction opcode".
    entryphi = os.path.join('phase5', 'cases', 'rayquery_entryphi.ll')
    if os.path.isfile(entryphi):
        once = load(entryphi)
        good = normalize(once) == once and once.count('\nbb0:') == 1
        print('  %-8s %-34s %s' % ('ok' if good else 'FAIL', 'normalise twice',
                                   'idempotent, one entry label' if good
                                   else 'the second pass changed the module'))
        ok.append(good)

    print('\n-- cases the brief says have no valid lowering --')

    # RayQuery in a pixel shader: DispatchRays only launches raygen.
    ok.append(expect_reject(
        'pixel shader', opaque.replace('!{!"cs", i32 6, i32 5}',
                                       '!{!"ps", i32 6, i32 5}'),
        'DispatchRays only launches raygen'))

    # Two concurrent queries: TraceRay has one payload, one in-flight trace.
    two = opaque.replace(
        '  %v33 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)',
        '  %v33 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)\n'
        '  %vq2 = call i32 @dx.op.allocateRayQuery(i32 178, i32 1)')
    # This was "two concurrent queries" until 0.43.0, which lowers several
    # queries in one entry point. The mutation adds an allocation that is never
    # traced, which is still refused, for that reason: the sixth test here
    # whose premise moved.
    ok.append(expect_reject('a second query never traced', two, 'never traced'))

    # groupshared: a raygen shader has no thread group.
    gs = opaque.replace(
        '@dx.op.createHandle(i32 57, i8 1',
        '@dx.op.createHandle(i32 57, i8 1', 1)
    gs = gs.replace('%CB = type {', '@shared = addrspace(3) global [4 x i32] undef\n%CB = type {')
    ok.append(expect_reject('groupshared memory', gs, 'no thread group'))

    # Wave intrinsics change lane occupancy when promoted to raygen.
    wave = opaque.replace(
        '  %v34 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %v33)',
        '  %vw = call i32 @dx.op.waveActiveOp.i32(i32 119, i32 %v4, i8 0, i8 0)\n'
        '  %v34 = call i1 @dx.op.rayQuery_Proceed.i1(i32 180, i32 %v33)')
    ok.append(expect_reject('wave intrinsics', wave, 'lane occupancy'))

    print('\n-- shapes this project has not verified --')

    # An opcode we have never seen. Refuse rather than guess: 184 and 185 share
    # one LLVM function, so a near miss here renders the wrong thing silently.
    # 250 is used because it is genuinely unobserved: 191 was this test's
    # example until it turned out to be CandidateTriangleFrontFace.
    # 250 is used because it is genuinely unobserved. This test said 191 until
    # the Unreal survey turned 191 into CandidateTriangleFrontFace, at which
    # point the "unverified" case quietly became a verified one and the check
    # started passing shaders it was written to refuse.
    unknown = opaque.replace(
        '  %v35 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 %v33)',
        '  %v35 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 250, i32 %v33)')
    ok.append(expect_reject('unverified rayQuery opcode', unknown,
                            'refusing rather than guessing'))

    # Committed state read inside the loop. Refused until 0.66.0 ("the any-hit
    # shader is a separate invocation"); now the any-hit keeps it in the
    # payload, so this is an ACCEPTANCE, and the C++ must lower it too.
    inloop = alpha.replace(
        '  %v37 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 185, i32 %v33)',
        '  %vct = call float @dx.op.rayQuery_StateScalar.f32(i32 200, i32 %v33)\n'
        '  %v37 = call i32 @dx.op.rayQuery_StateScalar.i32(i32 185, i32 %v33)')
    ok.append(expect_pattern('committed state read in loop', inloop, 3))
    ok.append(cpp_agrees('committed state read in loop', inloop))

    # No loop and not FORCE_OPAQUE: refused until 0.74.0 as "traversal would
    # yield candidates the shader never inspects". That is what it does: the
    # one Proceed() stops the search at the first non-opaque candidate, and
    # the lowering now says so (a chain of one call, see _find_chain). So
    # this FLIPS to an acceptance, kept so the refusal cannot creep back.
    noflag = opaque.replace('@dx.op.allocateRayQuery(i32 178, i32 1)',
                            '@dx.op.allocateRayQuery(i32 178, i32 0)')
    noflag = noflag.replace('i32 %v33, %dx.types.Handle %v2, i32 1, i32 255',
                            'i32 %v33, %dx.types.Handle %v2, i32 0, i32 255')
    ok.append(expect_pattern('no loop, not FORCE_OPAQUE', noflag, 3))
    ok.append(cpp_agrees('no loop, not FORCE_OPAQUE', noflag))

    # CommittedGeometryIndex FLIPS from a refusal to an acceptance, and the
    # case is kept rather than deleted so the refusal cannot creep back.
    #
    # It was refused for most of this project's life, and the measurement
    # behind that is still true: GeometryIndex() in a DXR 1.0 hit shader is
    # ITSELF a Tier 1.1 feature, such a library sets shader flag 0x2000000, and
    # CreateStateObject on the GTX 1070 returns E_INVALIDARG. What changed is
    # that the answer no longer comes from an intrinsic. The shim builds the
    # shader table, so the geometry index rides in the record as a local root
    # signature constant and the hit shader reads it back. Measured at
    # SFI0 = 0x0: phase5/cases/reference/lib_localroot_ref.hlsl.
    #
    # This is the third time here that a test's premise was a fact about the
    # world and the fact moved. The suite caught it, which is the point.
    if os.path.isfile(IDS):
        geom = load(IDS).replace(
            '@dx.op.rayQuery_StateScalar.i32(i32 207',
            '@dx.op.rayQuery_StateScalar.i32(i32 209')
        ok.append(expect_ok('CommittedGeometryIndex now lowers', geom))

    # Attribute group numbers are the module's, not a constant.
    ok.append(expect_attrs('attribute numbering differs', alpha))

    # A UAV read before the loop, used inside it. This was the BOUNDARY of the
    # recomputable exemption, and a refusal, until 0.42.0: running the load
    # again in the hit shader is not the same read, because another thread may
    # write that location meanwhile (this one reads outBuf[0], which thread 0
    # writes). So the value is not re-read: it is CARRIED in the payload, the
    # value the raygen read, once. The fifth test here whose premise moved;
    # it is kept and flipped, and checks the any-hit takes the value from the
    # payload rather than loading the buffer again.
    UAV = os.path.join('phase5', 'cases', 'refuse_uav_in_loop.ll')
    if os.path.isfile(UAV):
        t = load(UAV)
        name = 'UAV read before the loop, carried'
        try:
            m = Module(t)
            out = lower.lower(m, rayquery.analyze(m))
            ah = re.search(r'(?s)define void @AnyHit\(.*?\n\}', out).group(0)
            carried = re.search(r'= load float, float\* %rq\.pac11', ah)
            reread = 'rawBufferLoad' in ah or 'bufferLoad' in ah
            good = bool(carried) and not reread
            print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', name,
                                     'from payload field 11' if good else
                                     'carried=%s re-read=%s' % (bool(carried), reread)))
            ok.append(good)
        except rayquery.Unsupported as e:
            print('  FAILED   %-34s refused: %s' % (name, e))
            ok.append(False)
        ok.append(cpp_agrees(name, t, None))

    # Several queries in one entry point (0.43.0): each its own TraceRay and
    # payload, ONE any-hit choosing the loop body from the query id the raygen
    # stored. The two loop bodies commit opposite triangle halves, so running
    # the wrong one changes the render, which the dispatch suite compares
    # against WARP; here, the structure and the C++ verdict.
    TWOQ = os.path.join('phase5', 'cases', 'rayquery_twoq_sm66.ll')
    if os.path.isfile(TWOQ):
        t = load(TWOQ)
        name = 'two queries in sequence'
        try:
            m = Module(t)
            out = lower.lower(m, rayquery.analyze(m))
            ids = re.findall(r'store i32 (\d), i32\* %rq(?:\.q\d)?\.plq', out)
            ah = re.search(r'(?s)define void @AnyHit\(.*?\n\}', out).group(0)
            good = (ids == ['0', '1'] and '%rq.qid = load i32' in ah
                    and out.count('call void @dx.op.traceRay.') == 2)
            print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', name,
                                     'two traces, ids 0 and 1, one any-hit' if good
                                     else 'ids=%s' % ids))
            ok.append(good)
        except rayquery.Unsupported as e:
            print('  FAILED   %-34s refused: %s' % (name, e))
            ok.append(False)
        ok.append(cpp_agrees(name, t, None))
    # A query inside another's loop (0.79.0; until then refused, the outer loop
    # becoming an any-hit, which cannot call TraceRay): the outer query is
    # stepped by the pre-pass (nest.py), its loop kept in the raygen.
    for f in ('refuse_nested_query', 'rayquery_nested', 'rayquery_nestedop',
              'rayquery_nestedloop', 'rayquery_nestedfront', 'rayquery_looped'):
        path = os.path.join('phase5', 'cases', f + '.ll')
        if not os.path.isfile(path):
            continue
        t = load(path)
        name = 'nested query (%s)' % f.split('_', 1)[1]
        try:
            m = Module(nvapi.fold(t))
            out = lower.lower(m, rayquery.analyze(m))
            stepped = '%ns0.q0.' in out
            good = stepped == (f != 'rayquery_looped')
            print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', name,
                                     'stepped' if stepped else 'lowers, not stepped'))
            ok.append(good)
        except (rayquery.Unsupported, lower.LowerError) as e:
            print('  FAILED   %-34s refused: %s' % (name, e))
            ok.append(False)
        ok.append(cpp_agrees(name, t, None))
    path = os.path.join('phase5', 'cases', 'refuse_nested_box.ll')
    if os.path.isfile(path):
        t = load(path)
        name = 'nested query, body acts for a box'
        try:
            nvapi.fold(t)
            print('  FAILED   %-34s not refused' % name)
            ok.append(False)
        except rayquery.Unsupported as e:
            good = 'triangles only' in str(e)
            print('  %s %-34s %s' % ('refused ' if good else 'FAILED  ', name, str(e)[:60]))
            ok.append(good)
        ok.append(cpp_agrees(name, t, 'triangles only'))

    # Several queries where one needs an intersection shader (0.77.0; until
    # then refused, the intersection shader having no payload to read a query
    # id from): records per query, each TraceRay passing its query id as the
    # ray contribution, each query its own hit shaders, none reading the id.
    for f in ('refuse_twoq_isect.ll', 'rayquery_twoqproc.ll', 'rayquery_twoqmix.ll'):
        path = os.path.join('phase5', 'cases', f)
        if not os.path.isfile(path):
            continue
        t = load(path)
        name = 'two queries, records per query (%s)' % f.split('_', 1)[1][:-3]
        try:
            m = Module(t)
            out = lower.lower(m, rayquery.analyze(m))
            rcs = re.findall(r'call void @dx\.op\.traceRay\.[^(]+\(i32 157, %dx\.types\.Handle '
                             r'[^,]+, i32 [^,]+, i32 [^,]+, i32 (\d+),', out)
            isects = re.findall(r'^define void @(Isect(?:_q\d+)?)\(\)', out, re.M)
            good = (rcs == ['0', '1'] and 'Isect_q1' in isects and '%rq.qid = load' not in out
                    and 'define void @AnyHit_q1(' in out and 'define void @ClosestHit_q1(' in out)
            print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', name,
                                     'contributions 0 and 1, %s' % ', '.join(isects) if good
                                     else 'contributions=%s isects=%s' % (rcs, isects)))
            ok.append(good)
        except rayquery.Unsupported as e:
            print('  FAILED   %-34s refused: %s' % (name, e))
            ok.append(False)
        ok.append(cpp_agrees(name, t, None))

    # Where the payload cannot carry it, refused by name: a loop body that
    # becomes an INTERSECTION shader has no payload in DXR 1.0, and a value
    # computed after TraceRayInline does not exist yet when the raygen fills
    # the payload.
    for f, why in (('refuse_carry_isect.ll', 'has no payload'),
                   ('refuse_carry_after.ll', 'computed after the trace')):
        path = os.path.join('phase5', 'cases', f)
        if os.path.isfile(path):
            t = load(path)
            name = 'carry ' + ('into an intersection' if 'isect' in f else 'after the trace')
            ok.append(expect_lower_reject(name, t, why))
            ok.append(cpp_agrees(name, t, why))

    # A Proceed loop body that WRITES.
    #
    # The check above guards what the body READS. This is the other half, and
    # it went missing for the whole of Phase 5 because every case in this suite
    # has a pure loop body. A real Unreal shader, RayTracingDebugMainCS, does
    # not: it appends a debug record per candidate, and the lowering
    # transplanted the append into the any-hit shader, where it runs a
    # different number of times and in a different order.
    #
    # 0.41.0 narrowed it to what an APPEND needs: a counter update, and stores
    # indexed by the value it returned. The mutations add them on %v2, the
    # handle the loop body ALREADY reads its alpha mask through, so the
    # isolation check exempts it and the side-effect rule is what decides.
    # Pointing one at a UAV defined outside the loop made refuse_uav_in_loop
    # fire instead in the first version of this test, which is how the two
    # were told apart. The attribute group is looked up rather than written as
    # #1, which is the mistake 0.26.0 had to fix once already. Every verdict
    # is checked in the C++ too.
    SFX = os.path.join('phase5', 'cases', 'rayquery_indep.ll')
    if os.path.isfile(SFX):
        base = load(SFX)
        g = re.search(r'^attributes #(\d+) = \{ nounwind \}\s*$', base, re.M)
        assert g, 'no bare nounwind attribute group to hang a writing op on'
        commit = re.search(r'^.*rayQuery_CommitNonOpaqueTriangleHit.*$', base, re.M)
        assert commit, 'the independent case no longer commits inside the loop'
        decl = ('declare i32 @dx.op.bufferUpdateCounter(i32, %%dx.types.Handle, i8) #%s\n\n%s'
                % (g.group(1), g.group(0)))
        counter = ('  %sidefx = call i32 @dx.op.bufferUpdateCounter'
                   '(i32 70, %dx.types.Handle %v2, i8 1)\n')

        def store(index):
            return ('  call void @dx.op.rawBufferStore.i32(i32 140, %%dx.types.Handle %%v2, '
                    'i32 %s, i32 0, i32 94, i32 undef, i32 undef, i32 undef, i8 1, i32 4)\n'
                    % index)

        def mutate(extra):
            t = base.replace(commit.group(0), counter + extra + commit.group(0))
            return t.replace(g.group(0), decl)

        for name, text, why in (
                ('counter updated inside the loop', mutate(''), None),
                ('append at the counter\'s index', mutate(store('%sidefx')), None),
                # 0.67.0: any write lowers into an any-hit, which runs once per
                # candidate RayQuery would yield (NO_DUPLICATE_ANYHIT_INVOCATION).
                ('store at a FIXED index in the loop', mutate(store('0')), None)):
            if why is None:
                ok.append(expect_lower_ok(name, text))
            else:
                ok.append(expect_lower_reject(name, text, why))
            ok.append(cpp_agrees(name, text, why))

    # A call with a METADATA ATTACHMENT, `, !dx.precise !N`, which DXC emits for
    # a `precise` value. The call pattern ended at the closing parenthesis, so
    # such a call was not seen as a call at all: a RayQuery accessor carrying
    # one was never rewritten and still named the deleted query handle, and the
    # assembler said "use of undefined value". 17 of Unreal's MegaLights and
    # Lumen shaders, hidden until 0.41.0 behind the side-effect refusal, and
    # probably the one assembler failure the brief could not explain.
    if os.path.isfile(SFX):
        t = load(SFX)
        rayt = re.search(r'^.*rayQuery_StateScalar\.f32\(i32 200, i32 %v\d+\)', t, re.M)
        ids = [int(x) for x in re.findall(r'^!(\d+) = ', t, re.M)]
        assert rayt and ids, 'the independent case no longer reads CommittedRayT'
        md = max(ids) + 1
        t = t.replace(rayt.group(0), rayt.group(0) + ', !dx.precise !%d' % md, 1)
        t = t.rstrip('\n') + '\n!%d = !{i32 1}\n' % md
        name = 'accessor with !dx.precise attached'
        try:
            m = Module(t)
            out = lower.lower(m, rayquery.analyze(m))
            left = re.search(r'rayQuery_\w+[.\w]*\(i32 \d+', out)
            if left:
                print('  FAILED   %-34s left in place: %s' % (name, left.group(0)))
                ok.append(False)
            else:
                print('  ok       %-34s rewritten, nothing left behind' % name)
                ok.append(True)
        except rayquery.Unsupported as e:
            print('  FAILED   %-34s refused: %s' % (name, e))
            ok.append(False)
        ok.append(cpp_agrees(name, t, None, r'rayQuery_\w+[.\w]*\(i32 \d+'))

    # 0.67.0: with Abort() the any-hit ends the search (or rejects every later
    # candidate), so an append after an abort no longer happens: it lowers.
    # 0.68.0: an append in a body that becomes an intersection shader lowers
    # too (the spec: no redundant intersection invocations with the
    # NO_DUPLICATE_ANYHIT_INVOCATION flag the proxy sets). Beside an Abort()
    # it stays refused: an intersection shader cannot stop traversal.
    PROC = os.path.join('phase5', 'cases', 'rayquery_proc.ll')
    COMMIT_PROC = r'^.*rayQuery_CommitProceduralPrimitiveHit\(i32 183.*$'
    for path, anchor, why in (
            (os.path.join('phase5', 'cases', 'rayquery_abort.ll'),
             r'^.*rayQuery_Abort\(i32 181.*$', None),
            (PROC, COMMIT_PROC, None),
            # 0.71.0: exact once tracked procedural, so it lowers.
            (PROC + '+abort', COMMIT_PROC, None)):
        abort = path.endswith('+abort')
        path = path[:-len('+abort')] if abort else path
        if not os.path.isfile(path):
            continue
        t = load(path)
        g = re.search(r'^attributes #(\d+) = \{ nounwind \}\s*$', t, re.M)
        uav = re.search(r'^\s*(%v\d+) = call %dx\.types\.Handle @dx\.op\.createHandle'
                        r'\(i32 57, i8 1,', t, re.M)
        at = re.search(anchor, t, re.M)
        assert g and uav and at, 'cannot build the append mutation of ' + path
        t = t.replace(at.group(0),
                      '  %%sidefx = call i32 @dx.op.bufferUpdateCounter(i32 70, '
                      '%%dx.types.Handle %s, i8 1)\n%s' % (uav.group(1), at.group(0)))
        if 'declare i32 @dx.op.bufferUpdateCounter' not in t:
            t = t.replace(g.group(0),
                          'declare i32 @dx.op.bufferUpdateCounter(i32, %%dx.types.Handle, i8) #%s'
                          '\n\n%s' % (g.group(1), g.group(0)))
        if abort:
            # An Abort() right after the procedural commit, on the same query.
            hq = re.search(r'^\s*(%\w+) = call i32 @dx\.op\.allocateRayQuery\(', t, re.M)
            assert hq, 'cannot find the query in ' + path
            t = t.replace(at.group(0), '%s\n  call void @dx.op.rayQuery_Abort(i32 181, i32 %s)'
                          % (at.group(0), hq.group(1)))
            t = t.replace(g.group(0),
                          'declare void @dx.op.rayQuery_Abort(i32, i32) #%s\n\n%s'
                          % (g.group(1), g.group(0)))
        name = 'append with ' + ('Abort()' if 'abort' in path else
                                 'an intersection and Abort()' if abort else 'an intersection')
        ok.append(expect_lower_ok(name, t) if why is None else expect_lower_reject(name, t, why))
        ok.append(cpp_agrees(name, t, why))

    # A procedural query is lowered with both kinds' shaders (0.69.0). What a
    # TRIANGLE candidate reaches in its body must be lowerable in the any-hit:
    # no committed state (the payload cannot hold procedural commits) and no
    # Abort() (not exact there yet). The reachability folds CandidateType().
    # 0.71.0: tracked procedural lowers the first two; what stays refused is
    # the same with ray flags computed at run time.
    for case, why in (('rayquery_refuse_tricmt.ll', None),
                      ('rayquery_refuse_triabort.ll', None),
                      ('rayquery_refuse_procfx.ll', 'also writes for procedural candidates'),
                      ('rayquery_refuse_procdynabort.ll', 'with ray flags computed at run time'),
                      ('rayquery_refuse_candafter.ll', 'which code that did not leave the loop also reaches'),
                      ('rayquery_refuse_retraceinloop.ll', 'triangles only'),   # stepped since 0.79.0; a box reaches the retrace
                      ('rayquery_refuse_proceednest.ll', 'inside the body of the Proceed() before it'),
                      ('rayquery_refuse_proceedwrite.ll', 'code between two Proceed() calls writes memory'),
                      ('rayquery_refuse_abortbetween.ll', 'Abort() between two Proceed() calls')):
        path = os.path.join('phase5', 'cases', case)
        if not os.path.isfile(path):
            continue
        t = load(path)
        name = case[len('rayquery_refuse_'):-3]
        ok.append(expect_lower_ok(name, t) if why is None else expect_lower_reject(name, t, why))
        ok.append(cpp_agrees(name, t, why))

    # NVAPI shader extension calls (0.41.1). What 0.41.0 took for an append is
    # NVIDIA's encoding of an intrinsic: stores to a RWStructuredBuffer of
    # NvShaderExtnStruct, which the driver reads as a RayQuery cluster-ID call
    # while Unreal has the slot registered. Moved into an any-hit it killed the
    # driver. Ops 94 and 95 fold to 0xFFFFFFFF, and nothing of the call may be
    # left; any other op is refused, by both implementations.
    NV = os.path.join('phase5', 'cases', 'rayquery_nvapi_sm66.ll')
    if os.path.isfile(NV):
        t = load(NV)

        def nv_lower(text):
            m = Module(nvapi.fold(text))
            return lower.lower(m, rayquery.analyze(m))

        name = 'NVAPI cluster ID calls folded'
        try:
            out = nv_lower(t)
            left = re.search(r'bufferUpdateCounter|i32 0, i32 9[45],', out)
            folded = re.search(r'icmp eq i32 -1, -1', out) and re.search(r'uitofp i32 -1 ', out)
            if left or not folded:
                print('  FAILED   %-34s %s' % (name, 'left in place: ' + left.group(0) if left
                                               else 'the constant is not where the calls were'))
                ok.append(False)
            else:
                print('  ok       %-34s both calls are 0xFFFFFFFF' % name)
                ok.append(True)
        except rayquery.Unsupported as e:
            print('  FAILED   %-34s refused: %s' % (name, e))
            ok.append(False)
        ok.append(cpp_agrees(name, t, None, r'bufferUpdateCounter|NvShaderExtnStruct"\* undef'))

        for name, text, why in (
                ('NVAPI op other than cluster ID',
                 t.replace('i32 0, i32 94,', 'i32 0, i32 50,', 1), 'op 50'),
                ('NVAPI call without its result',
                 re.sub(r'(?m)^(\s*)(%v\d+) = (call i32 @dx\.op\.bufferUpdateCounter\(i32 70, '
                        r'%dx\.types\.Handle %v\d+, i8 1\)(?:(?!\n).)*\n)((?:(?!bufferUpdateCounter).*\n)*?)'
                        r'\s*%v\d+ = call i32 @dx\.op\.bufferUpdateCounter.*\n',
                        r'\1\2 = \3\4', t, count=1), 'op 94')):
            assert text != t, 'cannot build the mutation: ' + name
            try:
                nv_lower(text)
                print('  FAILED   %-34s was LOWERED, should have been refused' % name)
                ok.append(False)
            except rayquery.Unsupported as e:
                good = why.lower() in str(e).lower()
                print('  %s %-34s %s' % ('refused ' if good else 'FAILED  ', name, str(e)[:52]))
                ok.append(good)
            ok.append(cpp_agrees(name, text, why))

    # Committing BOTH kinds is no longer refused: the loop body lowers twice,
    # into an any-hit and an intersection shader, with two closest-hits because
    # the committed status differs. So this case flips from a refusal to an
    # ACCEPTANCE, and it still earns its place, because mutating the procedural
    # input is the cheapest way to build a both-kinds module and the result has
    # to classify as pattern 5 rather than falling back to 4.
    PROC = os.path.join('phase5', 'cases', 'rayquery_proc.ll')
    if os.path.isfile(PROC):
        # ADD a triangle commit beside the procedural one; replacing it would
        # leave a shader that commits only one kind, which is exactly what the
        # first version of this check did and why it passed nothing.
        mixed = load(PROC)
        m = re.search(r'^.*rayQuery_CommitProceduralPrimitiveHit.*$', mixed, re.M)
        assert m, 'the procedural case no longer has a procedural commit'
        handle = re.search(r'i32 183, i32 (%v\d+)', m.group(0)).group(1)
        mixed = mixed.replace(
            m.group(0),
            m.group(0) + '\n  call void '
            '@dx.op.rayQuery_CommitNonOpaqueTriangleHit(i32 182, i32 %s)' % handle)
        ok.append(expect_pattern('triangle AND procedural commits', mixed, 5))

        # Committed state other than CommittedRayT() in a loop body that
        # becomes an intersection shader: no payload to read it from, so still
        # refused, by name (0.66.0; CommittedRayT alone is RayTCurrent()).
        pst = load(PROC)
        m = re.search(r'^.*rayQuery_CommitProceduralPrimitiveHit.*$', pst, re.M)
        handle = re.search(r'i32 183, i32 (%v\d+)', m.group(0)).group(1)
        pst = pst.replace(m.group(0), '  %vcs = call i32 @dx.op.rayQuery_StateScalar.i32(i32 184, i32 '
                          + handle + ')\n' + m.group(0))
        ok.append(expect_reject('committed status in an intersection', pst, 'no payload'))
        ok.append(cpp_agrees('committed status in an intersection', pst, 'no payload'))

    # A resource handle indexed DYNAMICALLY and used inside the Proceed loop
    # (0.78.0; refused until then, "the index is computed in the raygen"). The
    # index is rebuilt where it can be (a shift) and otherwise carried (a
    # division); a handle made before the loop is rebuilt from its carried
    # index. No hit shader may keep a compute-form handle.
    for f, carried in (('rayquery_dynloop', False), ('rayquery_dynloopc', True),
                       ('rayquery_dynloopnu', True), ('rayquery_dynlooph', True),
                       ('rayquery_dynloop_sm66', False), ('rayquery_dynloopc_sm66', True),
                       ('rayquery_dynloopnu_sm66', True), ('rayquery_dynlooph_sm66', True)):
        path = os.path.join('phase5', 'cases', f + '.ll')
        if not os.path.isfile(path):
            continue
        t = load(path)
        name = 'dynamic index in the loop (%s)' % f.split('_', 1)[1]
        try:
            m = Module(t)
            out = lower.lower(m, rayquery.analyze(m))
            ah = re.search(r'^define void @AnyHit\(.*?^}', out, re.M | re.S).group(0)
            compute = re.search(r'@dx\.op\.createHandle(FromBinding)?\(', ah)
            libs = len(re.findall(r'createHandleForLib', ah))
            carries = '%rq.pac11 = ' in ah
            good = not compute and libs >= 2 and carries == carried
            print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', name,
                                     'index %s, handle rebuilt' % ('carried' if carries else 'rebuilt')
                                     if good else 'compute=%s libs=%d carried=%s'
                                     % (bool(compute), libs, carries)))
            ok.append(good)
        except (rayquery.Unsupported, lower.LowerError) as e:
            print('  FAILED   %-34s refused: %s' % (name, e))
            ok.append(False)
        ok.append(cpp_agrees(name, t, None))

    # RayQuery in an APPLICATION's raygen (0.80.0): the raygen presented to
    # the compute lowering as a compute shader (rghost.py), and the library
    # without it. Both rewriters byte for byte, both outputs valid (the
    # stripped one with the module flags the validator computes).
    # 0.81.0: a quoted record type holding a comma (lib_rgquery_vec_sm66).
    for f in ('lib_rgquery', 'lib_rgquery_sm66', 'lib_rgquery_vec_sm66'):
        path = os.path.join('phase5', 'cases', f + '.ll')
        if not os.path.isfile(path):
            continue
        ok.append(raygen_checks(f, path))
    # RayQuery in an application's closest-hit and miss (0.82.0).
    for f in ('lib_chquery', 'lib_chquery_sm66'):
        path = os.path.join('phase5', 'cases', f + '.ll')
        if not os.path.isfile(path):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
            continue
        for fn in ('ClosestHit', 'Miss'):
            ok.append(raygen_checks(f, path, fn))

    # Beside groupshared memory, barriers or wave ops (0.84.0, plan step 5):
    # split at the query, both rewriters byte for byte, every part valid.
    print('\n-- the split at a query --')
    # 0.85.0: a path around the query that joins it at its exit.
    # 0.86.0: groupshared of other element types, local arrays carried.
    for f in ('gs_orig', 'gs_orig_sm66', 'gs_save', 'gs_save_sm66', 'gs_around', 'gs_around_sm66',
              'gs_shapes', 'gs_shapes_sm66', 'gs_past', 'gs_past_sm66',   # 0.87.0: a path past P
              'gs_loop', 'gs_loop_sm66',   # 0.88.0: the query in a loop
              'gs_mid', 'gs_mid_sm66',     # 0.89.0: a barrier and a wave op between the query's ops
              'gs_body', 'gs_body_sm66'):  # 0.90.0: a wave op in the Proceed body, stepped
        path = os.path.join('phase5', 'cases', 'split', f + '.ll')
        if not os.path.isfile(path):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
            continue
        ok.append(split_checks(f, path))
    save = os.path.join('phase5', 'cases', 'split', 'gs_save.ll')
    if os.path.isfile(save):
        t = load(save)
        ok.append(split_refuses('split, a second function', t.replace(
            '\ndeclare ', '\ndefine void @extra() {\n  ret void\n}\n\ndeclare ', 1),
            'a compute shader with more than one function'))
        bad = '\n'.join(l.replace('global [64 x float]', 'global [64 x double]')
                        if 'addrspace(3) global' in l else l for l in t.split('\n'))
        ok.append(split_refuses('split, a groupshared handle array', bad.replace(
            'global [64 x double]', 'global [64 x %dx.types.Handle]'),
                                'a groupshared variable of a shape the split does not save'))
    # 0.91.0: a RayQuery pixel shader, split across its draw.
    for f in ('ps_base', 'ps_noprim', 'ps_around', 'ps_base_sm66', 'ps_around_sm66', 'ps_inst', 'ps_draw',
              'ps_deriv', 'ps_deriv_sm66', 'ps_loop', 'ps_loop_sm66', 'ps_early', 'hand/ps_out', 'hand/ps_loop_out'):
        path = os.path.join('phase6', 'cases', f + '.ll')
        if not os.path.isfile(path):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
            continue
        ok.append(split_checks(f, path))
    # 0.92.0: the instance placed past a vertex shader's outputs, and the
    # vertex shader rewritten to write it, reading SV_InstanceID or not.
    noprim = os.path.join('phase6', 'cases', 'ps_noprim.ll')
    if os.path.isfile(noprim):
        ok.append(split_checks('ps_noprim', noprim, 4))
    for f in ('vs_plain', 'vs_iid'):
        path = os.path.join('phase6', 'cases', 'vs', f + '.ll')
        if not os.path.isfile(path):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
            continue
        ok.append(instvs_checks(f, path, 3))
    # 0.98.0: behind a geometry shader, the key it writes, the split reading it.
    gsp = os.path.join('phase6', 'cases', 'gs', 'gs_dup.ll')
    if os.path.isfile(gsp):
        ok.append(instvs_checks('gs_dup', gsp, 0, 'gskey', (2, 2)))
    else:
        print('  FAILED   %-34s input missing (build_phase5.bat)' % 'gs_dup')
        ok.append(False)
    psg = os.path.join('phase6', 'cases', 'ps_gs.ll')
    if os.path.isfile(psg):
        ok.append(split_checks('ps_gs', psg, 2, True))
    # 0.99.0: behind tessellation. The hull shader passing the instance on,
    # the domain shader writing its domain point, the pass-through geometry
    # shader (triangles, lines and points), an application's geometry shader
    # writing the key and the points, and the split reading them.
    hsp = os.path.join('phase6', 'cases', 'tess', 'hs_tri.ll')
    dsp = os.path.join('phase6', 'cases', 'tess', 'ds_fold.ll')
    if os.path.isfile(hsp) and os.path.isfile(dsp) and os.path.isfile(psg) and os.path.isfile(gsp):
        ok.append(stage_checks('hull shader (hs_tri)', 'hsinst', [hsp], ['2', '2'])[0])
        good, dso = stage_checks('domain shader (ds_fold)', 'dstess', [dsp], ['2', '2'])
        ok.append(good)
        if good:
            for prim in ('tri', 'line', 'point'):
                ok.append(stage_checks('pass-through gs (%s)' % prim, 'tessgs', [dso, psg], ['2', '2', prim])[0])
            # 0.102.0: emitted in the device's order (the 1070 hands a geometry
            # shader each tessellated triangle rotated by one; the proxy
            # measures it), and with stream output every output of the domain
            # shader carried. Each must change what is emitted.
            outs = {}
            for rot in ('0', '1', '2'):
                r = stage_checks('pass-through gs (tri, rot %s)' % rot, 'tessgs', [dso, psg], ['2', '2', 'tri', rot])
                ok.append(r[0] if isinstance(r, tuple) else False)
                if isinstance(r, tuple):
                    outs[rot] = io.open(r[1], encoding='utf-8').read()
            moved = len(outs) == 3 and outs['0'] != outs['1'] and outs['1'] != outs['2'] and outs['0'] != outs['2']
            print('  %s %-34s %s' % ('ok      ' if moved else 'FAILED  ', 'pass-through gs, rotation',
                                     'each rotation emits its own order' if moved else 'rotations not told apart'))
            ok.append(moved)
            dxp = os.path.join('phase6', 'cases', 'tess', 'ds_extra.ll')
            r = stage_checks('domain shader (ds_extra)', 'dstess', [dxp], ['2', '3']) if os.path.isfile(dxp) else False
            if isinstance(r, tuple) and r[0]:
                both = []
                for extra in ([], ['all']):
                    q = stage_checks('pass-through gs (ds_extra%s)' % (', all' if extra else ''), 'tessgs',
                                     [r[1], psg], ['3', '2', 'tri', '1'] + extra)
                    ok.append(q[0] if isinstance(q, tuple) else False)
                    both.append(io.open(q[1], encoding='utf-8').read() if isinstance(q, tuple) else '')
                # NORMAL0 is in the inputs either way (every domain shader output).
                carried = both[1].count('NORMAL') > both[0].count('NORMAL') > 0
                print('  %s %-34s %s' % ('ok      ' if carried else 'FAILED  ', 'pass-through gs, all outputs',
                                         'NORMAL0 carried only with all' if carried else 'NORMAL0 not as expected'))
                ok.append(carried)
            else:
                print('  FAILED   %-34s input missing or not rewritten (build_phase5.bat)' % 'ds_extra')
                ok.append(False)
        ok.append(stage_checks('gs key, tess (gs_dup)', 'gskey', [gsp], ['2', '2', 'tess'])[0])
        for f in ('ps_gs', 'ps_base', 'ps_deriv', 'ps_loop'):
            path = os.path.join('phase6', 'cases', f + '.ll')
            if os.path.isfile(path):
                ok.append(split_checks(f, path, 2, 'tess'))
    else:
        print('  FAILED   %-34s input missing (build_phase5.bat)' % 'tess')
        ok.append(False)
    # 0.108.0: a RayQuery pixel shader behind a mesh shader. The mesh shader
    # writing the key per primitive (its outputs take 3 rows), and the split
    # reading it as behind a geometry shader, at that row.
    for f in ('ms_plain', 'ms_plain_sm66', 'ms_count'):
        path = os.path.join('phase6', 'cases', 'ms', f + '.ll')
        if os.path.isfile(path):
            ok.append(stage_checks('mesh key (%s)' % f, 'mskey', [path], ['3'])[0])
        else:
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
    # 0.109.0: beside a RayQuery pixel shader, the mesh key written into the
    # mesh shader's part B, and into a loop's part F (whose own names once
    # took %sp.mz, which the key's used too).
    import subprocess
    import tempfile
    # 0.117.0: behind an amplification shader, the key's group its place in
    # the whole draw (%sp.gl), in part B and in a loop's part F.
    for f, part in (('ms_rq', 'b'), ('ms_rq_loop', 'f'), ('ms_asqps', 'b'), ('ms_asqpsloop', 'f')):
        path = os.path.join('phase6', 'cases', 'ms', f + '.ll')
        if not os.path.isfile(path):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
            continue
        d = tempfile.mkdtemp()
        outs = [os.path.join(d, x + '.ll') for x in 'aqb']
        subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'split', path] + outs,
                       capture_output=True, text=True)
        src = outs[2] + ('.f' if part == 'f' else '')
        if not os.path.isfile(src):
            print('  FAILED   %-34s its part %s was not written' % ('mesh key (%s part %s)' % (f, part), part.upper()))
            ok.append(False)
            continue
        r = stage_checks('mesh key (%s part %s)' % (f, part.upper()), 'mskey', [src], ['3'], True)
        good = isinstance(r, tuple) and r[0]
        if good and f.startswith('ms_asq'):
            keyed = '%sp.kgx = add i32 %sp.gl, 0' in io.open(r[1], encoding='utf-8').read()
            print('  %s %-34s %s' % ('ok      ' if keyed else 'FAILED  ', 'mesh key group (%s)' % f,
                                     'its place in the draw' if keyed else 'not %sp.gl'))
            good = keyed
        ok.append(good)
    for f in ('ps_ms', 'ps_ms_sm66', 'ps_ms_loop', 'ps_msq', 'ps_msq_sm66'):
        path = os.path.join('phase6', 'cases', 'ms', f + '.ll')
        if os.path.isfile(path):
            ok.append(split_checks(f, path, 3, True))
        else:
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
    # 0.104.0: a RayQuery mesh shader split as a compute shader, part B a mesh
    # shader again. 0.105.0: its outputs before the query moved to its exit
    # (an if-then's under a flag); an if-else's refused by both.
    # 0.106.0: the query in a loop, its mesh ops logged for a part F (checked
    # and validated beside B); one inside the loop refused by both.
    for f in ('ms_base', 'ms_gs', 'ms_alpha', 'ms_base_sm66', 'ms_outfirst', 'ms_outprim', 'ms_loop', 'ms_loop_sm66',
              'ms_loopprim', 'ms_rq', 'ms_rq_sm66', 'ms_rq_loop', 'as_rq', 'as_rq_sm66', 'as_rqpre',
              'as_rqloop', 'as_rqloop_sm66', 'as_rqlooppre',
              # 0.113.0: behind an amplification shader, its payload read
              # from the shim's tables in A and Q, B's from the replay's.
              'ms_asq', 'ms_asq_sm66', 'ms_asqgs', 'ms_asq64',
              # 0.115.0: and its query in a loop, A, Q and B compute, F behind
              # the replay.
              'ms_asqloop', 'ms_asqloop_sm66',
              # 0.116.0: a payload declared and never read.
              'ms_asnopay', 'ms_asnopayloop',
              # 0.117.0: beside a RayQuery pixel shader.
              'ms_asqps', 'ms_asqpsloop',
              # 0.118.0: a RayQuery amplification shader in front of one.
              'as_rqpay', 'as_rqpay_sm66',
              # 0.119.0: its query in a loop.
              'as_rqpayloop', 'as_rqpayloop_sm66'):
        path = os.path.join('phase6', 'cases', 'ms', f + '.ll')
        if os.path.isfile(path):
            ok.append(split_checks(f, path))
        else:
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
    # 0.113.0: the amplification shader in front of such a mesh shader as
    # the capture, and the shim's own replaying it, both rewriters alike.
    for f in ('as_pay', 'as_pay_sm66', 'as_pay64'):
        path = os.path.join('phase6', 'cases', 'ms', f + '.ll')
        if not os.path.isfile(path):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
            continue
        ok.append(stage_checks('capture (%s)' % f, 'ascapture', [path], [], True)[0])
        ok.append(stage_checks('replay (%s)' % f, 'asreplay', [path], ['8', '4', '1'], True)[0])
    # 0.118.0: a RayQuery amplification shader's part B as the capture in
    # front of a split RayQuery mesh shader, both rewriters alike; 0.119.0:
    # with its query in a loop, its part F.
    for f in ('as_rqpay', 'as_rqpay_sm66', 'as_rqpayloop', 'as_rqpayloop_sm66'):
        path = os.path.join('phase6', 'cases', 'ms', f + '.ll')
        if not os.path.isfile(path):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
            continue
        import subprocess
        import tempfile
        d = tempfile.mkdtemp()
        parts = [os.path.join(d, x + '.ll') for x in 'aqb']
        r = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'split', path] + parts,
                           capture_output=True, text=True)
        if r.returncode:
            print('  FAILED   %-34s %s' % ('part capture (%s)' % f, r.stderr.strip()[:60]))
            ok.append(False)
            continue
        fpart = parts[2] + '.f'
        ok.append(stage_checks('part capture (%s)' % f, 'aspartcapture',
                               [fpart if os.path.isfile(fpart) else parts[2]], [], True)[0])
    # 0.122.0: a RayQuery pixel shader behind an amplification shader, the
    # mesh shader not split. The amplification shader putting its group and
    # mesh grid after the payload: the application's, and a RayQuery one's
    # part B (or F); the mesh shader making the key from them, its words
    # beside every primitive. Both rewriters alike.
    for f in ('as_pay', 'as_pay_sm66', 'as_pay64', 'as_paycount'):
        path = os.path.join('phase6', 'cases', 'ms', f + '.ll')
        if not os.path.isfile(path):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
            continue
        ok.append(stage_checks('amplification key (%s)' % f, 'askey', [path], [])[0])
    for f in ('as_rq', 'as_rq_sm66', 'as_rqloop', 'as_rqpay'):
        path = os.path.join('phase6', 'cases', 'ms', f + '.ll')
        if not os.path.isfile(path):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
            continue
        import subprocess
        import tempfile
        d = tempfile.mkdtemp()
        parts = [os.path.join(d, x + '.ll') for x in 'aqb']
        r = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'split', path] + parts,
                           capture_output=True, text=True)
        if r.returncode:
            print('  FAILED   %-34s %s' % ('amplification key (%s part)' % f, r.stderr.strip()[:60]))
            ok.append(False)
            continue
        fpart = parts[2] + '.f'
        ok.append(stage_checks('amplification key (%s part %s)' % (f, 'F' if os.path.isfile(fpart) else 'B'), 'askey',
                               [fpart if os.path.isfile(fpart) else parts[2]], [], True)[0])
    for f in ('ms_asps', 'ms_asps_sm66', 'ms_aspay', 'ms_asnopay'):
        path = os.path.join('phase6', 'cases', 'ms', f + '.ll')
        if not os.path.isfile(path):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
            continue
        r = stage_checks('mesh key behind it (%s)' % f, 'msaskey', [path], ['3'])
        good = isinstance(r, tuple) and r[0]
        if good:
            t = io.open(r[1], encoding='utf-8').read()
            keyed = '%sp.kp0 = or i32 ' in t and ', i8 2, i32 %sp.kp0, ' in t
            print('  %s %-34s %s' % ('ok      ' if keyed else 'FAILED  ', 'mesh key words (%s)' % f,
                                     'the place beside the primitive' if keyed else 'not %sp.kp0'))
            good = keyed
        ok.append(good)
    for name, why in (('ms_outelse', 'a mesh output before its query'), ('ms_loopin', 'a mesh output inside a loop')):
        early = os.path.join('phase6', 'cases', 'ms', name + '.ll')
        if not os.path.isfile(early):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % name)
            ok.append(False)
            continue
        import subprocess
        import tempfile
        d = tempfile.mkdtemp()
        outs = [os.path.join(d, '%s_%s.ll' % (w, x)) for w in 'pc' for x in 'aqb']
        r1 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'split', early] +
                            outs[:3], capture_output=True, text=True)
        r2 = subprocess.run([DXRW, 'split', early] + outs[3:], capture_output=True, text=True)
        e1, e2 = r1.stderr.strip(), r2.stderr.strip()
        good = r1.returncode != 0 and r2.returncode != 0 and e1 == e2 and why in e1
        print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', 'split (%s)' % name,
                                 'refused by both: ' + e1[9:90] if good else e1[:60] + ' | ' + e2[:60]))
        ok.append(good)
    # 0.103.0: a geometry or hull shader's UAV writes left out of a split
    # pixel shader's passes before its last; refused where their result is
    # used.
    for f, sub in (('gs_count', 'gs'), ('hs_count', 'tess')):
        path = os.path.join('phase6', 'cases', sub, f + '.ll')
        r = stage_checks('quiet (%s)' % f, 'quiet', [path], []) if os.path.isfile(path) else False
        good = isinstance(r, tuple) and r[0]
        if good:
            q = io.open(r[1], encoding='utf-8').read()
            good = 'atomicBinOp' not in q and 'atomicBinOp' in io.open(path, encoding='utf-8').read()
            print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', 'quiet (%s), writes' % f,
                                     'its atomics removed' if good else 'atomics not as expected'))
        ok.append(good)
    slot = os.path.join('phase6', 'cases', 'gs', 'gs_slot.ll')
    if os.path.isfile(slot):
        import subprocess
        import tempfile
        d = tempfile.mkdtemp()
        r1 = subprocess.run([sys.executable, os.path.join('phase5', 'rewriter', 'dxrewrite.py'), 'quiet', slot,
                             os.path.join(d, 'p.ll')], capture_output=True, text=True)
        r2 = subprocess.run([DXRW, 'quiet', slot, os.path.join(d, 'c.ll')], capture_output=True, text=True)
        good = r1.returncode == 2 and r2.returncode == 2 and r1.stderr.strip() == r2.stderr.strip() and \
            'result of a UAV write' in r1.stderr
        print('  %s %-34s %s' % ('ok      ' if good else 'FAILED  ', 'quiet (gs_slot)',
                                 'refused by both: ' + r1.stderr.strip()[9:80] if good else
                                 (r1.stderr.strip()[:60] + ' | ' + r2.stderr.strip()[:60])))
        ok.append(good)
    else:
        print('  FAILED   %-34s input missing (build_phase5.bat)' % 'gs_slot')
        ok.append(False)
    # Plan step 6 c: a RayQuery vertex shader, split across its draw (its key
    # inputs added when it does not read them, a query in a loop, outputs
    # before the query by hand).
    for f in ('vsq/vsq_base', 'vsq/vsq_base_sm66', 'vsq/vsq_plain', 'vsq/vsq_loop', 'hand/vsq_out',
              'hand/vsq_out_tex'):
        path = os.path.join('phase6', 'cases', f + '.ll')
        if not os.path.isfile(path):
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
            continue
        ok.append(split_checks(f, path))
    # 0.101.0: the pixel shaders behind a RayQuery vertex shader (vsq_base's
    # outputs, two rows); at 6.6 inputs loaded inside the query region, moved
    # to the start of the function.
    for f in ('ps_vsq', 'ps_vsq_sm66', 'ps_vsq_loop', 'ps_vsq_uv'):
        path = os.path.join('phase6', 'cases', f + '.ll')
        if os.path.isfile(path):
            ok.append(split_checks(f, path, 2))
        else:
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
    # 0.101.0: beside a RayQuery pixel shader, the vertex stage's pool at u1.
    for f in ('vsq/vsq_base', 'vsq/vsq_base_sm66', 'vsq/vsq_loop', 'hand/vsq_out'):
        path = os.path.join('phase6', 'cases', f + '.ll')
        if os.path.isfile(path):
            ok.append(scratch_reg_checks(f, path))
        else:
            print('  FAILED   %-34s input missing (build_phase5.bat)' % f)
            ok.append(False)
    # ps_deriv was refused from 0.91.0 to 0.93.0; helper nodes (0.94.0) take it.
    # An output before the query was refused from 0.91.0 to 0.95.0; 0.96.0
    # takes it (hand/ps_out, hand/ps_loop_out above).
    shapes = os.path.join('phase5', 'cases', 'split', 'gs_shapes.ll')
    if os.path.isfile(shapes):
        t = load(shapes)
        ok.append(split_refuses('split, a local array of handles', t.replace(
            '= alloca [8 x float], align 4', '= alloca [8 x %dx.types.Handle], align 4', 1),
                                'a local variable of a shape the split does not carry'))

    print('\n%d of %d checks behaved as intended\n' % (sum(ok), len(ok)))
    return 0 if all(ok) else 1


if __name__ == '__main__':
    sys.exit(main())
