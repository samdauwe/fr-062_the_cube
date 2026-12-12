#!/usr/bin/env python3
"""Generate include/cube/core/wz4/classes.inc: the operator classes the production's document uses.

The facts come from the ORIGINAL code, not from a transcription: tools/oracle dumps every class after wOp::Init() (so the defaults are the
ones SetDefaults() really produced) together with its inputs, flags and the types and conversions as the player registers them. Only the
layout of the parameter words (field names) comes from the structs that wz4ops generated.

  gen_classes.py [--out include/cube/core/wz4/classes.inc] [--ids include/cube/core/wz4/class_ids.inc] [--check]
  gen_classes.py --oracle build/oracle      also rewrites tests/data/oracle_fields.txt from the structs wz4ops generated

The inputs are two committed fixtures: tests/data/oracle_doc.txt (what the original holds, from the dump below) and
tests/data/oracle_fields.txt (the field layout of each class: the one thing the dump cannot know). --check regenerates and compares with the
committed .inc files (exit 1 on a difference); it needs Python only. To refresh the fixtures after the oracle changes:
  tools/oracle/build_oracle.sh build/oracle && (cd build/oracle && ./oracle <fr-062_merged2.wz4> -dump > ../../tests/data/oracle_doc.txt)
  tools/gen_classes.py --oracle build/oracle
"""
import argparse, glob, os, re, sys, urllib.parse

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ops_schema  # noqa: E402

CF_CONVERSION = 0x80


def unq(s):
    return urllib.parse.unquote(s)


def parse_dump(path):
    types, convs, converts, classes, used = [], [], {}, {}, set()
    for line in open(path, encoding='utf-8'):
        line = line.rstrip('\n')
        if line.startswith('type '):
            _, name, parent = line.split(' ')
            types.append((name, parent[len('parent='):]))
        elif line.startswith('conversion '):
            _, name, tin, tout = line.split(' ')
            convs.append((name, tin, tout))
        elif line.startswith('convert '):
            _, a, b, name = line.split(' ')
            converts[(a, b)] = name
        elif line.startswith('class '):
            f = line.split(' ')
            kv = dict(x.split('=', 1) for x in f[3:] if '=' in x)
            c = dict(name=unq(f[1]), type=unq(f[2]), flags=int(kv['flags'], 16), pw=int(kv['pw']), ps=int(kv['ps']), ac=int(kv['ac']),
                     hw=int(kv['hw']), extract=kv['extract'])
            ins = []
            if kv['in']:
                for item in kv['in'].split(','):
                    t, fl, dc, nm = item.split('/')
                    ins.append((unq(t), int(fl, 16), None if dc == '-' else tuple(unq(dc).split(':')), unq(nm)))
            c['inputs'] = ins
            c['dw'] = [(int(a), int(b, 16)) for a, b in (x.split(':') for x in kv['dw'].split(','))] if kv['dw'] else []
            c['ds'] = []
            if kv['ds']:
                for x in kv['ds'].split(','):
                    if x:
                        i, s = x.split(':', 1)
                        c['ds'].append((int(i), unq(s)))
            c['select'] = [int(ch) for ch in kv.get('select', '')]
            classes[(c['name'], c['type'])] = c
        elif line.startswith('op ') or line.startswith('default '):
            m = re.search(r' class=(\S+) type=(\S+)', line)
            used.add((unq(m.group(1)), unq(m.group(2))))
    return types, convs, converts, classes, used


def cid(s):
    return re.sub(r'\W', '_', s)


