#!/usr/bin/env python3
"""Reachability + class histogram of ops reachable from the 'root' store of a wz4 document."""
import sys, collections, wz4_doc

def load(path):
    d = open(path, 'rb').read()
    info = wz4_doc.parse(d)
    allops = []
    for pg in info['pages']:
        wz4_doc.stack_wiring(pg['ops'])
        allops += pg['ops']
    stores = {}
    dups = []
    for o in allops:
        if o.name and not o.name.startswith(';') and o.cls != 'Comment':
            if o.name in stores: dups.append(o.name)
            stores[o.name] = o
    return info, allops, stores, dups

def reach(allops, stores, root='root'):
    seen, order, unresolved = set(), [], []
    st = [stores[root]]
    while st:
        o = st.pop()
        if id(o) in seen: continue
        seen.add(id(o)); order.append(o)
        for i in o.inputs: st.append(i)
        for (ln, sel, default) in o.links:
            if sel == 1 and ln:
                t = stores.get(ln)
                if t is None: unresolved.append((o, ln))
                else: st.append(t)
            if default is not None: pass
    return order, unresolved

if __name__ == '__main__':
    info, allops, stores, dups = load(sys.argv[1])
    order, unres = reach(allops, stores)
    print('ops', len(allops), 'stores', len(stores), 'dup store names', dups)
    print('reachable from root:', len(order), 'unresolved links', [(o.cls, l) for o, l in unres])
    c = collections.Counter((o.cls, o.typ) for o in order)
    real = collections.Counter({k: v for k, v in c.items() if k[0] not in ('Load', 'Store', 'Nop', 'Comment')})
    print('reachable non Load/Store/Nop ops:', sum(real.values()), 'classes', len(real))
    for (cl, t), n in real.most_common(): print('%5d %-24s %s' % (n, cl, t))
    unreach = collections.Counter((o.cls, o.typ) for o in allops if id(o) not in {id(x) for x in order} and o.cls not in ('Load','Store','Nop','Comment'))
    print('unreachable non-trivial ops:', sum(unreach.values()))
    pages = collections.Counter(o.page for o in order)
    print('reachable per page', dict(pages))
