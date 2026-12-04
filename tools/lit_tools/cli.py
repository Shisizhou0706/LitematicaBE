"""命令行入口：`python -m lit_tools <command>`。"""

from __future__ import annotations

import argparse
import sys

from . import addon, coverage_v2, exportmap, fixture, ghostmap_v2, mapgen, mapgen_v2, mapping, observed, occlusion, paths, placemap, version


def _cmd_version(_: argparse.Namespace) -> int:
    header = version.read_header_version()
    print(f"Version.h      : {header}")
    print(f"xmake.lua      : {version.read_xmake_version()}")
    print(f"lip.toml       : {version.read_lip_version()}")
    print(f"CHANGELOG.md   : {version.read_changelog_version()}")
    errors = version.check()
    if errors:
        for err in errors:
            print(f"[x] {err}", file=sys.stderr)
        return 1
    print("[ok] 版本一致")
    return 0


def _cmd_addon(_: argparse.Namespace) -> int:
    report = addon.check()
    print(f"BP 方块定义 : {report.bp_blocks}")
    print(f"RP 贴图     : {report.rp_textures}")
    print(f"BP 版本     : {'.'.join(map(str, report.bp_version))}")
    print(f"RP 版本     : {'.'.join(map(str, report.rp_version))}")
    for warning in report.warnings:
        print(f"[!] {warning}")
    for err in report.errors[:50]:
        print(f"[x] {err}", file=sys.stderr)
    if len(report.errors) > 50:
        print(f"[x] ... 其余 {len(report.errors) - 50} 条省略", file=sys.stderr)
    if not report.ok:
        return 1
    print("[ok] BP/RP 一致")
    return 0


def _cmd_mapping(args: argparse.Namespace) -> int:
    target = mapping.write()
    try:
        shown = target.relative_to(paths.repo_root())
    except ValueError:
        shown = target
    print(f"[ok] 已生成 {shown}")
    return 0


def _cmd_mapgen(_: argparse.Namespace) -> int:
    try:
        target, report = mapgen.write()
    except (FileNotFoundError, ValueError) as exc:
        print(f"[x] {exc}", file=sys.stderr)
        return 1
    try:
        shown = target.relative_to(paths.repo_root())
    except ValueError:
        shown = target
    print(f"[ok] 已生成 {shown}")
    print(f"     方块条目 {report.blocks}（含状态树 {report.with_states}）")
    print(f"     叶子 {report.leaves}，覆盖深度 {sorted(report.depth_histogram)}")
    return 0


def _cmd_fixture(_: argparse.Namespace) -> int:
    litematic_path, expected_path, expected = fixture.write()
    for path in (litematic_path, expected_path):
        try:
            shown = path.relative_to(paths.repo_root())
        except ValueError:
            shown = path
        print(f"[ok] {shown}")
    print(f"     尺寸 {expected['size']}，非空气方块 {len(expected['blocks'])}，bits {expected['bits']}")
    return 0


def _cmd_occlusion(_: argparse.Namespace) -> int:
    target, report = occlusion.write()
    try:
        shown = target.relative_to(paths.repo_root())
    except ValueError:
        shown = target
    print(f"[ok] 已生成 {shown}")
    print(f"     Java 方块 {report.java_blocks} → 白名单 {report.transparent} 个")
    top = report.by_rule.most_common(6)
    print("     规则命中：" + "、".join(f"{rule}={count}" for rule, count in top))
    for item in report.missing[:10]:
        print(f"[!] {item}", file=sys.stderr)
    return 0


def _cmd_placemap(args: argparse.Namespace) -> int:
    return placemap.main(['--header', str(args.header)] if args.header else [])


def _cmd_exportmap(_: argparse.Namespace) -> int:
    target, report = exportmap.write()
    try:
        shown = target.relative_to(paths.repo_root())
    except ValueError:
        shown = target
    print(f"[ok] 已生成 {shown}")
    print(f"     基岩名条目 {report.names}｜状态对照 {report.state_maps}｜别名 {report.aliases}")
    print(f"     java_bedrock 补充 {report.from_java_bedrock}｜来源 {report.legacy or 'builtin'}")
    for warning in report.warnings:
        print(f"[!] {warning}", file=sys.stderr)
    return 0


def _cmd_observed(args: argparse.Namespace) -> int:
    return observed.main(["--dir", args.dir] + (["--out", args.out] if args.out else []))


