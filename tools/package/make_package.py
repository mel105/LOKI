"""
Build the LOKI Studio package for Windows: one zip that runs on a PC without
Python, MSYS2 or gnuplot.

    python tools/package/make_package.py

Needs Windows, MSYS2 UCRT64 (gcc, cmake, zlib, curl) and Python 3.9+ from
python.org (not the MSYS2 one). Everything is made in build/package/; the
result is build/package/LOKI_Studio_<version>_win64.zip.

Steps: build the programs, compile CRX2RNX, download gnuplot, pack Studio with
PyInstaller, collect DLLs, licences and samples, zip.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import sysconfig
import tarfile
import urllib.request
import zipfile
from importlib import metadata
from pathlib import Path
from typing import Dict, Iterable, List

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
OUT = ROOT / "build" / "package"
CACHE = OUT / "cache"
VENV = OUT / "venv"
APP_NAME = "LOKI Studio"

PYINSTALLER = "pyinstaller==6.22.3"

# matplotlib loads the writer of a file format by name, so PyInstaller cannot see it.
PLOT_BACKENDS = ("agg", "pdf", "ps", "svg")

# Official gnuplot build. The MSYS2 one is linked with GNU readline (GPL), which
# the gnuplot licence does not allow to pass on; this one is not.
GNUPLOT_URL = ("https://sourceforge.net/projects/gnuplot/files/gnuplot/6.0.2/"
               "gp602-win64-mingw.zip/download")
GNUPLOT_SHA256 = "3786824693143ffb6ce720e757633f141d43b114ae969cade962b1320066fa8e"

# RNXCMP 4.1.0 source by GSI Japan, as shipped in the "hatanaka" package on PyPI
# (the GSI page has no direct link that a script could use).
RNXCMP_URL = ("https://files.pythonhosted.org/packages/21/85/"
              "1e4cab748ce31784fdd6fdbd1be103b3a43566162246f77a0a65f5e6be9c/"
              "hatanaka-2.8.1.tar.gz")
RNXCMP_SHA256 = "96c1abdcf7bb3bc010da8314db38b3f458120b254f866652f20ac1c929846907"
RNXCMP_DIR = "hatanaka-2.8.1"
GRIDS = 6                               # files of cmake/GeodeticGrids.cmake


def log(text: str) -> None:
    print(f"[package] {text}", flush=True)


def run(cmd: List[object], **kw) -> None:
    log("$ " + " ".join(str(c) for c in cmd))
    subprocess.run([str(c) for c in cmd], check=True, **kw)


def download(url: str, sha256: str, name: str) -> Path:
    """Download into the cache; the checksum guards against a changed file."""
    path = CACHE / name
    if not path.is_file():
        log(f"downloading {name}")
        CACHE.mkdir(parents=True, exist_ok=True)
        req = urllib.request.Request(url, headers={"User-Agent": "curl/8"})
        part = path.with_suffix(path.suffix + ".part")
        with urllib.request.urlopen(req, timeout=300) as r, open(part, "wb") as f:
            shutil.copyfileobj(r, f)
        part.replace(path)
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    if digest != sha256:
        path.unlink()
        sys.exit(f"{name}: checksum {digest} differs from the expected {sha256}.")
    return path


def find_mingw(option: str) -> Path:
    candidates = [Path(option)] if option else []
    gxx = shutil.which("g++")
    if gxx:
        candidates.append(Path(gxx).parent)
    candidates.append(Path("C:/msys64/ucrt64/bin"))
    for c in candidates:
        if (c / "g++.exe").is_file() and (c / "cmake.exe").is_file():
            return c
    sys.exit("g++.exe and cmake.exe not found. Use --mingw-bin <msys64>/ucrt64/bin.")


# ---- LOKI programs --------------------------------------------------------------


def build_programs(mingw: Path, cmake_args: List[str]) -> Path:
    build = OUT / "cmake"
    env = dict(os.environ, PATH=f"{mingw}{os.pathsep}{os.environ['PATH']}")
    generator = "Ninja" if (mingw / "ninja.exe").is_file() else "MinGW Makefiles"
    cmake = mingw / "cmake.exe"
    run([cmake, "-S", ROOT, "-B", build, "-G", generator, "-DCMAKE_BUILD_TYPE=Release",
         "-DLOKI_BUILD_TESTS=OFF", "-DLOKI_BUILD_DEMOS=OFF", *cmake_args], env=env)
    run([cmake, "--build", build, "--parallel", str(os.cpu_count() or 2)], env=env)
    return build


def studio_modules() -> list:
    sys.path.insert(0, str(ROOT / "gui"))
    from studio import modules
    return modules.MODULES


def copy_programs(build: Path, dest: Path, mingw: Path) -> List[Path]:
    exes = []
    for m in studio_modules():
        src = build / "apps" / m.app_dir / f"{m.exe}.exe"
        dst = dest / "apps" / m.app_dir / src.name
        dst.parent.mkdir(parents=True, exist_ok=True)
        run([mingw / "strip.exe", "-o", dst, src])
        exes.append(dst)
    return exes


def imports(path: Path) -> List[str]:
    import pefile     # installed in the build venv together with PyInstaller
    pe = pefile.PE(str(path), fast_load=True)
    pe.parse_data_directories(directories=[
        pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"],
        pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT"]])
    entries = (list(getattr(pe, "DIRECTORY_ENTRY_IMPORT", []))
               + list(getattr(pe, "DIRECTORY_ENTRY_DELAY_IMPORT", [])))
    names = [e.dll.decode().lower() for e in entries]
    pe.close()
    return names


def dll_closure(files: Iterable[Path], directory: Path) -> List[Path]:
    """All DLLs of directory that the files need, directly or through other DLLs."""
    available: Dict[str, Path] = {p.name.lower(): p for p in directory.glob("*.dll")}
    found: Dict[str, Path] = {}
    todo = list(files)
    while todo:
        for name in imports(todo.pop()):
            if name in available and name not in found:
                found[name] = available[name]
                todo.append(available[name])
    return [found[n] for n in sorted(found)]


# ---- third-party tools ----------------------------------------------------------


def add_crx2rnx(mingw: Path, dest: Path, licenses: Path) -> None:
    with tarfile.open(download(RNXCMP_URL, RNXCMP_SHA256, "hatanaka.tar.gz")) as tar:
        source = tar.extractfile(f"{RNXCMP_DIR}/rnxcmp/source/crx2rnx.c").read()
        licence = tar.extractfile(f"{RNXCMP_DIR}/LICENSE").read()
    src = OUT / "crx2rnx.c"
    src.write_bytes(source)
    dest.mkdir(parents=True)
    env = dict(os.environ, PATH=f"{mingw}{os.pathsep}{os.environ['PATH']}")
    run([mingw / "gcc.exe", "-O2", "-static", "-s", "-o", dest / "CRX2RNX.exe", src], env=env)
    folder = licenses / "RNXCMP"
    folder.mkdir(parents=True)
    (folder / "LICENSE.txt").write_bytes(licence)


def add_grids(dest: Path, licenses: Path) -> None:
    """Official grids for S-JTSK and national heights and the grid of GPT3, downloaded by CMake."""
    folder = ROOT / "data" / "grids"
    grids = sorted([*folder.glob("*.tif"), *folder.glob("*.grd")])
    if len(grids) != GRIDS:
        sys.exit(f"{len(grids)} of {GRIDS} geodetic grids are in data/grids, run cmake again online.")
    dest.mkdir(parents=True)
    for g in grids:
        shutil.copy2(g, dest)
    folder = licenses / "geodetic_grids"
    folder.mkdir(parents=True)
    (folder / "LICENSE.txt").write_text(
        "Grids in data/grids: sk_gku_* (c) GKU Bratislava, cz_cuzk_* (c) CUZK.\n"
        "Taken unchanged from PROJ-data (https://github.com/OSGeo/PROJ-data).\n"
        "gpt3_5.grd: GPT3, VMF Data Server, TU Wien, https://doi.org/10.17616/R3RD2H, unchanged.\n"
        "Licence: Creative Commons Attribution 4.0, https://creativecommons.org/licenses/by/4.0/\n",
        encoding="utf-8")


def add_gnuplot(dest: Path) -> None:
    """gnuplot.exe with the DLLs it loads; no demos, manual or other terminals."""
    unpacked = OUT / "gnuplot"
    shutil.rmtree(unpacked, ignore_errors=True)
    with zipfile.ZipFile(download(GNUPLOT_URL, GNUPLOT_SHA256, "gnuplot.zip")) as z:
        z.extractall(unpacked)
    src = unpacked / "gnuplot"
    (dest / "bin").mkdir(parents=True)
    exe = src / "bin" / "gnuplot.exe"
    for p in [exe, *dll_closure([exe], src / "bin")]:
        shutil.copy2(p, dest / "bin")
    for name in ("share", "etc", "license"):
        shutil.copytree(src / name, dest / name)
    for name in ("Copyright", "README"):
        shutil.copy2(src / name, dest)


# ---- LOKI Studio ----------------------------------------------------------------


def make_venv() -> Path:
    python = VENV / "Scripts" / "python.exe"
    if not python.is_file():
        run([sys.executable, "-m", "venv", VENV])
    run([python, "-m", "pip", "install", "--quiet", "--disable-pip-version-check",
         PYINSTALLER, "-r", ROOT / "gui" / "requirements-plots.txt"])
    return python


def pack_studio(python: Path) -> Path:
    gui = ROOT / "gui"
    work = OUT / "pyinstaller"
    data = [(gui / "studio" / "static", "studio/static"),
            (gui / "studio" / "hints", "studio/hints"),
            (gui / "loki_studio.png", ".")]
    cmd = [python, "-m", "PyInstaller", "--noconfirm", "--clean", "--windowed", "--onedir",
           "--name", APP_NAME, "--icon", gui / "loki_studio.ico", "--paths", gui,
           "--exclude-module", "tkinter",
           "--distpath", work / "dist", "--workpath", work / "build", "--specpath", work]
    for backend in PLOT_BACKENDS:
        cmd += ["--hidden-import", f"matplotlib.backends.backend_{backend}"]
    for src, dst in data:
        cmd += ["--add-data", f"{src}{os.pathsep}{dst}"]
    run([*cmd, gui / "loki_studio.pyw"])
    return work / "dist" / APP_NAME


def add_configs(package: Path) -> None:
    """Default configs that work on the bundled samples; GNSS has no sample."""
    shutil.copytree(ROOT / "samples" / "config", package / "config")
    for m in studio_modules():
        if not (package / "config" / m.config).is_file():
            shutil.copy2(ROOT / "config" / m.config, package / "config")
    shutil.copytree(ROOT / "samples" / "INPUT", package / "samples" / "INPUT")


def write_settings(package: Path) -> None:
    settings = json.loads((ROOT / "gui" / "loki_studio.json").read_text(encoding="utf-8"))
    settings.update(build_dir="programs", workspace="~/LOKI_WS", samples_dir="samples",
                    extra_path=["programs/dll", "gnuplot/bin"])
    (package / "loki_studio.json").write_text(json.dumps(settings, indent=4) + "\n",
                                              encoding="utf-8")


# ---- licences -------------------------------------------------------------------


def dll_packages(dlls: List[Path], mingw: Path) -> Dict[str, List[str]]:
    """MSYS2 package (with version) -> its DLLs."""
    pacman = mingw.parents[1] / "usr" / "bin" / "pacman.exe"
    owners: Dict[str, List[str]] = {}
    for dll in dlls:
        out = subprocess.run([str(pacman), "-Qo", f"/{mingw.parent.name}/bin/{dll.name}"],
                             capture_output=True, text=True, check=True,
                             env=dict(os.environ, LC_ALL="C")).stdout
        match = re.search(r"is owned by (\S+) (\S+)", out)
        if not match:
            sys.exit(f"pacman does not know the package of {dll.name}: {out}")
        owners.setdefault(f"{match[1]} {match[2]}", []).append(dll.name)
    return owners


def add_python_licenses(folder: Path) -> List[str]:
    """Licence files of the Python packages packed into Studio; returns name and version."""
    # Needed only to build the package, not packed.
    build_only = {"pip", "setuptools", "wheel", "pyinstaller", "pyinstaller-hooks-contrib",
                  "altgraph", "pefile", "pywin32-ctypes"}
    lines = []
    for dist in sorted(metadata.distributions(), key=lambda d: d.metadata["Name"].lower()):
        name = dist.metadata["Name"]
        if name.lower() in build_only:
            continue
        files = [f for f in dist.files or [] if ".dist-info" in str(f)
                 and re.search(r"licen[cs]e|copying|notice", str(f), re.IGNORECASE)
                 and Path(str(dist.locate_file(f))).is_file()]
        if not files:
            log(f"WARNING: Python package {name} has no licence file")
        for f in files:
            dest = folder / name / "_".join(f.parts[1:])
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(str(dist.locate_file(f)), dest)
        lines.append(f"  {name} {dist.version}   https://pypi.org/project/{name}/")
    return lines


def add_licenses(package: Path, build: Path, dlls: List[Path], mingw: Path) -> None:
    folder = package / "licenses"
    deps = build / "_deps"
    for name, files in (("Eigen", deps.glob("eigen3-src/COPYING.*")),
                        ("nlohmann_json", deps.glob("nlohmann_json-src/LICENSE.*")),
                        ("GeographicLib", deps.glob("geographiclib_c-src/LICENSE.*")),
                        ("ERFA", deps.glob("erfa-src/LICENSE*")),
                        ("SGP4", deps.glob("sgp4-src/LICENSE*")),
                        ("Python", [Path(sys.base_prefix) / "LICENSE.txt"])):
        (folder / name).mkdir(parents=True)
        copied = [shutil.copy2(f, folder / name) for f in files]
        if not copied:
            sys.exit(f"No licence file found for {name}.")
    lines = []
    for owner, names in sorted(dll_packages(dlls, mingw).items()):
        pkg = owner.split()[0]
        short = re.sub(r"^mingw-w64-ucrt-x86_64-", "", pkg)
        # Some MSYS2 packages come without the licence text; those are in licenses/ here.
        texts = [d for d in (mingw.parent / "share" / "licenses" / short, HERE / "licenses" / short)
                 if d.is_dir()]
        if not texts:
            sys.exit(f"No licence text for {pkg}. Add it to tools/package/licenses/{short}/.")
        shutil.copytree(texts[0], folder / short, dirs_exist_ok=True)
        lines.append(f"  {owner}\n    {', '.join(names)}\n"
                     f"    source: https://packages.msys2.org/package/{pkg}")
    template = (HERE / "THIRD_PARTY.txt").read_text(encoding="utf-8")
    text = template.replace("@DLLS@", "\n".join(lines))
    text = text.replace("@PYTHON@", "\n".join(add_python_licenses(folder / "Python packages")))
    (folder / "THIRD_PARTY.txt").write_text(text, encoding="utf-8")


# ---- main -----------------------------------------------------------------------


def git_commit() -> str:
    r = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD"], capture_output=True, text=True)
    return r.stdout.strip() or "unknown"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--mingw-bin", default="", help="MSYS2 UCRT64 bin directory")
    ap.add_argument("--no-gnuplot", action="store_true",
                    help="leave gnuplot out (about 45 MB less in the zip); no PNG plots without it")
    ap.add_argument("--cmake-arg", action="append", default=[], help="passed to cmake (repeatable)")
    ap.add_argument("--in-venv", action="store_true", help=argparse.SUPPRESS)
    args = ap.parse_args()

    if sys.platform != "win32" or sysconfig.get_platform().startswith("mingw"):
        sys.exit("Run this on Windows with Python from python.org (not the MSYS2 one).")
    if not args.in_venv:
        # Restart with the Python that has PyInstaller and pefile.
        return subprocess.run([str(make_venv()), str(Path(__file__).resolve()),
                               *sys.argv[1:], "--in-venv"]).returncode

    mingw = find_mingw(args.mingw_bin)
    build = build_programs(mingw, args.cmake_arg)

    package = OUT / "LOKI_Studio"
    shutil.rmtree(package, ignore_errors=True)
    shutil.copytree(pack_studio(Path(sys.executable)), package)
    programs = package / "programs"
    exes = copy_programs(build, programs, mingw)
    dlls = dll_closure(exes, mingw)
    if not any(d.name.lower().startswith("libcurl") for d in dlls):
        sys.exit("loki_gnss was built without libcurl, so it could not download GNSS data.\n"
                 "Install it: pacman -S mingw-w64-ucrt-x86_64-curl")
    (programs / "dll").mkdir()
    for d in dlls:
        shutil.copy2(d, programs / "dll")

    licenses = package / "licenses"
    add_crx2rnx(mingw, package / "tools" / "hatanaka", licenses)
    add_grids(package / "data" / "grids", licenses)
    if not args.no_gnuplot:
        add_gnuplot(package / "gnuplot")
    add_configs(package)
    write_settings(package)
    add_licenses(package, build, dlls, mingw)

    from studio import __version__
    readme = (HERE / "README_PACKAGE.txt").read_text(encoding="utf-8")
    readme = readme.replace("@VERSION@", __version__).replace("@COMMIT@", git_commit())
    (package / "README.txt").write_text(readme, encoding="utf-8")

    archive = OUT / f"LOKI_Studio_{__version__}_win64"
    log("creating the zip")
    shutil.make_archive(str(archive), "zip", OUT, package.name)
    size = sum(f.stat().st_size for f in package.rglob("*") if f.is_file())
    log(f"done: {archive}.zip ({Path(f'{archive}.zip').stat().st_size / 1e6:.0f} MB, "
        f"{size / 1e6:.0f} MB unpacked)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
