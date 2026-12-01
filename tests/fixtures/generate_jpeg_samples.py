"""只在更新夹具时用 Pillow 生成自制 JPEG；正式构建和回归运行不依赖 Pillow。"""

from pathlib import Path
from PIL import Image


def main():
    target = Path(__file__).parent / "jpeg"
    target.mkdir(exist_ok=True)
    colors = [(24, 38, 59), (170, 50, 42), (53, 177, 85), (194, 177, 60)]
    for index, color in enumerate(colors):
        image = Image.new("RGB", (256, 256), color)
        image.save(target / f"tile-{index}.jpg", quality=94, subsampling=0, progressive=index % 2 == 1)
    chart = Image.new("RGB", (32, 16))
    for row in range(16):
        for col in range(32):
            chart.putpixel((col, row), colors[(col // 16) + (row // 8) * 2])
    chart.save(target / "chart-progressive.jpg", quality=96, subsampling=0, progressive=True)
    Image.new("L", (4, 3), 119).save(target / "gray.jpg", quality=97)
    chart.convert("CMYK").save(target / "unsupported-cmyk.jpg", quality=94)
    orientation = Image.Exif()
    orientation[274] = 6
    chart.save(target / "orientation-only.jpg", quality=92, exif=orientation)
    direct_rgb = Image.new("RGB", (32, 16), (255, 0, 0))
    direct_rgb.paste((96, 96, 96), (16, 0, 32, 16))
    direct_rgb.save(target / "icc-rgb-source.jpg", quality=92, subsampling=0, keep_rgb=True)


if __name__ == "__main__":
    main()
