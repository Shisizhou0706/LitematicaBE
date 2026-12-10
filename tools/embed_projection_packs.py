"""生成 DLL 的资源输入。包内容不变时保留文件，避免重复链接。"""

import hashlib
import io
import json
import sys
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo


def build(addon: Path) -> bytes:
    payload = io.BytesIO()
    versions = []
    with ZipFile(payload, "w", compression=ZIP_DEFLATED) as archive:
        for kind, suffix in (("behavior", "BP"), ("resource", "RP")):
            pack = addon / f"LitematicaBE_{suffix}"
            if suffix == "RP":
                blocks = pack / "textures" / "blocks"
                if blocks.is_dir():
                    unexpected = next((item for item in blocks.iterdir() if item.name != "ghost"), None)
                    if unexpected is not None:
                        raise ValueError(f"方块贴图必须放在 textures/blocks/ghost：{unexpected}")
            manifest = json.loads((pack / "manifest.json").read_bytes())
            version = manifest["header"]["version"]
            if len(version) != 3 or any(type(n) is not int or n < 0 for n in version):
                raise ValueError(f"{pack.name} 的版本无效")
            versions.append(version)
            for item in sorted(p for p in pack.rglob("*") if p.is_file()):
                if item.is_symlink():
                    raise ValueError(f"内置包不接受符号链接：{item}")
                entry = ZipInfo(f"{kind}_packs/{pack.name}/{item.relative_to(pack).as_posix()}")
                archive.writestr(entry, item.read_bytes(), compress_type=ZIP_DEFLATED)
    if versions[0] != versions[1]:
        raise ValueError(f"BP 和 RP 版本不同：{versions}")
    return payload.getvalue()


if __name__ == "__main__":
    source, rc = map(Path, sys.argv[1:])
    content = build(source)
    archive = rc.with_suffix(".zip").resolve()
    rc.parent.mkdir(parents=True, exist_ok=True)
    if not archive.is_file() or archive.read_bytes() != content:
        archive.write_bytes(content)
    text = f'// {hashlib.sha256(content).hexdigest()}\n101 RCDATA "{archive.as_posix()}"\n'
    if not rc.is_file() or rc.read_text(encoding="utf-8") != text:
        rc.write_text(text, encoding="utf-8")
