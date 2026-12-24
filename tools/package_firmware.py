"""Package a firmware build; requires only Python's standard library.

    python tools/package_firmware.py              ESP32-P4 bridge (firmware/esp32p4)
    python tools/package_firmware.py tbeam1w2     T-Beam 1W2 bridge (firmware/esp32s3-tbeam1w2)
    python tools/package_firmware.py w16          Meshnology W16 bridge (same folder, build-w16)

For the last two, run `idf.py merge-bin` first: the zip then carries the single
image that a browser flasher writes at 0x0."""
import hashlib
import os
import sys
from pathlib import Path
import zipfile

root = Path(__file__).resolve().parents[1]
target = sys.argv[1] if len(sys.argv) > 1 else "esp32p4"
if target == "esp32p4":
    fw = root / "firmware/esp32p4"
    build = fw / "build"
    files = {"lr2021_capture.bin": build / "lr2021_capture.bin"}
    out = build / "lr2021-sdr-esp32p4.zip"
elif target in ("tbeam1w2", "w16"):
    fw = root / "firmware/esp32s3-tbeam1w2"
    build = fw / ("build" if target == "tbeam1w2" else "build-w16")
    files = {f"lr2021-sdr-{target}-full.bin": build / "merged-binary.bin",
             f"lr2021-sdr-{target}.bin": build / "lr2021-sdr-tbeam1w2.bin"}
    out = build / f"lr2021-sdr-{target}.zip"
else:
    sys.exit("usage: package_firmware.py [esp32p4|tbeam1w2|w16]")
files.update({
    "bootloader.bin": build / "bootloader/bootloader.bin",
    "partition-table.bin": build / "partition_table/partition-table.bin",
    "README.md": fw / "README.md",
    "LICENSE": root / "LICENSE",
})
contents = {name: path.read_bytes() for name, path in files.items()}
idf = Path(os.environ["IDF_PATH"])
licenses = {
    "ESP-IDF.txt": "LICENSE",
    "FreeRTOS.txt": "components/freertos/FreeRTOS-Kernel/LICENSE.md",
    "newlib.txt": "components/newlib/COPYING.NEWLIB",
    "picolibc.txt": "components/newlib/COPYING.picolibc",
    "micro-ecc.txt": "components/bootloader/subproject/components/micro-ecc/micro-ecc/LICENSE.txt",
}
for name, path in licenses.items():
    contents["licenses/" + name] = (idf / path).read_bytes()
sums = "".join(f"{hashlib.sha256(data).hexdigest()}  {name}\n"
               for name, data in contents.items() if name.endswith(".bin"))
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
    for name, data in contents.items():
        archive.writestr(name, data)
    archive.writestr("SHA256SUMS", sums)
print(out)
