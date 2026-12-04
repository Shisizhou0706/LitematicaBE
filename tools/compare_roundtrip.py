"""比较两个 .litematic 的逐格方块名和状态；使用项目现有离线解析器。"""
import argparse
import subprocess
from pathlib import Path


def load(parser: Path, path: Path):
    result = subprocess.run([str(parser.resolve()), str(path.resolve())], check=True,
                            capture_output=True, encoding='utf-8')
    rows = {}
    for line in result.stdout.splitlines():
        if not line.startswith('BLOCK '):
            continue
        _, x, y, z, name, *props = line.split(maxsplit=5)
        pos = tuple(map(int, (x, y, z)))
        if pos in rows:
            raise ValueError(f'{path}: 重复坐标 {pos}')
        states = tuple(sorted((props[0].rstrip(';').split(';')))) if props else ()
        rows[pos] = (name, states)
    return rows


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ('parser', 'original', 'exported'):
        cli.add_argument(name, type=Path)
    args = cli.parse_args()
    before = load(args.parser, args.original)
    after = load(args.parser, args.exported)
    if not before:
        cli.error('原文件没有非空气测试格')
    mismatches = 0
    for pos in sorted(before.keys() | after.keys()):
        old, new = before.get(pos), after.get(pos)
        if old != new:
            print(f'{pos}: {old} -> {new}')
            mismatches += 1
    print(f'原图 {len(before)} 格；导出 {len(after)} 格；差异 {mismatches} 格')
    return int(mismatches != 0)


if __name__ == '__main__':
    raise SystemExit(main())
