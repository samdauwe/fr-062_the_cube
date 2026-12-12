#!/usr/bin/env python3
"""Parses fr-062.pak (sDemoPackFile) and depack CCA entries.

Direct transcription of wz4frlib/packfile.cpp (DecodeChunk, DecodeBit, ...).
Usage: pak_extract.py <pak> <outdir>
"""
import os, struct, sys, hashlib

SIZE_MODELS = 803
CODE_MODEL, PREV_MATCH, MATCH_LOW, LITERAL, GAMMA0, GAMMA1 = 0, 2, 3, 35, 291, 547


def cca_depack(src, out_size):
    pos = 0
    code = int.from_bytes(src[0:4], 'big')
    pos = 4
    rng = 0xFFFFFFFF
    model = [1024] * SIZE_MODELS

    def bit(idx, move):
        nonlocal code, rng, pos
        bound = (rng >> 11) * model[idx]
        if code < bound:
            rng = bound
            model[idx] += (2048 - model[idx]) >> move
            r = 0
        else:
            code -= bound
            rng -= bound
            model[idx] -= model[idx] >> move
            r = 1
        if rng < 0x01000000:
            b = src[pos] if pos < len(src) else 0
            pos += 1
            code = ((code << 8) | b) & 0xFFFFFFFF
            rng = (rng << 8) & 0xFFFFFFFF
        return r

    def tree(base, maxb, move):
        ctx = 1
        while ctx < maxb:
            ctx = ctx * 2 + bit(base + ctx, move)
        return ctx - maxb

    def gamma(base):
        value = 1
        ctx = 1
        while True:
            ctx = (ctx * 2 + bit(base + ctx, 5)) & 0xFF
            value = value * 2 + bit(base + ctx, 5)
            ctx = (ctx * 2 + (value & 1)) & 0xFF
            if not (ctx & 2):
                break
        return value

    dst = bytearray()
    lwm = 0
    r0 = 0
    c = 0
    while len(dst) < out_size:
        if c == 0:
            dst.append(tree(LITERAL, 256, 4))
            lwm = 0
        else:
            ln = 0
            if not lwm and bit(PREV_MATCH, 5):
                offs = r0
            else:
                offs = gamma(GAMMA0)
                if not offs:
                    break
                offs -= 2
                offs = (offs << 4) + tree(MATCH_LOW + (16 if offs else 0), 16, 5) + 1
                if offs >= 2048:
                    ln += 1
                if offs >= 96:
                    ln += 1
            r0 = offs
            lwm = 1
            ln += gamma(GAMMA1)
            for _ in range(ln):
                dst.append(dst[-offs])
        c = bit(CODE_MODEL + lwm, 5)
    return bytes(dst[:out_size])


def parse_pak(d):
    magic, count, hdr, _ = struct.unpack_from('<4I', d, 0)
    assert magic == 0xDEADBEEF
    ents = []
    for i in range(count):
        no, fo, ps, os_, _ = struct.unpack_from('<5i', d, 16 + 20 * i)
        end = no
        while d[end:end + 2] != b'\0\0' or (end - no) % 2:
            end += 1
        name = d[no:end].decode('utf-16le')
        ents.append((name, fo, ps, os_))
    return ents


def main():
    pak, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    d = open(pak, 'rb').read()
    nxt = None
    for name, fo, ps, os_ in parse_pak(d):
        if ps == os_:
            blob, mode = d[fo:fo + os_], 'stored'
        else:
            blob, mode = cca_depack(d[fo:fo + ps], os_), 'cca'
        open(os.path.join(out, name), 'wb').write(blob)
        print('%-24s off=%8d packed=%8d orig=%8d %-6s sha256=%s' % (
            name, fo, ps, os_, mode, hashlib.sha256(blob).hexdigest()[:16]))


main()