def read_fields(path):
    """tests/data/oracle_fields.txt:
         fields <class> <type> name:kind:words:count ...     the parameter layout
         anim <class> <type> symbol:kind:count:word ...      what Anim.Bind binds for scripts (kind i int, f float, c colour)
       -> ({(class, type): [(name, kind, words, count)]}, {(class, type): [(symbol, kind, count, word)]})"""
    out, anims = {}, {}
    for line in open(path, encoding='utf-8'):
        f = line.rstrip('\n').split(' ')
        if line.startswith('fields '):
            out[(f[1], f[2])] = [(n, k, int(w), int(c)) for n, k, w, c in (x.split(':') for x in f[3:] if x)]
        elif line.startswith('anim '):
            anims[(f[1], f[2])] = [(n, k, int(c), int(w)) for n, k, c, w in (x.split(':') for x in f[3:] if x)]
    return out, anims


def parse_anims(oracle, types, schema):
    """The Bind functions wz4ops generated: sc->BindLocalFloat(_Sym,3,&para->Rot.x) -> (symbol, 'f', 3, word offset of Rot + 0)."""
    out = {}
    tnames = sorted(types, key=len, reverse=True)
    comp = {'x': 0, 'y': 1, 'z': 2, 'w': 3}
    for f in sorted(glob.glob(os.path.join(oracle, '**', '*_ops.cpp'), recursive=True)):
        src = open(f, encoding='latin-1').read()
        inits = {}
        for m in re.finditer(r'void (\w+)::Init\(class ScriptContext \*sc\)\n\{(.*?)^\};', src, re.M | re.S):
            inits[m.group(1)] = dict(re.findall(r'(_\w+) = sc->AddSymbol\(L"([^"]*)"\);', m.group(2)))
        for m in re.finditer(r'void (\w+)::Bind\(class ScriptContext \*sc,\w+ \*para\)\n\{(.*?)^\};', src, re.M | re.S):
            ident = m.group(1)
            t = next((t for t in tnames if ident.startswith(t + 'Anim')), None)
            if t is None:
                continue
            cls = ident[len(t) + 4:]
            key = (cls, t)
            if key not in schema:
                continue
            fields = {n: (w, c) for (n, k, w, c) in schema[key]}
            offs = {}
            off = 0
            for (n, k, wd, cnt) in schema[key]:
                offs[n] = off
                off += wd * cnt
            binds = []
            for kind, body in re.findall(r'sc->BindLocal(Float|Int|Color)\((.*?)\);', m.group(2)):
                a = [x.strip() for x in body.split(',')]
                sym = inits[ident][a[0]]
                if kind == 'Color':
                    count, ptr = 1, a[1]
                else:
                    count, ptr = int(a[1]), a[2]
                pm = re.match(r'&?para->(\w+)(?:\.([xyzw]))?$', ptr)
                if not pm or pm.group(1) not in offs:
                    sys.exit('cannot place the binding %r of %s' % (body, ident))
                word = offs[pm.group(1)] + (comp[pm.group(2)] if pm.group(2) else 0)
                total = sum(wd * cnt for (_, _, wd, cnt) in schema[key])
                if word + count > total:
                    sys.exit('binding %r of %s runs past the parameter words' % (body, ident))
                binds.append((sym, {'Float': 'f', 'Int': 'i', 'Color': 'c'}[kind], count, word))
            out[key] = binds
    return out


def write_fields(path, oracle, keys, types):
    schema = ops_schema.load_schema(oracle)
    anims = parse_anims(oracle, types, {k: v['fields'] for k, v in schema.items() if v['fields'] is not None})
    with open(path, 'w', encoding='utf-8') as f:
        f.write('# The parameter layout of the classes in include/cube/core/wz4/classes.inc, from the structs Altona\'s wz4ops generated\n')
        f.write('# (tools/ops_schema.py; every class is checked to add up to ParaWords). fields <class> <type> name:kind:words:count ...\n')
        f.write('# kind: i int, u unsigned, f float; words: per element (a vector has 2-4); count: elements. Regenerate: tools/gen_classes.py --oracle build/oracle\n')
        f.write('# anim <class> <type> symbol:kind:count:word ...: what the class binds for its script (kind i int, f float, c colour; word = first parameter word)\n')
        for k in sorted(keys, key=lambda k: (k[1], k[0])):
            sch = schema.get(k)
            fields = sch['fields'] if sch and sch['fields'] is not None else []
            f.write('fields %s %s %s\n' % (k[0], k[1], ' '.join('%s:%s:%d:%d' % x for x in fields)))
        for k in sorted(keys, key=lambda k: (k[1], k[0])):
            if anims.get(k):
                f.write('anim %s %s %s\n' % (k[0], k[1], ' '.join('%s:%s:%d:%d' % x for x in anims[k])))


