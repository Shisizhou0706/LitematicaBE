"""Prepare the Windows SDK from pinned upstream files before xmake configures."""
import hashlib
import io
from pathlib import Path
import subprocess
from zipfile import ZipFile

REPO = "Ieckseyr/HologramLib"
VERSION = "26.60.8"
COMMIT = "b22e18e68f1475ef2ba290bd43cee5dd7e8cab00"
RELEASE = f"https://github.com/{REPO}/releases/download/v{VERSION}"
HEADERS = f"https://raw.githubusercontent.com/{REPO}/{COMMIT}/include/hologramlib"


def fetch(url, digest):
    data = subprocess.check_output(["curl.exe", "-fsSL", "--retry", "3", "--max-time", "180", url])
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"SHA-256 mismatch: {url}")
    return data


def exports(path):
    output = subprocess.check_output(["llvm-readobj", "--coff-exports", path], text=True)
    return [line.split()[1] for line in output.splitlines() if line.startswith("  Name: ")]


def prepare(root):
    include = root / "include/hologramlib"
    lib = root / "lib"
    include.mkdir(parents=True)
    lib.mkdir()
    for name, digest in {
        "AbiCompat.h": "09d3253d95a038d89b7eaff0220d31516ea12f6ab0dc93b29bc61c396e9d3b30",
        "HologramLib.h": "49e3ad345a22273eccb3d41270f3aa11526930ec7e5b6950022fb2b879dd360b",
    }.items():
        (include / name).write_bytes(fetch(f"{HEADERS}/{name}", digest))

    # The LeviLamina release omits the import library. Recreate it from its exports.
    plugin = fetch(f"{RELEASE}/LeviLamina-HologramLib-{VERSION}.zip",
                   "40ea176a3247327764a79ded5dd3393903db496bcec272d1c2031d296c44174f")
    dll = root / "HologramLib.dll"
    with ZipFile(io.BytesIO(plugin)) as archive:
        dll.write_bytes(archive.read("HologramLib/HologramLib.dll"))
    definition = root / "HologramLib.def"
    definition.write_text("LIBRARY HologramLib.dll\nEXPORTS\n" + "\n".join(exports(dll)) + "\n", encoding="ascii")
    subprocess.run(["llvm-dlltool", "-m", "i386:x86-64", "-d", definition,
                    "-l", lib / "HologramLib.lib"], check=True)

    # Only the wheel ships the standalone encoder. No Python package installation.
    wheel = fetch(f"{RELEASE}/Endstone-HologramLib-{VERSION}-py3-none-win_amd64.whl",
                  "a649ec9a865866c31f0d201b81f3ff96b5c945984d605b90728a4e78ad76edfc")
    core = root / "holo_core.dll"
    with ZipFile(io.BytesIO(wheel)) as archive:
        core.write_bytes(archive.read("hologramlib_endstone/_native/holo_core.dll"))
    required = {"holo_core_encode_update_subchunk_blocks", "holo_core_packet_id_update_subchunk_blocks"}
    if not required.issubset(exports(core)):
        raise ValueError("Missing holo_core batch encoder exports")


if __name__ == "__main__":
    prepare(Path("hologramlib"))
