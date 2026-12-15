#!/usr/bin/env python3
"""Compiles three.js ShaderMaterial GLSL into a trident header.

three.js ShaderMaterial shaders are written against WebGL's GLSL with loose uniforms
(`uniform float time;`), combined samplers (`uniform sampler2D tDiffuse;`), `varying`,
`gl_FragColor` and built-ins such as projectionMatrix that three.js declares for you.
This tool accepts that dialect, rewrites it into the GLSL that sokol-shdc understands,
runs sokol-shdc for every trident backend and writes a header holding a `TriShaderSource`
per program, for tri_shader_material_new().

Input file layout (any number of programs per file):

    @vertex depth_viewer
    varying vec2 vUv;
    void main() { vUv = uv; gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0); }
    @end

    @fragment depth_viewer
    uniform float opacity;
    uniform sampler2D tDiffuse;
    varying vec2 vUv;
    void main() { gl_FragColor = vec4(vec3(1.0 - texture2D(tDiffuse, vUv).r), opacity); }
    @end

Usage: tools/compile_shader_material.py examples/foo/shaders.glsl   (writes shaders.glsl.h)

Supported uniform types: float, int, bool, vec2/3/4, mat3, mat4, arrays of vec4 or mat4,
sampler2D, samplerCube. Built-in uniforms (declared automatically when used, set by the
renderer): projectionMatrix, modelViewMatrix, modelMatrix, viewMatrix, normalMatrix,
cameraPosition. Built-in attributes: position, normal, uv (others: declare `attribute`).
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SLANGS = ["glsl410", "glsl300es", "hlsl5", "metal_macos"]

BUILTIN_UNIFORMS = {
    # name: (glsl type, builtin id)  ids must match TriShaderBuiltin in trident.h
    "projectionMatrix": ("mat4", 1),
    "modelViewMatrix": ("mat4", 2),
    "modelMatrix": ("mat4", 3),
    "viewMatrix": ("mat4", 4),
    "normalMatrix": ("mat3", 5),
    "cameraPosition": ("vec3", 6),
    "tri_output": ("vec4", 8),     # tone mapping, exposure, sRGB output (see chunks/tonemapping_pars_fragment.glsl)
}
BUILTIN_TRI_FLIP = 7       # vec4 (clip y scale, gl_FragCoord.y scale, gl_FragCoord.y offset, 0)
BUILTIN_ATTRIBUTES = {"position": "vec3", "normal": "vec3", "uv": "vec2"}

UNIFORM_TYPES = {
    # glsl type: (trident type id, std140 size, std140 align, storage type)
    "float": (1, 4, 4, "float"),
    "vec2": (2, 8, 8, "vec2"),
    "vec3": (3, 12, 16, "vec3"),
    "vec4": (4, 16, 16, "vec4"),
    "mat3": (5, 64, 16, "mat4"),   # stored as a mat4, read through mat3()
    "mat4": (6, 64, 16, "mat4"),
    "int": (7, 4, 4, "float"),     # stored as a float (sokol blocks can't mix ints and floats)
    "bool": (8, 4, 4, "float"),
}
TEXTURE_TYPES = {"sampler2D": ("texture2D", 0), "samplerCube": ("textureCube", 1)}


def fail(msg):
    sys.exit("compile_shader_material: " + msg)


def word(name, text):
    return re.search(r"\b" + re.escape(name) + r"\b", text) is not None


# --------------------------------------------------------------------------------------
# Minimal YAML reader for sokol-shdc's bare_yaml reflection (block style only)
# --------------------------------------------------------------------------------------

def parse_yaml(text):
    lines = [l.rstrip() for l in text.splitlines() if l.strip() and not l.strip().startswith("#")]
    pos = [0]

    def indent(l):
        return len(l) - len(l.lstrip(" "))

    def scalar(v):
        v = v.strip()
        if re.fullmatch(r"-?\d+", v):
            return int(v)
        if v in ("true", "false"):
            return v == "true"
        return v.strip('"')

    def block(ind):
        if pos[0] >= len(lines):
            return None
        first = lines[pos[0]]
        if first.strip().startswith("-"):
            out = []
            while pos[0] < len(lines) and indent(lines[pos[0]]) == ind and lines[pos[0]].strip().startswith("-"):
                rest = lines[pos[0]].strip()[1:].strip()
                pos[0] += 1
                if rest:
                    out.append(scalar(rest))
                else:
                    out.append(block(indent(lines[pos[0]])))
            return out
        out = {}
        while pos[0] < len(lines) and indent(lines[pos[0]]) == ind and not lines[pos[0]].strip().startswith("-"):
            key, _, val = lines[pos[0]].strip().partition(":")
            pos[0] += 1
            if val.strip():
                out[key] = scalar(val)
            elif pos[0] < len(lines) and indent(lines[pos[0]]) >= ind:
                out[key] = block(indent(lines[pos[0]]))
            else:
                out[key] = None
        return out

    return block(0)


# --------------------------------------------------------------------------------------
# three.js GLSL -> sokol-shdc GLSL
# --------------------------------------------------------------------------------------

class Program:
    def __init__(self, name):
        self.name = name
        self.vs = None
        self.fs = None
        self.uniforms = []      # dicts: name, type, stage, count, builtin, offset
        self.textures = []      # dicts: name, stage, cube, slot
        self.attributes = []    # (name, glsl type)
        self.block_size = [0, 0]


CHUNK_DIR = os.path.join(ROOT, "src", "shaders", "chunks")
# three.js adds these to every ShaderMaterial fragment shader; we add them when used
AUTO_PARS = [("toneMapping", "tonemapping_pars_fragment"), ("linearToOutputTexel", "colorspace_pars_fragment"),
             ("sRGBTransferOETF", "colorspace_pars_fragment")]


def expand_includes(src, base_dir, seen=None):
    """#include <chunk> (src/shaders/chunks/chunk.glsl) and #include "file" (relative)."""
    seen = set() if seen is None else seen

    def repl(m):
        name = m.group(1) or m.group(2)
        path = os.path.join(CHUNK_DIR, name + ".glsl") if m.group(1) else os.path.join(base_dir, name)
        if not os.path.exists(path):
            fail(f"#include: {path} not found (three.js chunks are ported on demand into src/shaders/chunks)")
        if path in seen:
            return ""
        seen.add(path)
        with open(path) as f:
            return expand_includes(f.read(), os.path.dirname(path), seen)[0]
    out = re.sub(r'^[ \t]*#\s*include\s+(?:<(\w+)>|"([^"]+)")[^\n]*$', repl, src, flags=re.M)
    return out, seen


