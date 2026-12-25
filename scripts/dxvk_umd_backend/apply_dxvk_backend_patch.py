#!/usr/bin/env python3
"""Patch DXVK v2.5.3 source tree to build lapis_dxvk_backend.dll with zero DXGI/D3D11 imports."""
import pathlib
import shutil
import sys


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit(f"Usage: {sys.argv[0]} <dxvk-src>")

    src_root = pathlib.Path(sys.argv[1]).resolve()
    here = pathlib.Path(__file__).resolve().parent

    d3d11_dir = src_root / "src" / "d3d11"
    for name in ("lapis_dxvk_backend.h", "lapis_dxvk_backend.cpp", "lapis_dxvk_backend.def"):
        shutil.copy2(here / name, d3d11_dir / name)
        print(f"[patch] copied {name} -> {d3d11_dir / name}")

    # 1. Allow enable_d3d11=true with enable_dxgi=false in src/meson.build
    src_meson = src_root / "src" / "meson.build"
    text = src_meson.read_text(encoding="utf-8")
    old_guard = (
        "if get_option('enable_d3d11')\n"
        "  if not get_option('enable_dxgi')\n"
        "    error('DXGI is required for D3D11.')\n"
        "  endif\n"
        "  subdir('d3d11')\n"
        "endif"
    )
    new_guard = (
        "if get_option('enable_d3d11')\n"
        "  subdir('d3d11')\n"
        "endif"
    )
    if old_guard not in text:
        raise SystemExit("[patch] FAILED: could not find enable_d3d11 guard in src/meson.build")
    src_meson.write_text(text.replace(old_guard, new_guard, 1), encoding="utf-8")
    print("[patch] updated src/meson.build")

    # 2. Patch src/d3d11/meson.build to build lapis_dxvk_backend.dll without lib_dxgi
    d3d11_meson = d3d11_dir / "meson.build"
    m = d3d11_meson.read_text(encoding="utf-8")

    replacements = [
        ("  'd3d11_main.cpp',\n", "  'lapis_dxvk_backend.cpp',\n"),
        (
            "if platform == 'windows'\n"
            "  d3d11_dxgi_dep = lib_dxgi\n"
            "else\n"
            "  d3d11_ld_args      += [ '-Wl,--version-script', join_paths(meson.current_source_dir(), 'd3d11.sym') ]\n"
            "  d3d11_link_depends += files('d3d11.sym')\n"
            "  d3d11_dxgi_dep = dxgi_dep\n"
            "endif",
            "# lapis_dxvk_backend: intentionally drop lib_dxgi to keep zero dxgi.dll imports\n",
        ),
        (
            "d3d11_dll = shared_library(dxvk_name_prefix+'d3d11', dxgi_common_src + d3d11_src + d3d10_src,\n"
            "    glsl_generator.process(d3d11_shaders), d3d11_res,\n"
            "  dependencies        : [ d3d11_dxgi_dep, dxbc_dep, dxvk_dep ],\n"
            "  include_directories : dxvk_include_path,\n"
            "  install             : true,\n"
            "  vs_module_defs      : 'd3d11'+def_spec_ext,",
            "d3d11_dll = shared_library('lapis_dxvk_backend', dxgi_common_src + d3d11_src + d3d10_src,\n"
            "    glsl_generator.process(d3d11_shaders), d3d11_res,\n"
            "  dependencies        : [ dxbc_dep, dxvk_dep ],\n"
            "  include_directories : dxvk_include_path,\n"
            "  install             : true,\n"
            "  vs_module_defs      : 'lapis_dxvk_backend.def',",
        ),
    ]
    for old, new in replacements:
        if old not in m:
            raise SystemExit(f"[patch] FAILED: snippet not found in src/d3d11/meson.build:\n{old}")
        m = m.replace(old, new, 1)

    d3d11_meson.write_text(m, encoding="utf-8")
    print("[patch] updated src/d3d11/meson.build")


if __name__ == "__main__":
    main()
