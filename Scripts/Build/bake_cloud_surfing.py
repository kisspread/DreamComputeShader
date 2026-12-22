"""Evaluate Cloud Surfing's upstream GLSL bake passes and export linear RGBA tiles.

This script needs an OpenGL 3.3 context, moderngl and numpy. The GLSL constants
are read from an upstream checkout at runtime. See DreamSource/Compute/CloudSurfing/LICENSE.CloudSurfing.txt.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct

import moderngl
import numpy as np


def source_block(html, name):
    m = re.search(r"^const " + name + r"\s*=[^\x60]*\x60([^\x60]*)\x60;", html, re.M)
    if not m or "${" in m[1]:
        raise ValueError(f"Could not read the upstream GLSL constant {name}")
    return m[1]


def desktop_glsl(source):
    return re.sub(r"precision\s+\w+\s+\w+;", "", source.replace("#version 300 es", "#version 330"))


def save_tga(path, rgba):
    h, w, _ = rgba.shape
    path.write_bytes(
        struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, w, h, 32, 0x28)
        + rgba[..., (2, 1, 0, 3)].tobytes()
    )


def atlas(data, columns):
    depth, h, w, _ = data.shape
    return data.reshape(depth // columns, columns, h, w, 4).transpose(0, 2, 1, 3, 4).reshape(
        (depth // columns) * h, columns * w, 4
    )


def bake(index, out):
    raw = index.read_bytes()
    html = raw.decode("utf-8")
    vs = desktop_glsl(source_block(html, "VS"))
    head = desktop_glsl(source_block(html, "HEAD"))
    noise = source_block(html, "NOISE")
    ctx = moderngl.create_standalone_context(require=330)
    out.mkdir(parents=True, exist_ok=True)

    def stage(name, size, dtype, noise_required):
        program = ctx.program(
            vertex_shader=vs,
            fragment_shader=head + (noise if noise_required else "") + source_block(html, name),
        )
        target = ctx.texture((size, size), 4, dtype=dtype)
        framebuffer = ctx.framebuffer([target])
        framebuffer.use()
        return program, ctx.vertex_array(program, []), target

    def volume(name, source, size, mode, columns):
        shader, vao, pixels = stage(source, size, "f1", True)
        if "uMode" in shader:
            shader["uMode"] = mode
        data = np.empty((size, size, size, 4), dtype=np.uint8)
        for z in range(size):
            shader["uZ"] = (z + 0.5) / size
            vao.render(moderngl.TRIANGLES, vertices=3)
            data[z] = np.frombuffer(pixels.read(), dtype=np.uint8).reshape(size, size, 4)
        save_tga(out / f"{name}.tga", atlas(data, columns))
        print(f"{name}: {size} cubed, RGBA channel means {data.mean(axis=(0, 1, 2)) / 255}", flush=True)
        tex = ctx.texture3d((size, size, size), 4, data.tobytes(), dtype="f1")
        tex.build_mipmaps()
        tex.filter = (moderngl.LINEAR_MIPMAP_LINEAR, moderngl.LINEAR)
        tex.repeat_x = tex.repeat_y = tex.repeat_z = True
        return tex

    weather_shader, vao, pixels = stage("FS_WEATHER", 1024, "f2", True)
    vao.render(moderngl.TRIANGLES, vertices=3)
    weather = np.frombuffer(pixels.read(), dtype=np.float16).astype(np.float32).reshape(1024, 1024, 4)
    save_tga(out / "T_CloudSurfWeather.tga", np.round(np.clip(weather, 0, 1) * 255).astype(np.uint8))
    print(f"Cloud weather: 1024 square, RGBA channel means {weather.mean(axis=(0, 1))}", flush=True)

    volumes = [
        volume("CloudSurfShapeAtlas", "FS_SHAPE", 128, 0.0, 16),
        volume("CloudSurfWorleyAtlas", "FS_SHAPE", 64, 1.0, 8),
        volume("CloudSurfDetailAtlas", "FS_DET", 128, 0.0, 16),
    ]
    stats, vao, pixels = stage("FS_STATS", 128, "f2", False)
    for i, (name, tex) in enumerate(zip(("uShape", "uDetail", "uDet"), volumes)):
        tex.use(i)
        stats[name] = i
    samples = []
    for lod in range(7):
        stats["uLod"] = float(lod)
        vao.render(moderngl.TRIANGLES, vertices=3)
        samples.append(np.frombuffer(pixels.read(), dtype=np.float16).astype(np.float32).reshape(-1, 4))
    report = {
        "source_sha256": hashlib.sha256(raw).hexdigest(),
        "renderer": ctx.info["GL_RENDERER"],
        "shape_mean": float(np.mean([frame[:, 0].mean() for frame in samples[:5]])),
        "worley_mean": [float(samples[0][:, i].mean()) for i in (1, 2)],
        "detail_mean": float(samples[0][:, 3].mean()),
        "detail_std": float(samples[0][:, 3].std()),
        "worley_std": float(samples[0][:, 1].std()),
    }
    (out / "CloudBakeStats.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("index", type=Path, help="index.html from the Cloud Surfing source checkout")
    parser.add_argument("output", type=Path)
    options = parser.parse_args()
    bake(options.index, options.output)
