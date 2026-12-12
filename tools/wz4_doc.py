#!/usr/bin/env python3
"""A bounds-checked reader for Werkkzeug4 documents (.wz4).

Transcribed from altona/main/wz4lib/doc.cpp (wDocument/wPage/wOp::Serialize_) and
base/serialize.{hpp,cpp}.  Also does the geometric stack wiring of
wDocument::ConnectStack so that edges are explicit.

Library + CLI:  wz4_doc.py <file.wz4>   -> prints summary
"""
import struct, sys, collections

LT = 0x3C3C3C3C  # '<<<<'
GT = 0x3E3E3E3E  # '>>>>'


class R:
    def __init__(s, d):
        s.d, s.p = d, 0

    def u32(s):
        if s.p + 4 > len(s.d):
            raise EOFError('eof at %d' % s.p)
        v = struct.unpack_from('<I', s.d, s.p)[0]
        s.p += 4
        return v

    def s32(s):
        v = s.u32()
        return v - (1 << 32) if v & 0x80000000 else v

    def f32(s):
        return struct.unpack('<f', struct.pack('<I', s.u32()))[0]

    def align(s):
        s.p = (s.p + 3) & ~3

    def string(s):
        n = s.s32()
        assert 0 <= n < 1 << 24, 'bad string len %d at %d' % (n, s.p)
        b = s.d[s.p:s.p + 2 * n]
        s.p += 2 * n
        s.align()
        return b.decode('utf-16le')

    def words(s, n):
        v = struct.unpack_from('<%dI' % n, s.d, s.p)
        s.p += 4 * n
        return list(v)

    def header(s, ident, maxver):
        s.align()
        a, b, v = s.u32(), s.u32(), s.s32()
        assert a == LT, 'no <<<< at %d (%08x)' % (s.p, a)
        assert b == ident, 'id %08x != %08x at %d' % (b, ident, s.p)
        assert v <= maxver, 'version %d > %d' % (v, maxver)
        return v

    def footer(s):
        v = s.u32()
        assert v == GT, 'no >>>> at %d' % s.p


# sSerId values (wz4lib/serials.hpp, base/serialize.hpp): Chaos=0x40000
DOC_ID, OP_ID, DOCOPT_ID = 0x00040007, 0x00040008, 0x0002001F


class Op:
    __slots__ = ('name', 'cls', 'typ', 'words', 'strings', 'links', 'array', 'array_words',
                 'script', 'px', 'py', 'sx', 'sy', 'bypass', 'hide', 'page', 'inputs', 'idx',
                 'script_paras', 'tree_level')

    def __repr__(s):
        return '<%s:%s "%s">' % (s.cls, s.typ, s.name)


def read_op(r):
    ver = r.header(OP_ID, 12)
    op = Op()
    op.links = []
    op.script = ''
    op.script_paras = []
    if ver:
        op.name, op.cls, op.typ = r.string(), r.string(), r.string()
        if ver >= 12:
            r.u32()
        nwords = r.s32()
        op.words = r.words(nwords)
        ns = r.s32()
        op.strings = []
        for _ in range(ns):
            n = r.s32()
            op.strings.append(r.d[r.p:r.p + 2 * n].decode('utf-16le'))
            r.p += 2 * n
            r.align()
        if ver >= 3:
            cnt = r.s32()
            for _ in range(cnt):
                ln = r.string()
                sel = r.s32()
                default = None
                if ver >= 4:
                    if r.s32():
                        default = read_op(r)
                op.links.append((ln, sel, default))
        op.array, op.array_words = [], 0
        if ver >= 5:
            op.array_words = r.s32()
            n = r.s32()
            for _ in range(n):
                op.array.append(r.words(op.array_words))
        if ver == 6:
            ac = r.s32()
            for _ in range(ac):
                r.u32()
        if ver >= 8:
            r.s32()
            n = r.s32()
            op.script = r.d[r.p:r.p + 2 * n].decode('utf-16le')
            r.p += 2 * n
            r.align()
        if ver >= 9:
            n = r.s32()
            paras = []
            for _ in range(n):
                paras.append([r.u32() for _ in range(4)])
            if ver >= 10:
                for p in paras:
                    p.append(r.string())
            op.script_paras = paras
    if ver >= 11:
        r.footer()
    return op


