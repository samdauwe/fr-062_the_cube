#!/usr/bin/env python3
"""gen_stubs.py <unresolved.txt> <stubs.s>: no-op functions / zeroed storage for symbols the oracle does not need.

C++ functions (mangled, `_Z...`) return 0. Anything else is a global variable of the original (App, sGui, ...) and gets
zeroed storage; the original tests `if(sGui)` style pointers, so zero is the right initial value."""
import sys

syms = [l.strip() for l in open(sys.argv[1]) if l.strip()]
fn = [s for s in syms if s.startswith('_Z')]
data = [s for s in syms if not s.startswith('_Z')]
with open(sys.argv[2], 'w') as f:
    f.write('.text\n')
    for s in fn:
        f.write('.globl %s\n.type %s,@function\n%s:\n  xorl %%eax,%%eax\n  ret\n' % (s, s, s))
    f.write('.bss\n.balign 64\n')
    for s in data:
        f.write('.globl %s\n.type %s,@object\n.size %s,8192\n%s:\n  .zero 8192\n' % (s, s, s, s))
print('%d function stubs, %d data stubs' % (len(fn), len(data)))
