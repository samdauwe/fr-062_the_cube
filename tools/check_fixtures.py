#!/usr/bin/env python3
"""check_fixtures.py <project dir> <work dir>: an independent Python reading of the shipped package (pak_extract.py, wz4_doc.py, reach.py) must give the saved facts of tests/data.

Extracts assets/fr-062.pak with tools/pak_extract.py, reads the document with tools/wz4_doc.py and tools/reach.py, and compares their
output with tests/data/document_classes.txt and tests/data/document_reachability.txt. Also checks the documented facts about the package
(the document is byte-identical to the released fr-062_party.wz4 when FR_PUBLIC names a checkout of github.com/farbrausch/fr_public). Exit 0 passed, 1 failed.
"""
import hashlib, os, subprocess, sys

root, work = sys.argv[1], sys.argv[2]
py = sys.executable
extract = os.path.join(work, 'pak')
failures = []


def run(*args):
    return subprocess.run([py, *args], check=True, stdout=subprocess.PIPE, text=True).stdout


run(os.path.join(root, 'tools/pak_extract.py'), os.path.join(root, 'assets/fr-062.pak'), extract)
doc = os.path.join(extract, 'fr-062_merged2.wz4')
for tool, fixture in (('wz4_doc.py', 'document_classes.txt'), ('reach.py', 'document_reachability.txt')):
    got = run(os.path.join(root, 'tools', tool), doc)
    want = open(os.path.join(root, 'tests/data', fixture)).read()
    if got != want:
        failures.append('%s differs from tests/data/%s' % (tool, fixture))
        open(os.path.join(work, fixture + '.got'), 'w').write(got)

if hashlib.sha256(open(doc, 'rb').read()).hexdigest()[:16] != 'f9fec3ac2cabe586':
    failures.append('the unpacked document is not the one of the release (sha256 prefix)')
released = os.path.join(os.environ.get('FR_PUBLIC', ''), 'altona_wz4/demos/the_cube/fr-062_party.wz4') if os.environ.get('FR_PUBLIC') else ''
if released and os.path.exists(released) and open(released, 'rb').read() != open(doc, 'rb').read():
    failures.append('the package document differs from demos/the_cube/fr-062_party.wz4')
ogg = open(os.path.join(extract, 'sopho (edited).ogg'), 'rb').read()
if ogg[:4] != b'OggS' or len(ogg) != 5476351:
    failures.append('the music is not the 5,476,351-byte Ogg stream')

if failures:
    for f in failures:
        print('FAIL: ' + f)
    sys.exit(1)
print('document facts, reachability and package contents match the fixtures')
