"""Build the gateway with the STM32F10x SPL from the board's Dome1-B example."""

import argparse
from pathlib import Path
import shutil
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--demo", required=True, type=Path, help="Path to the Dome1-B example")
    parser.add_argument("--armcc-bin", type=Path, default=Path("C:/Keil_v5/ARM/ARMCC/bin"))
    parser.add_argument("--node-count", type=int, choices=range(1, 14), default=13)
    parser.add_argument("--inter-node-gap-ms", type=int, default=20)
    parser.add_argument("--prepare-only", action="store_true",
                        help="Stage the board libraries for the MDK project without compiling")
    args = parser.parse_args()
    if not 0 <= args.inter_node_gap_ms <= 60000:
        parser.error("--inter-node-gap-ms must be between 0 and 60000")

    root = Path(__file__).resolve().parent
    build = root / "build"
    build.mkdir(exist_ok=True)
    # Stage only the needed SPL files. Older tools can have trouble with the
    # non-ASCII path of the original board kit.
    libraries = args.demo.resolve() / "Libraries"
    cmsis = [Path("CMSIS") / name for name in (
        "core_cm3.h", "stm32f10x.h", "system_stm32f10x.h", "system_stm32f10x.c",
        "startup/startup_stm32f10x_md.s",
    )]
    spl_modules = ("gpio", "iwdg", "rcc", "usart")
    spl = [
        Path("STM32F10x_StdPeriph_Driver") / subdir / f"stm32f10x_{module}.{suffix}"
        for subdir, suffix in (("inc", "h"), ("src", "c"))
        for module in spl_modules
    ]
    for relative in cmsis + spl:
        source = libraries / relative
        if not source.is_file():
            parser.error(f"Board example file not found: {source}")
        dest = build / "sdk" / relative
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, dest)

    if args.prepare_only:
        print(f"MDK libraries ready in {build / 'sdk'}")
        return

    tool_dir = args.armcc_bin.resolve()
    for name in ("armcc", "armasm", "armlink", "fromelf"):
        if not (tool_dir / f"{name}.exe").is_file():
            parser.error(f"Arm Compiler 5 tool not found in {tool_dir}: {name}.exe")

    def run(tool, *flags):
        subprocess.run([str(tool_dir / f"{tool}.exe"), *map(str, flags)],
                       cwd=build, check=True)

    objects = ["startup_stm32f10x_md.o"]
    run("armasm", "--cpu=Cortex-M3", "-g", "-o", objects[0], Path("sdk") / cmsis[-1])
    sources = [root / "src" / name for name in ("main.c", "gateway.c", "e22_config.c")]
    sources += [Path("sdk") / path for path in cmsis + spl if path.suffix == ".c"]
    for source in sources:
        obj = f"{source.stem}.o"
        run("armcc", "--cpu=Cortex-M3", "--c99", "--split_sections", "-O2", "-g",
            "-DSTM32F10X_MD", "-DUSE_STDPERIPH_DRIVER", f"-I{root / 'src'}",
            f"-DGATEWAY_NODE_COUNT={args.node_count}",
            f"-DGATEWAY_INTER_NODE_GAP_MS={args.inter_node_gap_ms}",
            "-Isdk/CMSIS", "-Isdk/STM32F10x_StdPeriph_Driver/inc",
            "-c", "-o", obj, source)
        objects.append(obj)
    run("armlink", "--cpu=Cortex-M3", "--scatter", root / "stm32f103c8.sct",
        "--entry=Reset_Handler", "--map", "--list=gateway.map", "-o", "gateway.axf", *objects)
    run("fromelf", "--i32combined", "--output=gateway.hex", "gateway.axf")
    print(f"{build / 'gateway.hex'} ({args.node_count} nodes, {args.inter_node_gap_ms} ms gap)")


if __name__ == "__main__":
    main()
