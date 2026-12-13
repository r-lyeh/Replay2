# mkout.py: a wave's files out of a Linux mirror of the repo, with the repo's line endings, and their SHA256SUMS.txt
# (the sync's check: `sha256sum -c SHA256SUMS.txt` where the files landed). See AGENTS.md.
#
#   python3 editor/tools/mkout.py <repo> <out> <list>
#
# <repo>: the mirror (its text files with any line endings); <out>: made anew (removed first); <list>: a text file,
# the repo-relative paths, one a line. editor/** text files are CRLF, except editor/engine/3rd/**, editor/strings.csv
# and editor/tools/*.py; everything else LF; binaries (pictures, fonts, meshes, sounds, shaders) byte for byte.
# Vendored files must stay byte-exact: copy them over its output yourself, then make SHA256SUMS.txt again.
import os, sys, hashlib, shutil

BIN = ('.png', '.jpg', '.jpeg', '.bmp', '.tga', '.gif', '.qoi', '.webp', '.pug', '.glb', '.gltf', '.ttf', '.otf', '.fbx',
       '.wav', '.mp3', '.ogg', '.flac', '.bin', '.spv', '.msl', '.dll', '.lib', '.exe', '.so', '.zip')

def crlf(rel):
    if not rel.startswith('editor/'): return False
    if rel.startswith('editor/engine/3rd/') or rel == 'editor/strings.csv': return False
    if rel.startswith('editor/tools/') and rel.endswith('.py'): return False
    return True

def main():
    if len(sys.argv) != 4:
        print(__doc__ or 'usage: mkout.py <repo> <out> <list>'); return 1
    src, out, lst = sys.argv[1], sys.argv[2], sys.argv[3]
    files = [l.strip().replace('\\', '/') for l in open(lst) if l.strip()]
    if os.path.exists(out): shutil.rmtree(out)
    for rel in files:
        data = open(os.path.join(src, rel), 'rb').read()
        if not rel.lower().endswith(BIN):
            t = data.replace(b'\r\n', b'\n')
            data = t.replace(b'\n', b'\r\n') if crlf(rel) else t
        d = os.path.join(out, rel)
        os.makedirs(os.path.dirname(d) or '.', exist_ok=True)
        open(d, 'wb').write(data)
    with open(os.path.join(out, 'SHA256SUMS.txt'), 'w', newline='\n') as f:
        for rel in sorted(files):
            f.write(hashlib.sha256(open(os.path.join(out, rel), 'rb').read()).hexdigest() + '  ' + rel + '\n')
    print(len(files))
    return 0

if __name__ == '__main__':
    sys.exit(main())
