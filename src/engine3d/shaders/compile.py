"""Compile the used HLSL permutations and embed the target platform's shader table."""

import argparse
import subprocess
import tempfile
from pathlib import Path

SOURCE = Path(__file__).parent
FEATURES = {"Bump": 1, "TwoSided": 2, "XtFresnel": 4}
SURFACE = FEATURES["Bump"] | FEATURES["TwoSided"]
XT_SURFACE = SURFACE | FEATURES["XtFresnel"]
TEXTURES = ("DIFFUSE", "NORMAL", "SPECULAR", "LIGHT", "ENVIRONMENT", "DETAIL", "OCCLUSION")

# Program, vertex attribute locations, texture slots from MaterialPass, and optional features.
# Bump adds both tangent attributes, the normal map and, for XT materials, the detail map.
PROGRAMS = [
    ("SceneBuffer", "012", "0", 0),
    ("SceneBufferAlpha", "012", "0", 0),
    ("BaseNormalShip", "012", "0234", SURFACE),
    ("BaseNormalShipBumpOld", "012", "0234", SURFACE),
    ("XtStandardLighting", "012", "02346", XT_SURFACE),
    ("XtTerraformer", "012", "02346", XT_SURFACE),
    ("XtStandardLightingDamage", "012", "02346", XT_SURFACE),
    ("Boron", "012", "0234", SURFACE),
    ("Paranid", "012", "0234", SURFACE),
    ("Glass", "012", "024", FEATURES["TwoSided"]),
    ("Asteroid", "012", "025", FEATURES["Bump"]),
    ("Moon", "012", "0235", 0),
    ("Planet", "012", "03", 0),
    ("PlanetHaze", "02", "0", 0),
    ("NebulaFog", "01", "0", 0),
    ("ZOnly", "0", "", 0),
    ("ZOnlyAlpha", "01", "0", 0),
    ("Particle", "0123", "0", 0),
    ("BloomNormalize", "01", "0", 0),
    ("BloomFilter", "01", "0", 0),
    ("BloomCombine", "01", "0", 0),
    ("Texenv", "01", "0", 0),
    ("AdditiveEffect", "01", "0", 0),
    ("AdEffects", "01", "0", 0),
    ("RenderPrimitive", "01", "0", 0),
    ("Tag", "0", "", 0),
    ("Overlay", "012", "0", 0),
]


def compile_stage(args, vertex, defines):
    path = SOURCE / ("vertex.hlsl" if vertex else "fragment.hlsl")
    flags = ["-D" + define for define in defines]
    if args.dxc:
        target = "vs_6_0" if vertex else "ps_6_0"
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "shader.dxil"
            subprocess.run(
                [args.dxc, "-T", target, "-E", "main", "-DDXIL", *flags, "-Fo", output, path], check=True
            )
            return output.read_bytes()
    stage = "vert" if vertex else "frag"
    spirv = subprocess.check_output(
        [
            args.glslc,
            "-O",
            "-fauto-combined-image-sampler",
            "-fshader-stage=" + stage,
            *flags,
            path,
            "-o",
            "-",
        ]
    )
    if not args.spirv_cross:
        return spirv
    # SDL's Metal backend consumes NUL-terminated source. Preserve the dense register order.
    return (
        subprocess.check_output(
            [
                args.spirv_cross,
                "-",
                "--msl",
                "--msl-version",
                "20100",
                "--msl-decoration-binding",
            ],
            input=spirv,
        )
        + b"\0"
    )


def mask(indices):
    return sum(1 << int(i) for i in indices)


def variant(args, program, attributes, textures, vertex, bits):
    defines = [program] + [name for name, bit in FEATURES.items() if bits & bit]
    if vertex:
        defines.append("VERTEX")
        if bits & FEATURES["Bump"]:
            attributes += "34"
        uniforms = int(program != "RenderPrimitive" and not program.startswith("Bloom"))
        textures = ""
    else:
        attributes = ""
        if bits & FEATURES["Bump"]:
            textures += "1"
            if program.startswith("Xt"):
                textures += "5"
        for index, slot in enumerate(sorted(textures)):
            defines.append(f"{TEXTURES[int(slot)]}={index}")
        uniforms = int(
            program not in {"ZOnly", "Tag", "Overlay", "SceneBuffer", "SceneBufferAlpha", "BloomNormalize", "BloomCombine"}
        )
    return compile_stage(args, vertex, defines), mask(textures), uniforms, mask(attributes)


def generate(args):
    binaries = {}
    rows = []
    for name, attributes, textures, features in PROGRAMS:
        stages = []
        for vertex in (True, False):
            variants = {}
            ids = []
            for requested in range(8):
                bits = requested & features
                if vertex:
                    bits &= ~FEATURES["TwoSided"]
                if bits not in variants:
                    binary = variant(args, name, attributes, textures, vertex, bits)
                    variants[bits] = binaries.setdefault(binary, len(binaries))
                ids.append(str(variants[bits]))
            stages.append("{" + ", ".join(ids) + "}")
        rows.append("    {" + ", ".join(stages) + "}, // " + name)

    entry = "main0" if args.spirv_cross else "main"
    with args.output.open("w", encoding="utf-8") as out:
        print('#include "engine3d/render/sdl_gpu/gpu_shaders.hpp"', file=out)
        print("namespace x3::engine3d { namespace {", file=out)
        for name, bit in FEATURES.items():
            print(f"static_assert(ShaderFeature::{name} == {bit});", file=out)
        for index, (name, *_) in enumerate(PROGRAMS):
            print(f"static_assert(unsigned(ShaderProgram::{name}) == {index});", file=out)
        print(f"static_assert(unsigned(ShaderProgram::Count) == {len(rows)});", file=out)
        for index, (code, *_) in enumerate(binaries):
            print(f"alignas(4) constexpr unsigned char data{index}[] = {{", file=out)
            for start in range(0, len(code), 32):
                print(",".join(map(str, code[start : start + 32])) + ",", file=out)
            print("};", file=out)
        print("constexpr ShaderBinary binaries[] = {", file=out)
        for index, (_, samplers, uniforms, attributes) in enumerate(binaries):
            print(f'    {{data{index}, "{entry}", {samplers}, {uniforms}, {attributes}}},', file=out)
        print("};\nconstexpr unsigned char programs[][2][8] = {", *rows, "};\n}", sep="\n", file=out)
        print(
            "const ShaderBinary& shaderBinary(ShaderProgram program, bool vertex, unsigned features) {",
            "    return binaries[programs[unsigned(program)][vertex ? 0 : 1][features & 7]];",
            "}",
            "} // namespace x3::engine3d",
            sep="\n",
            file=out,
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    compiler = parser.add_mutually_exclusive_group(required=True)
    compiler.add_argument("--glslc")
    compiler.add_argument("--dxc")
    parser.add_argument("--spirv-cross")
    parser.add_argument("output", type=Path)
    generate(parser.parse_args())
