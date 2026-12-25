#!/usr/bin/env python3
"""Patch vkd3d-proton v2.14.1 source tree to build zero-DXGI lapis_vkd3d_backend.dll."""
import pathlib
import re
import shutil
import sys


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit(f"Usage: {sys.argv[0]} <vkd3d-src>")

    src_root = pathlib.Path(sys.argv[1]).resolve()
    here = pathlib.Path(__file__).resolve().parent

    d3d12core_dir = src_root / "libs" / "d3d12core"
    meson_path = d3d12core_dir / "meson.build"
    if not meson_path.exists():
        raise SystemExit(f"[patch] FAILED: missing {meson_path}")

    print("=== libs/d3d12core/meson.build (original) ===")
    orig = meson_path.read_text(encoding="utf-8")
    print(orig)

    for name in ("lapis_vkd3d_backend.h", "lapis_vkd3d_backend.cpp", "lapis_vkd3d_backend.def"):
        shutil.copy2(here / name, d3d12core_dir / name)
        print(f"[patch] copied {name} -> {d3d12core_dir / name}")

    # Append lapis_vkd3d_backend shared_library target with vkd3d_dep ONLY (NO lib_dxgi!)
    append_block = (
        "\n# --- Added by lapis_vkd3d_backend patch ---\n"
        "lapis_vkd3d_backend_dll = shared_library('lapis_vkd3d_backend',\n"
        "  files('lapis_vkd3d_backend.cpp'),\n"
        "  name_prefix         : '',\n"
        "  dependencies        : [ vkd3d_dep ],\n"
        "  include_directories : vkd3d_private_includes,\n"
        "  install             : true,\n"
        "  objects             : d3d12core_needs_defs ? 'lapis_vkd3d_backend.def' : [],\n"
        "  vs_module_defs      : 'lapis_vkd3d_backend.def',\n"
        "  override_options    : ['cpp_std=c++17'],\n"
        ")\n"
    )

    meson_path.write_text(orig + append_block, encoding="utf-8")
    print("=== libs/d3d12core/meson.build (patched tail) ===")
    print(append_block)


if __name__ == "__main__":
    main()