def read_options(r, opt):
    ov = r.header(DOCOPT_ID, 16)
    opt['project_path'] = r.string()
    if ov >= 2: opt['project_name'] = r.string()
    if ov >= 11: opt['project_id'] = r.s32(); opt['site_id'] = r.s32()
    if ov >= 3: opt['texture_quality'] = r.s32()
    if ov >= 4: opt['lod'] = r.s32()
    if ov >= 5: opt['bps'] = r.s32(); opt['music'] = r.string()
    if ov >= 10: opt['beat_start'] = r.s32()
    if ov >= 9: opt['beats'] = r.s32()
    if ov >= 6: opt['screen'] = (r.s32(), r.s32())
    if ov >= 7: opt['page_name'] = r.string()
    if ov >= 8: opt['packfiles'] = r.string()
    if ov >= 12:
        opt['palette'] = [r.f32() for _ in range(128)]
    if ov >= 13:
        opt['sample_rate'] = r.s32(); opt['variable_bpm'] = r.s32()
        n = r.s32()
        opt['bpm_segments'] = [(r.s32(), r.f32()) for _ in range(n)]
    if ov >= 14: opt['dialog_flags'] = r.s32()
    hp = []
    if ov >= 15:
        n = r.s32()
        for _ in range(n):
            code, store = r.string(), r.string()
            bpm = r.f32(); last = r.s32(); flags = r.s32()
            song = r.string() if ov >= 16 else ''
            hp.append((code, store, bpm, last, flags, song))
    opt['hidden'] = hp
    r.footer()


def parse(data, verbose=False):
    r = R(data)
    docver = r.header(DOC_ID, 12)
    info = {'version': docver}
    opt = {}
    if docver >= 12:
        read_options(r, opt)
    info['options'] = opt
    # page counts
    npages = r.s32()
    counts = []
    for _ in range(npages):
        nops = r.s32()
        ntree = r.s32() if docver >= 6 else 0
        if docver >= 8:
            r.s32(); r.s32()
        if docver >= 10:
            r.s32()
        counts.append((nops, ntree))
    r.s32()  # importcount
    if 4 <= docver < 12:
        read_options(r, opt)
    pages = []
    for nops, ntree in counts:
        name = r.string()
        istree = r.s32() if docver >= 6 else 0
        if docver >= 7:
            r.s32(); r.s32()
        ops = []
        for i in range(nops):
            px, py, sx, sy = r.s32(), r.s32(), r.s32(), r.s32()
            byp = hide = 0
            if docver >= 5:
                byp, hide = r.s32(), r.s32()
            op = read_op(r)
            op.px, op.py, op.sx, op.sy, op.bypass, op.hide = px, py, sx, sy, byp, hide
            op.page = name
            ops.append(op)
        tree = []
        for i in range(ntree):
            lvl, fl = r.s32(), r.s32()
            op = read_op(r)
            op.tree_level = lvl
            op.page = name
            tree.append(op)
        pages.append({'name': name, 'tree': bool(istree), 'ops': ops, 'treeops': tree})
    info['pages'] = pages
    info['tail_offset'] = r.p
    info['size'] = len(data)
    return info


def stack_wiring(page_ops):
    """Transcription of wDocument::ConnectStack (comment/shellswitch filtering omitted)."""
    ops = sorted(page_ops, key=lambda o: o.py)
    for o in ops:
        o.inputs = []
    n = len(ops)
    for i, a in enumerate(ops):
        j = i + 1
        while j < n and ops[j].py < a.py + a.sy:
            j += 1
        while j < n and ops[j].py == a.py + a.sy:
            b = ops[j]
            if a.px < b.px + b.sx and b.px < a.px + a.sx:
                b.inputs.append(a)
            j += 1
    for a in ops:
        a.inputs = [x for x in a.inputs if not x.hide]
        a.inputs.sort(key=lambda x: x.px)  # bubble swap on PosX == stable sort on PosX
    for a in ops:
        i = 0
        while i < len(a.inputs):
            b = a.inputs[i]
            if b.bypass:
                if len(b.inputs) >= 1:
                    a.inputs[i] = b.inputs[0]
                else:
                    del a.inputs[i]
                    continue
            i += 1
    return ops


def main():
    d = open(sys.argv[1], 'rb').read()
    info = parse(d)
    print('size', info['size'], 'parsed to', info['tail_offset'], 'docver', info['version'])
    o = info['options']
    print({k: v for k, v in o.items() if k != 'palette'})
    cnt = collections.Counter()
    for p in info['pages']:
        for op in p['ops'] + p['treeops']:
            cnt[(op.cls, op.typ)] += 1
        print('page %-24s ops=%4d tree=%d' % (p['name'], len(p['ops']), len(p['treeops'])))
    print(len(cnt), 'distinct (class,type); total ops', sum(cnt.values()))
    for (c, t), n in cnt.most_common():
        print('%5d  %-28s %s' % (n, c, t))


if __name__ == '__main__':
    main()
