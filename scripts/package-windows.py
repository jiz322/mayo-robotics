"""Package a trusted x64 Mayo Robotics release build with the Mayo 0.10.0 runtime."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from urllib.request import urlopen
import xml.etree.ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo


ROOT = Path(__file__).resolve().parents[1]
RUNTIME = "Mayo-0.10.0-win64-binaries"
RUNTIME_URL = f"https://github.com/fougue/mayo/releases/download/v0.10.0/{RUNTIME}.zip"
RUNTIME_SHA256 = "4cd2df02e0d5b113873515b0e222e9944629d432fe731537204a119c3b6d74b2"
PACKAGE = "Mayo-Robotics-Windows-x64"


def digest(path):
    sha = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            sha.update(chunk)
    return sha.hexdigest()


def package_files():
    # Only ship known inputs, never a developer's build or install directory.
    yield "START-HERE.txt", ROOT / "doc/windows-start.txt"
    yield "LICENSE.txt", ROOT / "LICENSE.txt"
    yield "licenses/3rdparty_licenses.md", ROOT / "doc/3rdparty_licenses.md"
    for name in ("Assimp", "FreeImage", "FreeType", "GPLv3", "jemalloc",
                 "oneTBB", "oneTBB-third-party", "OpenVR", "Sources"):
        yield f"licenses/{name}.txt", ROOT / f"doc/windows-runtime/{name}.txt"
    for name in ("inspection-arm.urdf", "step-motion/indexer.step",
                 "step-motion/indexer.urdf", "step-motion/indexer.joints.json"):
        yield f"examples/{name}", ROOT / "examples" / name

    robot = ROOT / "examples/big_thigh/robot.urdf"
    yield "examples/big_thigh/robot.urdf", robot
    meshes = {mesh.attrib["filename"] for mesh in ET.parse(robot).iter("mesh")}
    for name in sorted(meshes):
        if not re.fullmatch(r"assets/[\w.-]+\.stl", name):
            raise ValueError(f"Unexpected Big Thigh mesh path: {name}")
        yield f"examples/big_thigh/{name}", robot.parent / name


def write_package(archive, runtime, viewer):
    if digest(runtime) != RUNTIME_SHA256:
        raise ValueError(f"SHA-256 mismatch for {runtime}. Expected {RUNTIME_SHA256}")
    with ZipFile(archive, "w") as output, ZipFile(runtime) as upstream:
        def add(name, data):
            # Keep file times and permissions independent of the build machine.
            entry = ZipInfo(f"{PACKAGE}/{name}")
            entry.create_system = 0
            entry.external_attr = 0x20
            output.writestr(entry, data, compress_type=ZIP_DEFLATED)

        add("mayo-robotics.exe", viewer.read_bytes())
        for entry in upstream.infolist():
            name = entry.filename.removeprefix(RUNTIME + "/")
            if not entry.is_dir() and name not in ("mayo.exe", "mayo-conv.exe"):
                add(name, upstream.read(entry))
        for name, path in package_files():
            add(name, path.read_bytes())


def smoke_test(archive, temp):
    # Test the extracted download without SDK paths, Qt overrides or a Mayo installation.
    with ZipFile(archive) as package:
        package.extractall(temp)
    folder = temp / PACKAGE
    env = {key: os.environ[key] for key in ("SystemRoot", "TEMP", "TMP", "USERPROFILE")}
    env["PATH"] = os.path.join(env["SystemRoot"], "System32")
    result = subprocess.run(
        [folder / "mayo-robotics.exe", "--version"], cwd=folder, env=env,
        capture_output=True, text=True, timeout=30, creationflags=subprocess.CREATE_NO_WINDOW,
    )
    version = result.stdout.strip()
    if result.returncode or not version.startswith("Mayo Robotics 0.10.0+robot."):
        raise RuntimeError(f"Unexpected viewer result ({result.returncode}): {version} {result.stderr}")
    print(f"Verified {version} in the extracted ZIP")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--viewer", type=Path, required=True, help="Trusted Release mayo.exe to package and run")
    parser.add_argument("--runtime", type=Path, help="Local upstream ZIP (downloaded if omitted)")
    parser.add_argument("--output-dir", type=Path, default=ROOT / "build-windows-package")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("Run on Windows x64 to test the packaged viewer")
    if not args.viewer.is_file():
        parser.error(f"Viewer not found: {args.viewer}")
    args.output_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output_dir.resolve()) as scratch:
        temp = Path(scratch)
        runtime = args.runtime
        if not runtime:
            runtime = temp / f"{RUNTIME}.zip"
            with urlopen(RUNTIME_URL, timeout=90) as response, runtime.open("wb") as dest:
                shutil.copyfileobj(response, dest)
        archive = temp / f"{PACKAGE}.zip"
        write_package(archive, runtime, args.viewer)
        smoke_test(archive, temp)
        checksum = f"{digest(archive)}  {archive.name}\n"
        archive.replace(args.output_dir / archive.name)
        (args.output_dir / (archive.name + ".sha256")).write_bytes(checksum.encode("ascii"))
        print(checksum, end="")


if __name__ == "__main__":
    main()
