"""生成已渲染 ImageServer 的独立静态样本；正常构建、SDK 和回归不依赖 Pillow。"""
from pathlib import Path

from PIL import Image


def main():
    target = Path(__file__).with_name("jpeg")
    # 所有档位编码同一幅原图：两块不同的广域色加一个高频细节区。不能把质量值当作颜色或 alpha。
    chart = Image.new("RGB", (64, 32))
    for y in range(chart.height):
        for x in range(chart.width):
            color = (184, 56, 45) if x < 32 else (44, 161, 93)
            if 29 <= x <= 34:
                color = (230, 220, 35) if (x + y) % 2 else (35, 45, 175)
            chart.putpixel((x, y), color)
    for quality in (0, 75, 100):
        chart.save(target / f"arcgis-quality-{quality}.jpg", format="JPEG", quality=quality, subsampling=0, optimize=False)


if __name__ == "__main__":
    main()