def add_auto_pars(src, seen):
    pre = []
    for fn, chunk in AUTO_PARS:
        path = os.path.join(CHUNK_DIR, chunk + ".glsl")
        if path not in seen and re.search(r"\b" + fn + r"\s*\(", src):
            seen.add(path)
            with open(path) as f:
                pre.append(f.read())
    if pre and not os.path.join(CHUNK_DIR, "common.glsl") in seen:
        pass
    return "\n".join(pre) + "\n" + src if pre else src


def split_programs(text, path):
    programs = {}
    order = []
    cur = None
    for lineno, line in enumerate(text.splitlines(), 1):
        m = re.match(r"\s*@(vertex|fragment)\s+(\w+)\s*$", line)
        if m:
            if cur:
                fail(f"{path}:{lineno}: missing @end")
            kind, name = m.groups()
            if name not in programs:
                programs[name] = Program(name)
                order.append(name)
            cur = (programs[name], kind, [])
            continue
        if re.match(r"\s*@end\s*$", line):
            if not cur:
                fail(f"{path}:{lineno}: @end without @vertex/@fragment")
            prog, kind, body = cur
            src = "\n".join(body) + "\n"
            if kind == "vertex":
                prog.vs = src
            else:
                prog.fs = src
            cur = None
            continue
        if cur:
            cur[2].append(line)
    if cur:
        fail(f"{path}: missing @end at end of file")
    base = os.path.dirname(os.path.abspath(path))
    for name in order:
        p = programs[name]
        if p.vs is None or p.fs is None:
            fail(f"{path}: program '{name}' needs both @vertex and @fragment")
        p.vs, _ = expand_includes(p.vs, base)
        p.fs, seen = expand_includes(p.fs, base)
        p.fs = add_auto_pars(p.fs, seen)
    return [programs[n] for n in order]


