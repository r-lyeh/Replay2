#!/usr/bin/env python3
# strings.py: gathers the editor's TR("ID", "English") calls (editor/*.c, editor/*/*.c) into editor/strings.csv
# (the repository's editor/ folder): ID | Comment | EN | other languages...; what the file has already is kept (its comments,
# its translations, its columns), new IDs are added with their English, the English of known ones follows the code.
#   python editor/tools/strings.py            (from the repository's folder)
import glob, os, re, sys
here = os.path.dirname(os.path.abspath(__file__))
root = os.path.normpath(os.path.join(here, '..', '..'))
csv = os.path.join(root, 'editor', 'strings.csv')
call = re.compile(r'TR\("([A-Z0-9_]+)",\s*"((?:[^"\\]|\\.)*)"\)')
found, where = {}, {}
for f in sorted(glob.glob(os.path.join(root, 'editor', '*.c')) + glob.glob(os.path.join(root, 'editor', '*', '*.c'))):
    text = open(f, encoding='utf-8').read()
    for m in call.finditer(text):
        found.setdefault(m.group(1), bytes(m.group(2), 'utf-8').decode('unicode_escape').encode('latin-1').decode('utf-8'))
        where.setdefault(m.group(1), os.path.relpath(f, root).replace('\\', '/'))
head, rows = ['ID', 'Comment', 'EN', 'ES'], {}
if os.path.exists(csv):
    lines = open(csv, encoding='utf-8').read().splitlines()
    if lines: head = lines[0].split('|')
    for l in lines[1:]:
        c = l.split('|')
        if c and c[0] and not c[0].startswith('#'): rows[c[0]] = c + [''] * (len(head) - len(c))
for k, en in found.items():
    r = rows.get(k, [k, 'in ' + where[k], en] + [''] * (len(head) - 3))
    r[2] = en
    rows[k] = r
with open(csv, 'w', encoding='utf-8', newline='\n') as o:
    o.write('|'.join(head) + '\n')
    for k in sorted(rows): o.write('|'.join(rows[k][:len(head)]) + '\n')
print(f'{csv}: {len(rows)} strings ({len(found)} in the code), columns {" ".join(head[2:])}')
