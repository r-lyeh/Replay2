#!/usr/bin/env python3
# editor/tools/lua2json5.py: a Replay folder world (a <component>.lua a component: `return <literal>`) into Replay²'s
# (a <component>.json5 a component).   python editor/tools/lua2json5.py <replay world folder> <new folder>
# Only data: systems/ and other .lua code are left out (systems are C and C² here: port them by hand), but
# systems/order.lua (the tick order) is kept. README.md and assets/ are copied; an atlas (assets/x.atlas.lua)
# becomes assets/x.atlas (JSON5: { image, frames }, editor/engine/assets.h). The root's order.lua (Replay's draw
# order of folders) and data/lib (Lua modules) are left out.
# The literal subset Replay's component files use: tables (a list, keys, or both), strings, numbers, booleans,
# comments. A table with a list part and keys (a text: { "0", size = 4 }) becomes { value: "0", size: 4 }.
# The output is plain JSON5; `replay2 --resave <folder>` then writes it in the engine's canonical form.
import json, os, re, shutil, sys

TOKEN = re.compile(r'''\s*(?:(--\[\[.*?\]\])|(--[^\n]*)|("(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')|([-+]?(?:0[xX][0-9a-fA-F]+|\d+\.?\d*(?:[eE][-+]?\d+)?|\.\d+(?:[eE][-+]?\d+)?))|([A-Za-z_][A-Za-z0-9_]*)|(\[|\]|\{|\}|=|,|;))''', re.S)

def tokens(src):
    pos, out = 0, []
    while pos < len(src):
        m = TOKEN.match(src, pos)
        if not m:
            if src[pos:].strip() == "": break
            raise SyntaxError(f"at {src[pos:pos+30]!r}")
        pos = m.end()
        if m.group(1) or m.group(2): continue
        if m.group(3): out.append(("str", bytes(m.group(3)[1:-1], "utf-8").decode("unicode_escape").encode("latin-1").decode("utf-8")))
        elif m.group(4): out.append(("num", float(int(m.group(4), 16)) if "x" in m.group(4).lower() else float(m.group(4))))
        elif m.group(5): out.append(("id", m.group(5)))
        elif m.group(6): out.append(("op", m.group(6)))
    return out

def parse(toks, i):
    kind, v = toks[i]
    if kind == "str": return v, i + 1
    if kind == "num": return (int(v) if v == int(v) and abs(v) < 2**53 else v), i + 1
    if kind == "id" and v in ("true", "false"): return v == "true", i + 1
    if kind == "id" and v == "nil": return None, i + 1
    if (kind, v) == ("op", "{"):
        i += 1; lst, obj = [], {}
        while toks[i] != ("op", "}"):
            if toks[i][0] == "id" and toks[i + 1] == ("op", "="):
                key = toks[i][1]; val, i = parse(toks, i + 2); obj[key] = val
            elif toks[i] == ("op", "["):
                key, i = parse(toks, i + 1); i += 1     # ]
                val, i = parse(toks, i + 1); obj[str(key)] = val
            else:
                val, i = parse(toks, i); lst.append(val)
            if toks[i] in (("op", ","), ("op", ";")): i += 1
        i += 1
        if lst and obj:
            if len(lst) == 1: obj = {"value": lst[0], **obj}
            else: obj = {"items": lst, **obj}
            return obj, i
        return (lst if lst else obj), i
    raise SyntaxError(f"unexpected {toks[i]}")

def convert(src_file):
    toks = tokens(open(src_file, encoding="utf-8").read())
    if toks[0] != ("id", "return"): raise SyntaxError("not `return <literal>`")
    v, i = parse(toks, 1)
    return v

def main():
    src, dst = sys.argv[1], sys.argv[2]
    n = 0
    for root, dirs, files in os.walk(src):
        rel = os.path.relpath(root, src)
        parts = [] if rel == "." else rel.replace("\\", "/").split("/")
        dirs[:] = sorted(d for d in dirs if not d.startswith(".") and not (parts == ["data"] and d == "lib"))
        for f in sorted(files):
            out_dir = os.path.join(dst, rel)
            if parts[:1] == ["systems"] and not (parts == ["systems"] and f == "order.lua"): continue
            if f == "README.md" or (parts[:1] == ["assets"] and not f.endswith(".lua")):
                os.makedirs(out_dir, exist_ok=True); shutil.copy(os.path.join(root, f), out_dir)
            if not f.endswith(".lua") or (not parts and f == "order.lua"): continue
            if f.endswith(".atlas.lua"):
                v = convert(os.path.join(root, f))
                atlas = {"image": v.get("image", ""), "frames": [{k: fr[k] for k in ("name", "x", "y", "w", "h") if k in fr} for fr in v.get("frames", [])]}
                os.makedirs(out_dir, exist_ok=True)
                with open(os.path.join(out_dir, f[:-4]), "w", encoding="utf-8", newline="\n") as o:   # (a frame a line)
                    o.write("{\n  image: %s,\n  frames: [\n" % json.dumps(atlas["image"]))
                    for fr in atlas["frames"]:
                        o.write("    { " + ", ".join(f"{k}: {json.dumps(fr[k])}" for k in fr) + " },\n")
                    o.write("  ],\n}\n")
                n += 1
                continue
            try:
                v = convert(os.path.join(root, f))
            except SyntaxError as e:
                print(f"skipped {os.path.join(rel, f)}: {e}"); continue
            os.makedirs(out_dir, exist_ok=True)
            with open(os.path.join(out_dir, f[:-4] + ".json5"), "w", encoding="utf-8", newline="\n") as o:
                o.write(json.dumps(v, ensure_ascii=False) + "\n")
            n += 1
    print(f"{n} components written to {dst}")
    # (an atlas' references: "/assets/x.atlas.lua" -> "/assets/x.atlas")
    for root, _, files in os.walk(dst):
        for f in files:
            if f.endswith(".json5"):
                q = os.path.join(root, f); t = open(q, encoding="utf-8").read()
                if ".atlas.lua" in t: open(q, "w", encoding="utf-8", newline="\n").write(t.replace(".atlas.lua", ".atlas"))

main()