def wanted(types, convs, classes, used):
    want = set(used)
    for name, _, tout in convs:
        want.add((name, tout))
    todo = list(want)
    while todo:
        k = todo.pop()
        for (_, _, dc, _) in classes[k]['inputs']:
            if dc and dc not in want:
                want.add(dc)
                todo.append(dc)
    return want


def emit_keys(dump):
    types, convs, converts, classes, used = parse_dump(dump)
    return None, None, None, None, wanted(types, convs, classes, used)


def emit(dump, fields_path):
    types, convs, converts, classes, used = parse_dump(dump)
    schema, anims = read_fields(fields_path)

    want = wanted(types, convs, classes, used)
    missing = [k for k in want if k not in classes]
    if missing:
        sys.exit('classes used by the document but not in the dump: %r' % missing)
    order = sorted(want, key=lambda k: (k[1], k[0]))
    index = {k: i for i, k in enumerate(order)}
    tindex = {t: i for i, (t, _) in enumerate(types)}

    o, ids = [], []
    w = o.append
    banner = ['/* GENERATED by tools/gen_classes.py from the dump of the original code (tests/data/oracle_doc.txt) and the structs wz4ops generated.',
              '   Do not edit: regenerate (see the header comment of that script). */', '// clang-format off: generated', '']
    ids += banner
    ids.append('enum { /* every type the original registers, in registration order */')
    for i, (t, _) in enumerate(types):
        ids.append('  WZ4T_%s = %d,' % (cid(t), i))
    ids.append('  WZ4T_COUNT = %d' % len(types))
    ids.append('};')
    ids.append('')
    ids.append('enum { /* the classes of the table, sorted by type then name: WZ4C_<type>_<class> */')
    for k in order:
        ids.append('  WZ4C_%s_%s = %d,' % (cid(k[1]), cid(k[0]), index[k]))
    ids.append('  WZ4C_COUNT = %d' % len(order))
    ids.append('};')
    o += banner
    w('static const struct wz4_type_info wz4__types[WZ4T_COUNT] = {')
    for t, p in types:
        w('  { "%s", %d },' % (t, tindex[p] if p != '-' else -1))
    w('};')
    w('')

    total_fields = 0
    for k in order:
        c = classes[k]
        if k not in schema:
            sys.exit('no field layout for %r: run tools/gen_classes.py --oracle build/oracle' % (k,))
        fields = schema[k]
        if sum(wd * cnt for (_, _, wd, cnt) in fields) != c['pw']:
            sys.exit('field layout of %r does not add up to ParaWords %d' % (k, c['pw']))
        c['fields'] = fields
        total_fields += len(fields)
        base = 'c%03d' % index[k]
        if c['dw']:
            w('static const struct wz4_defword wz4__%s_dw[] = { %s };' % (base, ', '.join('{ %d, 0x%08xu }' % x for x in c['dw'])))
        if c['ds']:
            w('static const struct wz4_defstr wz4__%s_ds[] = { %s };' % (base, ', '.join('{ %d, "%s" }' % (i, s.replace('\\', '\\\\').replace('"', '\\"')) for i, s in c['ds'])))
        if c['inputs']:
            ent = []
            for (t, fl, dc, nm) in c['inputs']:
                ent.append('{ WZ4T_%s, 0x%x, %d, "%s" }' % (cid(t), fl, index[dc] if dc else -1, nm))
            w('static const struct wz4_input_info wz4__%s_in[] = { %s };' % (base, ', '.join(ent)))
        c['anims'] = anims.get(k, [])
        if c['anims']:
            w('static const struct wz4_anim_info wz4__%s_an[] = { %s };' % (base, ', '.join('{ "%s", WZ4_ANIM_%s, %d, %d }' % (n, {'i': 'INT', 'f': 'FLOAT', 'c': 'COLOR'}[kd], cnt, wd) for (n, kd, cnt, wd) in c['anims'])))
        if fields:
            ent, off = [], 0
            for (nm, kind, wd, cnt) in fields:
                ent.append('{ "%s", WZ4_FIELD_%s, %d, %d }' % (nm, {'i': 'INT', 'u': 'UINT', 'f': 'FLOAT'}[kind], off, wd * cnt))
                off += wd * cnt
            w('static const struct wz4_field_info wz4__%s_f[] = { %s };' % (base, ', '.join(ent)))
    w('')
    w('static const struct wz4_class_info wz4__classes[WZ4C_COUNT] = {')
    for k in order:
        c = classes[k]
        base = 'c%03d' % index[k]
        w('  { "%s", WZ4T_%s, 0x%x, %d, %d, %d, %d, %s, %d, %s, %d, %s, %d, %s, %d, %s },' % (
            c['name'], cid(c['type']), c['flags'], c['pw'], c['ps'], c['ac'],
            len(c['inputs']), 'wz4__%s_in' % base if c['inputs'] else '0',
            len(c['dw']), 'wz4__%s_dw' % base if c['dw'] else '0',
            len(c['ds']), 'wz4__%s_ds' % base if c['ds'] else '0',
            len(c['fields']), 'wz4__%s_f' % base if c['fields'] else '0',
            len(c['anims']), 'wz4__%s_an' % base if c['anims'] else '0'))
    w('};')
    w('')
    w('/* the conversions in the order the player registers them (MakeTexture2 first, wz4player/main.cpp): the first that fits is used */')
    w('static const short wz4__conversions[] = { %s };' % ', '.join('WZ4C_%s_%s' % (cid(t), cid(n)) for (n, _, t) in convs))
    w('#define WZ4__NUM_CONVERSIONS %d' % len(convs))
    return '\n'.join(o) + '\n', '\n'.join(ids) + '\n', dict(types=len(types), classes=len(order), conversions=len(convs), fields=total_fields), want


