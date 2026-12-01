"""从锁定 GDAL 解包源码提取第三方版权及许可注释原文，只写到调用者明确给定的通知目录。"""
import argparse
import hashlib
import re
from collections import defaultdict
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--original-gdal", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    original = args.original_gdal.resolve(strict=True)
    if hashlib.sha256((original / "frmts/gtiff/libtiff/tif_open.c").read_bytes()).hexdigest() != "d536531e0323cc007982e8ec10d4cae03b984f19523d1b3e66dd60a7f33ce959":
        raise ValueError("Expected the original TIFF copy from locked GDAL 3.13.3")
    comments = defaultdict(list)
    for location, nested in (("frmts/gtiff", False), ("frmts/gtiff/libtiff", True),
                             ("frmts/gtiff/libgeotiff", True), ("frmts/jpeg/libjpeg", True), ("frmts/zlib", True)):
        folder = original / location
        for file in sorted(folder.rglob("*") if nested else folder.glob("*")):
            if not file.is_file() or file.suffix.lower() not in (".c", ".h", ".cpp", ".inc"):
                continue
            raw = file.read_bytes()
            try:
                content = raw.decode("utf-8")
            except UnicodeDecodeError:
                content = raw.decode("latin-1")
            content = content.replace("\r\n", "\n")
            for block in re.finditer(r"/\*.*?\*/", content, flags=re.S):
                text = block.group()
                if re.search(r"\bcopyright\b|SPDX-License-Identifier|permission is (?:hereby )?granted|this software is provided ['\"]as[- ]is", text, re.I):
                    comments[text].append(file.relative_to(original).as_posix())
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    lines = ["GDAL 3.13.3 — notices from the GeoTIFF driver and bundled codec sources",
             "Original notices follow with source provenance. The presence of a module's notice is not a claim that its optional codec was enabled.", ""]
    for text, files in sorted(comments.items(), key=lambda pair: (sorted(pair[1])[0], pair[0])):
        lines.extend(["Sources: " + ", ".join(sorted(set(files))), text, ""])
    (output / "GDAL-GTiff-bundled-notices.txt").write_bytes(("\n".join(lines) + "\n").encode("utf-8"))
    (output / "GDAL-IJG-6b-README.txt").write_bytes((original / "frmts/jpeg/libjpeg/README").read_bytes())
    print(f"Prepared {len(comments)} distinct upstream notice blocks, and the IJG 6b README")


if __name__ == "__main__":
    main()