def _cmd_mapgen_v2(_: argparse.Namespace) -> int:
    return mapgen_v2.main()


def _cmd_check_v2(_: argparse.Namespace) -> int:
    table = ghostmap_v2.load_table(paths.data_dir() / "ghost_map_v2.json")
    engine = ghostmap_v2.GhostMapV2(table, ghostmap_v2.load_registry(paths.bp_dir()))
    report = engine.validate()
    print(f"族 {report['families']}｜精确方块 {report['blocks']}｜全局 {report['globals']}｜换名 {report['overrides']}")
    direct = report["missingDirectGhosts"]
    print(f"blocks/换名里写死但不存在的 ghost：{len(direct)}")
    for ghost, count in sorted(direct.items())[:20]:
        print(f"  {ghost}  x{count}", file=sys.stderr)
    family = report["missingFamilyTemplates"]
    print(f"族兜底模板缺口（走 needsGhost）：{len(family)}")
    for ghost in sorted(family)[:20]:
        print(f"  {ghost}")
    print(f"状态键与目标 ghost 声明不符：{len(report['badStates'])}")
    for line in report["badStates"][:20]:
        print(f"  {line}", file=sys.stderr)
    if direct or report["badStates"]:
        return 1
    print("[ok] 表自洽（其余缺口见 resources/data/source/ghost_map_v2.missing.json）")
    return 0


def _cmd_coverage_v2(args: argparse.Namespace) -> int:
    argv = []
    if args.json:
        argv += ["--json", args.json]
    if args.top:
        argv += ["--top", str(args.top)]
    return coverage_v2.main(argv)


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="lit_tools", description="LitematicaBE 离线工具链")
    sub = parser.add_subparsers(dest="command", required=True)

    sub.add_parser("version", help="校验 Version.h / lip.toml / CHANGELOG 版本一致").set_defaults(
        func=_cmd_version
    )
    sub.add_parser("addon", help="校验 BP/RP 的版本、identifier 与贴图引用").set_defaults(
        func=_cmd_addon
    )
    sub.add_parser("mapping", help="从 BP 生成 resources/data/generated/ghost_blocks.json").set_defaults(
        func=_cmd_mapping
    )
    sub.add_parser("mapgen", help="把 source/ghost_index.json 转成运行期 ghost_map.json 并校验").set_defaults(
        func=_cmd_mapgen
    )
    sub.add_parser("fixture", help="生成 tests/fixtures 下的最小 .litematic 解析测例").set_defaults(
        func=_cmd_fixture
    )
    p_place = sub.add_parser("placemap", help="生成放置用的方块名数据（bedrock_names / java_bedrock）")
    p_place.add_argument("--header", default=None, help="VanillaBlockTypeIds.h 路径")
    p_place.set_defaults(func=_cmd_placemap)
    sub.add_parser("occlusion", help="生成表面剔除用的遮挡白名单 resources/data/occlusion.json").set_defaults(
        func=_cmd_occlusion
    )
    sub.add_parser(
        "exportmap", help="生成导出 .litematic 用的基岩→Java 反查表 resources/data/export_map.json"
    ).set_defaults(func=_cmd_exportmap)
    p_observed = sub.add_parser("observed", help="把一批 .mcstructure 的调色板固化成回归观测集")
    p_observed.add_argument("--dir", required=True, help="样本目录（递归）或单个 .mcstructure")
    p_observed.add_argument("--out", default=None, help="输出路径")
    p_observed.set_defaults(func=_cmd_observed)
    sub.add_parser(
        "mapgen-v2", help="生成 resources/data/ghost_map_v2.json（仅 .mcstructure，诚实映射 + needsGhost）"
    ).set_defaults(func=_cmd_mapgen_v2)
    sub.add_parser("check-v2", help="加载期静态校验 ghost_map_v2.json 的自洽性").set_defaults(
        func=_cmd_check_v2
    )
    p_cov2 = sub.add_parser("coverage-v2", help="用观测集算 v2 表的三档命中率")
    p_cov2.add_argument("--json", default=None, help="把完整报告写到该路径")
    p_cov2.add_argument("--top", type=int, default=30, help="Generic/缺口榜单条数")
    p_cov2.set_defaults(func=_cmd_coverage_v2)
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