def main():
    ap = argparse.ArgumentParser()
    root = os.path.dirname(HERE)
    ap.add_argument('--dump', default=os.path.join(root, 'tests/data/oracle_doc.txt'))
    ap.add_argument('--oracle', help='the oracle build directory: rewrite the fields fixture from the structs wz4ops generated')
    ap.add_argument('--fields', default=os.path.join(root, 'tests/data/oracle_fields.txt'))
    ap.add_argument('--out', default=os.path.join(root, 'include/cube/core/wz4/classes.inc'))
    ap.add_argument('--ids', default=os.path.join(root, 'include/cube/core/wz4/class_ids.inc'))
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    if a.oracle:
        _, _, _, _, want = emit_keys(a.dump)
        write_fields(a.fields, a.oracle, want, [t for t, _ in parse_dump(a.dump)[0]])
    text, ids, stats, _ = emit(a.dump, a.fields)
    if a.check:
        for path, new in ((a.out, text), (a.ids, ids)):
            old = open(path, encoding='utf-8').read() if os.path.exists(path) else ''
            if old != new:
                print('%s is out of date: run tools/gen_classes.py' % path)
                return 1
        print('classes.inc and class_ids.inc are up to date (%s)' % stats)
        return 0
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    open(a.out, 'w', encoding='utf-8').write(text)
    open(a.ids, 'w', encoding='utf-8').write(ids)
    print('wrote %s and %s: %s' % (a.out, a.ids, stats))
    return 0


if __name__ == '__main__':
    sys.exit(main())