def std140_layout(members):
    """members: list of dicts with type, count. Sets offset; returns block size."""
    offset = 0
    for u in members:
        _, size, align, _ = UNIFORM_TYPES[u["type"]]
        if u["count"] > 1:
            align = 16
            size = 64 * u["count"] if u["type"] in ("mat4", "mat3") else 16 * u["count"]
        offset = (offset + align - 1) // align * align
        u["offset"] = offset
        offset += size
    return (offset + 15) // 16 * 16


def translate_stage(prog, stage, src, varyings, tex_slot):
    """Returns sokol-shdc GLSL for one stage. stage 0 = vertex, 1 = fragment."""
    src = re.sub(r"^\s*precision\s+\w+\s+\w+\s*;\s*$", "", src, flags=re.M)
    decls = []
    members = []

    # loose uniforms
    def take_uniform(m):
        typ, names = m.group(1), m.group(2)
        for item in names.split(","):
            item = item.strip()
            am = re.fullmatch(r"(\w+)\s*(?:\[\s*(\d+)\s*\])?", item)
            if not am:
                fail(f"program '{prog.name}': can't parse uniform '{item}'")
            name, count = am.group(1), int(am.group(2) or 1)
            if typ in TEXTURE_TYPES:
                if count != 1:
                    fail(f"program '{prog.name}': sampler arrays are not supported ({name})")
                slot = tex_slot[0]
                tex_slot[0] += 1
                prog.textures.append({"name": name, "stage": stage, "cube": TEXTURE_TYPES[typ][1], "slot": slot})
                # names are unique per program: sokol-shdc compiles all programs of a file together
                tex, smp = f"{prog.name}_{name}_tex", f"{prog.name}_{name}_smp"
                decls.append(f"layout(binding={slot}) uniform {TEXTURE_TYPES[typ][0]} {tex};")
                decls.append(f"layout(binding={slot}) uniform sampler {smp};")
                decls.append(f"#define {name} {typ}({tex}, {smp})")
            elif typ in UNIFORM_TYPES:
                if count > 1 and typ not in ("vec4", "mat4"):
                    fail(f"program '{prog.name}': uniform arrays must be vec4 or mat4 ({typ} {name}[{count}])")
                members.append({"name": name, "type": typ, "stage": stage, "count": count, "builtin": 0})
            else:
                fail(f"program '{prog.name}': unsupported uniform type '{typ}' ({name})")
        return ""

    src = re.sub(r"^\s*uniform\s+(?:(?:lowp|mediump|highp)\s+)?(\w+)\s+([^;{]+);", take_uniform, src, flags=re.M)

    # built-in uniforms, only when used and not declared by the shader
    declared = {u["name"] for u in members}
    for name, (typ, bid) in BUILTIN_UNIFORMS.items():
        if name not in declared and word(name, src):
            members.append({"name": name, "type": typ, "stage": stage, "count": 1, "builtin": bid})

    out_decls = []
    if stage == 0:
        # attributes
        attrs = []

        def take_attr(m):
            attrs.append((m.group(2), m.group(1)))
            return ""
        src = re.sub(r"^\s*(?:attribute|in)\s+(?:(?:lowp|mediump|highp)\s+)?(\w+)\s+(\w+)\s*;", take_attr, src, flags=re.M)
        names = {a[0] for a in attrs}
        for name, typ in BUILTIN_ATTRIBUTES.items():
            if name not in names and word(name, src):
                attrs.insert(0, (name, typ))
        # keep position first so it is slot 0
        attrs.sort(key=lambda a: 0 if a[0] == "position" else 1)
        prog.attributes = attrs
        for i, (name, typ) in enumerate(attrs):
            out_decls.append(f"layout(location={i}) in {typ} {name};")

        def take_varying(m):
            typ, name = m.group(1), m.group(2)
            if name not in varyings:
                varyings[name] = (len(varyings), typ)
            return f"layout(location={varyings[name][0]}) out {typ} {name};"
        src = re.sub(r"^\s*(?:(?:flat|smooth)\s+)?(?:varying|out)\s+(?:(?:lowp|mediump|highp)\s+)?(\w+)\s+(\w+)\s*;",
                     take_varying, src, flags=re.M)
    else:
        def take_varying(m):
            typ, name = m.group(1), m.group(2)
            if name not in varyings:
                fail(f"program '{prog.name}': fragment varying '{name}' is not written by the vertex shader")
            return f"layout(location={varyings[name][0]}) in {typ} {name};"
        src = re.sub(r"^\s*(?:(?:flat|smooth)\s+)?(?:varying|in)\s+(?:(?:lowp|mediump|highp)\s+)?(\w+)\s+(\w+)\s*;",
                     take_varying, src, flags=re.M)
        out_decls.append("layout(location=0) out vec4 tri_FragColor;")
        src = re.sub(r"\bgl_FragColor\b", "tri_FragColor", src)
        src = re.sub(r"\btexture2D\s*\(", "texture(", src)
        src = re.sub(r"\btextureCube\s*\(", "texture(", src)

    src = re.sub(r"\btexture2D\s*\(", "texture(", src)
    uses_frag_coord = stage == 1 and word("gl_FragCoord", src)

    # D3D11 / Metal: keep render targets in the GL layout (see tri__begin_pass) and give
    # gl_FragCoord a bottom-left origin
    members.append({"name": "tri_flip", "type": "vec4", "stage": stage, "count": 1, "builtin": BUILTIN_TRI_FLIP})
    if stage == 0:
        src = re.sub(r"\bvoid\s+main\s*\(\s*(?:void)?\s*\)", "void tri_user_main()", src, count=1)
        src += "\nvoid main() {\n    tri_user_main();\n    gl_Position.y *= tri_flip.x;\n}\n"
    elif uses_frag_coord:
        src = re.sub(r"\bgl_FragCoord\b", "tri_FragCoord", src)
        src = re.sub(r"\bvoid\s+main\s*\(\s*(?:void)?\s*\)", "void tri_user_main()", src, count=1)
        out_decls.append("vec4 tri_FragCoord;")
        src += ("\nvoid main() {\n    tri_FragCoord = vec4(gl_FragCoord.x, gl_FragCoord.y * tri_flip.y + tri_flip.z, gl_FragCoord.zw);\n"
                "    tri_user_main();\n}\n")

    size = std140_layout(members)
    # block names must be unique per layout within one sokol-shdc run
    block_name = f"{prog.name}_vs_params" if stage == 0 else f"{prog.name}_fs_params"
    block = []
    if members:
        block.append(f"layout(binding={stage}) uniform {block_name} {{")
        for u in members:
            storage = UNIFORM_TYPES[u["type"]][3]
            store_name = u["name"] if storage == u["type"] else f"tri_u_{u['name']}"
            arr = f"[{u['count']}]" if u["count"] > 1 else ""
            block.append(f"    {storage} {store_name}{arr};")
        block.append("};")
        for u in members:
            if u["type"] == "mat3":
                block.append(f"#define {u['name']} mat3(tri_u_{u['name']})")
            elif u["type"] == "int":
                block.append(f"#define {u['name']} int(tri_u_{u['name']})")
            elif u["type"] == "bool":
                block.append(f"#define {u['name']} (tri_u_{u['name']} != 0.0)")
    prog.uniforms.extend(members)
    prog.block_size[stage] = size
    return "\n".join(block + decls + out_decls) + "\n" + src


