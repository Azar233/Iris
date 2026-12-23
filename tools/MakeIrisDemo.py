"""Build an offline Iris demo from the licensed Runtime install, never from a dirty build tree."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path, help="New, empty destination")
    args = parser.parse_args()
    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    if output.exists():
        parser.error("Use a new output directory to avoid mixing files from different builds")

    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        full = Path(tmp) / "runtime"
        demo = Path(tmp) / "demo"
        subprocess.run(["cmake", "--install", str(args.build), "--config", "Release",
                        "--component", "Runtime", "--prefix", str(full)], check=True)
        # Keep the install's dependency notices, DLLs, shaders and environment maps.
        # Spot has no redistribution grant. The source checkout can run it separately.
        entries = [
            "Iris.exe", "IrisBatch.exe", "licenses", "shaders",
            "LICENSE", "README.md", "assets/licenses",
            "assets/icons", "assets/environments", "assets/examples/Studio",
            "assets/models/cube.obj", "assets/models/sphere.obj",
            "assets/benchmarks/m3c/stanford", "assets/examples/Optics",
        ]
        entries.extend(p.name for p in full.glob("*.dll"))
        for name in entries:
            src, dst = full / name, demo / name
            dst.parent.mkdir(exist_ok=True, parents=True)
            if src.is_dir():
                ignore = shutil.ignore_patterns("cow.myscene", "cow.renderjob") if src.name == "Optics" else None
                shutil.copytree(src, dst, ignore=ignore)
            else:
                shutil.copy2(src, dst)
        for name in ("cornell", "opaque", "glass", "ceramic", "copper"):
            subprocess.run([str(demo / "IrisBatch.exe"), "validate",
                            f"assets/examples/Optics/{name}.renderjob"], cwd=demo, check=True)
        for folder in (full, demo):
            size = sum(p.stat().st_size for p in folder.rglob("*") if p.is_file())
            print(f"{folder.name}: {size} bytes")
        demo.rename(output)


if __name__ == "__main__":
    main()
