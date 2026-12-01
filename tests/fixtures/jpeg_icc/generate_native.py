"""重制自有 8 位与真实 12 位 JPEG。运行回归不依赖 Pillow 或 cjpeg/djpeg 工具。"""
import argparse
from pathlib import Path
import subprocess
import tempfile

from PIL import Image


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--cjpeg", type=Path, help="可选：libjpeg-turbo 的 12 位 cjpeg 实体")
    parser.add_argument("--djpeg", type=Path, help="可选：同工具链独立核验 12 位 PGM 输出")
    args = parser.parse_args()
    Image.new("L", (32, 24), 119).save(Path(__file__).with_name("native-gray.jpg"), "JPEG", quality=97)
    if args.cjpeg:
        target = Path(__file__).resolve().with_name("gray12.jpg")
        with tempfile.TemporaryDirectory() as directory:
            pgm = Path(directory) / "input.pgm"
            pgm.write_bytes(b"P5\n32 16\n4095\n" + (1956).to_bytes(2, "big") * (32 * 16))
            subprocess.run([str(args.cjpeg.resolve(strict=True)), "-precision", "12", "-grayscale", "-quality", "100", "-outfile", str(target), str(pgm)], check=True)
            if args.djpeg:
                decoded = pgm.with_name("output.pgm")
                subprocess.run([str(args.djpeg.resolve(strict=True)), "-pnm", "-outfile", str(decoded), str(target)], check=True)
                header, size, maximum, pixels = decoded.read_bytes().split(b"\n", 3)
                assert (header, size, maximum) == (b"P5", b"32 16", b"4095") and len(pixels) == 1024
                assert all(abs(int.from_bytes(pixels[n:n+2], "big") - 1956) <= 1 for n in range(0, len(pixels), 2))