def c_string(text):
    out = []
    for line in text.splitlines():
        out.append('    "' + line.replace("\\", "\\\\").replace('"', '\\"') + '\\n"')
    return "\n".join(out) if out else '    ""'


def find_shdc():
    import platform
    sysname, machine = platform.system(), platform.machine().lower()
    plat = {("Linux", "x86_64"): "linux", ("Linux", "aarch64"): "linux_arm64", ("Darwin", "arm64"): "osx_arm64",
            ("Darwin", "x86_64"): "osx", ("Windows", "amd64"): "win32", ("Windows", "x86_64"): "win32"}.get((sysname, machine))
    if not plat:
        fail(f"unsupported host {sysname}-{machine}")
    exe = os.path.join(ROOT, "tools", "bin", plat, "sokol-shdc" + (".exe" if plat == "win32" else ""))
    if not os.path.exists(exe):
        fail(f"{exe} not found: run tools/compile_shaders.sh (or .bat) once to fetch sokol-shdc")
    return exe


def main():
    if len(sys.argv) != 2:
        fail("usage: compile_shader_material.py <shaders.glsl>")
    path = sys.argv[1]
    with open(path) as f:
        programs = split_programs(f.read(), path)

    shdc_src = []
    for p in programs:
        varyings = {}
        tex_slot = [0]
        vs = translate_stage(p, 0, p.vs, varyings, tex_slot)
        fs = translate_stage(p, 1, p.fs, varyings, tex_slot)
        shdc_src.append(f"@vs {p.name}_vs\n{vs}@end\n\n@fs {p.name}_fs\n{fs}@end\n\n@program {p.name} {p.name}_vs {p.name}_fs\n")

    with tempfile.TemporaryDirectory() as tmp:
        src_path = os.path.join(tmp, "material.glsl")
        with open(src_path, "w") as f:
            f.write("\n".join(shdc_src))
        out_base = os.path.join(tmp, "out")
        r = subprocess.run([find_shdc(), "--input", src_path, "--output", out_base, "--slang", ":".join(SLANGS),
                            "--format", "bare_yaml", "--no-log-cmdline"], capture_output=True, text=True)
        if r.returncode != 0:
            sys.stderr.write("generated GLSL:\n")
            for i, line in enumerate("\n".join(shdc_src).splitlines(), 1):
                sys.stderr.write(f"{i:4}: {line}\n")
            sys.stderr.write(r.stdout + r.stderr)
            fail("sokol-shdc failed")
        with open(out_base + "_reflection.yaml") as f:
            refl = parse_yaml(f.read())

        def program_refl(slang, name):
            for s in refl["shaders"]:
                if s["slang"] == slang:
                    for pr in s["programs"]:
                        if pr["name"] == name:
                            return pr
            fail(f"no reflection for {slang}/{name}")

        def read_func(func):
            fpath = func["path"]
            if not os.path.isabs(fpath):
                fpath = os.path.join(os.path.dirname(out_base), os.path.basename(fpath))
            with open(fpath) as f:
                return f.read()

        guard = "TRI_SHADER_" + re.sub(r"\W", "_", os.path.basename(path)).upper() + "_H"
        out = [f"/* Generated by tools/compile_shader_material.py from {os.path.basename(path)}. Do not edit. */",
               f"#ifndef {guard}", f"#define {guard}", '#include "trident.h"', ""]
        for p in programs:
            g = program_refl("glsl410", p.name)
            # check our std140 offsets against the compiled block sizes
            for blk in g.get("uniform_blocks") or []:
                stage = 0 if blk["stage"] == "vertex" else 1
                if blk["size"] != p.block_size[stage]:
                    fail(f"program '{p.name}': block size mismatch ({blk['size']} vs {p.block_size[stage]})")
            used_blocks = {0 if b["stage"] == "vertex" else 1: b for b in (g.get("uniform_blocks") or [])}
            glsl_names = {}
            for stage, b in used_blocks.items():
                glsl_names[stage] = b["glsl_uniforms"][0]["glsl_name"] if b.get("glsl_uniforms") else ""
            pairs = {}
            for tp in g.get("texture_sampler_pairs") or []:
                pairs[tp["view_slot"]] = tp["glsl_name"]
            live_attrs = {a["glsl_name"]: a["slot"] for a in (g.get("attrs") or [])}
            live_textures = {v["texture"]["slot"] for v in (g.get("views") or [])}
            for slang in SLANGS:
                pr = program_refl(slang, p.name)
                for stage, key in ((0, "vertex_func"), (1, "fragment_func")):
                    text = read_func(pr[key])
                    out.append(f"static const char tri__{p.name}_{slang}_{'vs' if stage == 0 else 'fs'}[] =")
                    out.append(c_string(text) + ";")
            out.append(f"static const TriShaderAttributeInfo tri__{p.name}_attributes[] = {{")
            for i, (name, typ) in enumerate(p.attributes):
                comps = {"float": 1, "vec2": 2, "vec3": 3, "vec4": 4}.get(typ)
                if comps is None:
                    fail(f"program '{p.name}': attribute type '{typ}' is not supported")
                out.append(f'    {{ "{name}", {comps}, {1 if name in live_attrs else 0} }},')
            out.append("    { 0 } };")
            out.append(f"static const TriShaderUniformInfo tri__{p.name}_uniforms[] = {{")
            for u in p.uniforms:
                live = 1 if u["stage"] in used_blocks else 0
                out.append(f'    {{ "{u["name"]}", {UNIFORM_TYPES[u["type"]][0]}, {u["stage"]}, {u["offset"]}, {u["count"]}, {u["builtin"]}, {live} }},')
            out.append("    { 0 } };")
            out.append(f"static const TriShaderTextureInfo tri__{p.name}_textures[] = {{")
            for t in p.textures:
                live = 1 if t["slot"] in live_textures else 0
                out.append(f'    {{ "{t["name"]}", {t["stage"]}, {t["slot"]}, {t["cube"]}, "{pairs.get(t["slot"], "")}", {live} }},')
            out.append("    { 0 } };")
            out.append(f"static const TriShaderSource tri_shader_{p.name} = {{")
            out.append(f'    "{p.name}",')
            out.append("    { " + ", ".join(f"tri__{p.name}_{s}_vs" for s in SLANGS) + " },")
            out.append("    { " + ", ".join(f"tri__{p.name}_{s}_fs" for s in SLANGS) + " },")
            out.append(f"    {len(p.attributes)}, tri__{p.name}_attributes,")
            sizes = [p.block_size[s] if s in used_blocks else 0 for s in (0, 1)]
            out.append(f"    {{ {sizes[0]}, {sizes[1]} }},")
            out.append(f'    {{ "{glsl_names.get(0, "")}", "{glsl_names.get(1, "")}" }},')
            out.append(f"    {len(p.uniforms)}, tri__{p.name}_uniforms,")
            out.append(f"    {len(p.textures)}, tri__{p.name}_textures,")
            out.append("};")
            out.append("")
        out.append(f"#endif /* {guard} */")
    with open(path + ".h", "w", newline="\n") as f:
        f.write("\n".join(out) + "\n")
    print(f"wrote {path}.h ({len(programs)} program{'s' if len(programs) != 1 else ''})")


if __name__ == "__main__":
    main()
