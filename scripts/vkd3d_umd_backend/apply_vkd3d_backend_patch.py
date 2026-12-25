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

    # Extract dependencies / include_directories / link_with from d3d12core shared_library call
    m_inc = re.search(r"include_directories\s*:\s*([^,\n\)]+)", orig)
    m_dep = re.search(r"dependencies\s*:\s*(\[[^\]]+\])", orig)
    m_lnk = re.search(r"link_with\s*:\s*(\[[^\]]+\])", orig)
    m_arg = re.search(r"cpp_args\s*:\s*(\[[^\]]+\])", orig)

    inc_expr = m_inc.group(1).strip() if m_inc else "vkd3d_public_includes"
    dep_expr = m_dep.group(1).strip() if m_dep else "[]"
    # Drop any dxgi dependency if present
    dep_expr = re.sub(r"\b[a-zA-Z0-9_]*dxgi[a-zA-Z0-9_]*\s*,?", "", dep_expr)
    lnk_expr = m_lnk.group(1).strip() if m_lnk else "[]"
    cpp_args_line = f"  cpp_args            : {m_arg.group(1).strip()},\n" if m_arg else ""

    # Append lapis_vkd3d_backend shared_library target
    append_block = (
        "\n# --- Added by lapis_vkd3d_backend patch ---\n"
        "lapis_vkd3d_backend_dll = shared_library('lapis_vkd3d_backend',\n"
        "  files('lapis_vkd3d_backend.cpp'),\n"
        f"  include_directories : {inc_expr},\n"
        f"  dependencies        : {dep_expr},\n"
        f"  link_with           : {lnk_expr},\n"
        f"{cpp_args_line}"
        "  vs_module_defs      : 'lapis_vkd3d_backend.def',\n"
        "  install             : true,\n"
        "  name_prefix         : '',\n"
        "  override_options    : ['cpp_std=c++17'],\n"
        ")\n"
    )

    meson_path.write_text(orig + append_block, encoding="utf-8")
    print("=== libs/d3d12core/meson.build (patched tail) ===")
    print(append_block)


if __name__ == "__main__":
    main()
