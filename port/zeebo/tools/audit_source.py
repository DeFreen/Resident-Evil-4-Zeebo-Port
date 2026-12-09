#!/usr/bin/env python3
"""Rebase the recorded 3DS/DC build and report actual Zeebo integration gaps.
This never substitutes missing functions or reports the engine as linked.
"""
import argparse
import json
from pathlib import Path
import posixpath
import re
import shlex

HERE = Path(__file__).resolve().parent.parent
REPO = HERE.parent.parent
# build-recipe/ inside the repository (GitHub layout) or next to it (original layout)
RECORD = REPO / "build-recipe" if (REPO / "build-recipe" / "log.txt").is_file() else REPO.parent / "build-recipe"


def mapped(path):
    roots = {"/home/claude/lamb2k/re4dc/": REPO, "/home/claude/fakedc/": RECORD}
    for prefix, root in roots.items():
        if path.startswith(prefix):
            return root / path[len(prefix):]
    return None


def audit():
    jobs, missing, modules, kos = [], [], set(), 0
    for line in (RECORD / "log.txt").read_text(errors="replace").splitlines():
        fields = line.split("\t", 2)
        if len(fields) != 3:
            continue
        cwd, compiler, raw = fields
        args = shlex.split(raw)
        if compiler not in ("sh-elf-gcc", "sh-elf-g++") or "-c" not in args:
            continue
        sources = [x for x in args if x.endswith((".c", ".cpp", ".cc"))]
        if not sources or "-o" not in args:
            continue
        source = posixpath.normpath(posixpath.join(cwd, sources[0]))
        out = args[args.index("-o") + 1]
        if out == "/dev/null":
            continue
        if "/kos/kernel/" in source or "/kosfix/" in source:
            kos += 1
            continue
        local = mapped(source)
        if "/platform/sdk/gen/" in source:
            overlay = HERE / "generated" / "sdk" / Path(source).name
            if overlay.is_file():
                local = overlay
        found = local is not None and local.is_file()
        if not found:
            missing.append(source)
        match = re.search(r"/mod/([^/]+)/", out)
        if match:
            modules.add(match[1])
        jobs.append({"source": str(local) if local else source, "exists": found,
                     "compiler": compiler, "recorded_object": out, "recorded_args": args})
    ppc_regs = 0
    for path in (REPO / "src").rglob("*.cpp"):
        ppc_regs += len(re.findall(r"\bPPC_REG\s*\(", path.read_text(errors="replace")))
    return {
        "target": "Zeebo validation/bootstrap", "engine_linked": False,
        "recorded_compile_units": len(jobs), "unique_sources": len({j["source"] for j in jobs}),
        "replaced_kos_units": kos, "module_groups": sorted(modules),
        "missing_sources": sorted(set(missing)), "ppc_register_declarations": ppc_regs,
        "integration_requirements": [
            "Replace libctru/Citro3D/ndsp services; use BREW ARM soft-float ABI",
            "Bind full KOS wait/mutex/semaphore/IRQ semantics; cooperative fibers alone are not KOS preemption",
            "Preserve initialization of PPC_REG locals and writable string/data tables",
            "Replace 3DS if-constexpr pointer helpers with ABI-correct overloads for old GCC",
            "Recover overlay loading: 3DS build links overlay modules resident, unsafe to assume within 32 MiB",
            "Translate TA state/textures to GLES10 fixed function; never require AEEIID_GLES11",
            "Measure total loaded module+BSS+heap overlap before starting recovered main",
        ],
        "memory_policy": {"total_available": 32 * 1024 * 1024,
                          "package_index_cap": 1024 * 1024, "package_block_cache": 65536,
                          "package_inflate_input": 65536, "fiber_stacks_cap": 1024 * 1024,
                          "graphics_test_profile": "flat/untextured first, then bounded RGB565 textures; no postprocessing"},
        "jobs": jobs,
    }


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--output", type=Path, default=HERE / "generated" / "source_audit.json")
    args = p.parse_args()
    report = audit()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps({k: v for k, v in report.items() if k != "jobs"}, indent=2))


if __name__ == "__main__":
    main()
