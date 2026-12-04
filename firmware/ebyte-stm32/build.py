#!/usr/bin/env python3
"""Cross-build the RAM-only Ebyte image using CMSIS headers from Ebyte's LR2021 demo."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--demo", type=Path, required=True, help="E80_DEMO(2021).zip")
    parser.add_argument("--toolchain", type=Path, help="directory containing arm-none-eabi-gcc")
    parser.add_argument("--out", type=Path, default=HERE / "build")
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)

    env = os.environ.copy()
    if args.toolchain:
        env["PATH"] = str(args.toolchain.resolve()) + os.pathsep + env["PATH"]
    gcc = shutil.which("arm-none-eabi-gcc", path=env["PATH"])
    if not gcc:
        parser.error("arm-none-eabi-gcc was not found. Set --toolchain to its bin directory.")

    def run(program, *options):
        subprocess.run([program, *map(str, options)], env=env, check=True)

    headers = out / "cmsis"
    headers.mkdir(exist_ok=True)
    with ZipFile(args.demo) as demo:
        core = "E80_DEMO/E80/Drivers/CMSIS/Core/Include/"
        device = "E80_DEMO/E80/Drivers/CMSIS/Device/ST/STM32F1xx/Include/"
        for prefix in (core, device):
            for name in demo.namelist():
                if name.startswith(prefix) and name.endswith(".h"):
                    (headers / Path(name).name).write_bytes(demo.read(name))

    elf = out / "ebyte-bench.elf"
    sources = [HERE / "main.c", *(ROOT / "src" / name for name in (
        "lr2021_iq.c", "lr2021_iq_dev.c", "lr2021_bridge.c"
    ))]
    run(gcc, "-mcpu=cortex-m3", "-mthumb", "-std=c11", "-Os", "-g3",
        "-ffunction-sections", "-fdata-sections", "-fno-unwind-tables",
        "-fno-asynchronous-unwind-tables", "-Wall", "-Wextra", "-Werror",
        "-isystem", headers, "-I", ROOT / "include", "-nostartfiles",
        "-T", HERE / "ram.ld", "-Wl,--gc-sections", "-Wl,--print-memory-usage",
        *sources, "-o", elf)
    run(Path(gcc).with_name("arm-none-eabi-objcopy" + Path(gcc).suffix),
        "-O", "binary", elf, out / "ebyte-bench.bin")
    run(Path(gcc).with_name("arm-none-eabi-size" + Path(gcc).suffix), elf)


if __name__ == "__main__":
    main()
