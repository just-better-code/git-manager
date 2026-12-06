#!/usr/bin/env python3
"""Verify a local Ubuntu package without installing it or touching user settings."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile


def run(arguments, env=None):
    result = subprocess.run(arguments, env=env, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f"Command failed: {arguments[0]}\n{result.stdout}{result.stderr}")
    return result.stdout.strip()


def verify(package):
    project = Path(__file__).resolve().parent.parent
    package = package.resolve(strict=True)
    if run(["dpkg-deb", "-f", str(package), "Package"]) != "git-manager":
        raise RuntimeError("Expected a git-manager package")
    architecture = run(["dpkg-deb", "-f", str(package), "Architecture"])
    if architecture != run(["dpkg", "--print-architecture"]):
        raise RuntimeError(f"Package architecture {architecture} differs from the host")
    build = project / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="verify-ubuntu-", dir=build) as temporary:
        directory = Path(temporary)
        root = directory / "root"
        run(["dpkg-deb", "-x", str(package), str(root)])
        application = root / "usr/bin/git-manager"
        commit_job = root / "usr/bin/git-manager-commit-job"
        engine = root / "usr/libexec/git-manager/git-flow"
        desktop = root / "usr/share/applications/io.github.justbettercode.GitManager.desktop"
        icon = root / "usr/share/icons/hicolor/512x512/apps/io.github.justbettercode.GitManager.app.png"
        for path in (application, commit_job, engine, desktop,
                     icon,
                     root / "usr/share/doc/git-manager/copyright",
                     root / "usr/share/doc/git-manager/git-flow-LICENSE",
                     root / "usr/share/doc/git-manager/lucide-LICENSE"):
            if not path.is_file():
                raise RuntimeError(f"Missing package file: {path.relative_to(root)}")
        if icon.read_bytes() != (project / "rsrc/git-manager.png").read_bytes():
            raise RuntimeError("Packaged application icon differs from the supplied original")
        if not re.search(r"^Icon=io\.github\.justbettercode\.GitManager\.app$", desktop.read_text(), re.MULTILINE):
            raise RuntimeError("Desktop launcher does not reference the application icon")
        manifests = list(root.rglob("supported-languages.txt"))
        if len(manifests) != 1:
            raise RuntimeError("Expected one supported language catalog manifest")
        expected = set(manifests[0].read_text().splitlines())
        catalogs = {path.stem.removeprefix("gittyup_") for path in manifests[0].parent.glob("gittyup_*.qm")}
        if catalogs != expected:
            raise RuntimeError(f"Packaged translations {catalogs} differ from supported languages {expected}")
        if not all(os.access(path, os.X_OK) for path in (application, commit_job, engine)):
            raise RuntimeError("Packaged application and Flow engine must be executable")
        run(["desktop-file-validate", str(desktop)])
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen",
                   DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent")
        env.pop("LD_LIBRARY_PATH", None)
        for variable, name in (("XDG_CONFIG_HOME", "config"), ("XDG_DATA_HOME", "data"),
                               ("XDG_CACHE_HOME", "cache")):
            target = directory / name
            target.mkdir()
            env[variable] = str(target)
        linking = run(["ldd", str(application)], env)
        if "not found" in linking or "/build/deps/" in linking:
            raise RuntimeError(f"Runtime dependencies are unavailable or resolve to a build sysroot:\n{linking}")
        dynamic = run(["readelf", "-d", str(application)])
        for value in re.findall(r"\((?:RUNPATH|RPATH)\).*?\[(.*?)\]", dynamic):
            for entry in value.split(":"):
                if entry and not entry.startswith(("$ORIGIN", "${ORIGIN}")):
                    raise RuntimeError(f"Non-portable packaged library path: {entry}")
        print(run([str(application), "--version"], env), flush=True)
        print(run([str(commit_job), "--version"], env), flush=True)
        engine_version = run([str(engine), "version"], env)
        if "git-flow-next" not in engine_version:
            raise RuntimeError(f"Unexpected Flow engine: {engine_version}")
        print(engine_version, flush=True)
        process = subprocess.Popen([str(application)], env=env, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, text=True)
        try:
            output, _ = process.communicate(timeout=4)
        except subprocess.TimeoutExpired:
            process.terminate()
            try:
                output, _ = process.communicate(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.communicate()
                raise RuntimeError("Application did not terminate after the startup check")
        else:
            raise RuntimeError(f"Application exited early ({process.returncode}):\n{output}")
        print("Packaged application stayed running for 4 seconds.", flush=True)
        if output.strip():
            print(output[-1500:].strip(), flush=True)
        print(run(["apt-get", "--simulate", "install", str(package)]), flush=True)
    print(f"SHA256: {hashlib.sha256(package.read_bytes()).hexdigest()}")
    print(f"Package verified: {package}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="Path to the .deb built for this Ubuntu host")
    arguments = parser.parse_args()
    try:
        verify(arguments.package)
    except (OSError, RuntimeError) as error:
        parser.exit(1, f"Package verification failed: {error}\n")
