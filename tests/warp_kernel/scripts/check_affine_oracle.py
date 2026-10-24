"""独立Fraction扫描带积分，不复用产品半平面裁剪或Boost；逐份比较完整精确分数。"""
import argparse
from fractions import Fraction
import json
from pathlib import Path
import random
import struct
import subprocess


def point(mapping, target):
    return (mapping[0] + mapping[1] * target[0] + mapping[2] * target[1], mapping[3] + mapping[4] * target[0] + mapping[5] * target[1])


def cell_area(polygon, column, row):
    left, right, top, bottom = map(Fraction, (column, column + 1, row, row + 1))
    breaks = {left, right}
    lines = []
    for first, second in zip(polygon, polygon[1:] + polygon[:1]):
        if left < first[0] < right:
            breaks.add(first[0])
        if first[0] == second[0]:
            continue
        slope = (second[1] - first[1]) / (second[0] - first[0])
        intercept = first[1] - slope * first[0]
        minimum, maximum = sorted((first[0], second[0]))
        lines.append((minimum, maximum, slope, intercept))
        if slope:
            for boundary in (top, bottom):
                crossing = (boundary - intercept) / slope
                if left < crossing < right and minimum <= crossing <= maximum:
                    breaks.add(crossing)
    ordered = sorted(breaks)
    result = Fraction(0)
    for start, end in zip(ordered, ordered[1:]):
        middle = (start + end) / 2
        active = [(slope, intercept) for minimum, maximum, slope, intercept in lines if minimum < middle < maximum]
        if len(active) != 2:
            assert not active
            continue
        lower, upper = sorted(active, key=lambda line: line[0] * middle + line[1])
        height_at_middle = min(bottom, upper[0] * middle + upper[1]) - max(top, lower[0] * middle + lower[1])
        if height_at_middle <= 0:
            continue
        def height(position):
            return max(Fraction(0), min(bottom, upper[0] * position + upper[1]) - max(top, lower[0] * position + lower[1]))
        result += (height(start) + height(end)) * (end - start) / 2
    return result


def expected(case):
    mapping, region, width, height = case
    mapping = list(map(Fraction.from_float, mapping))
    left, top, right, bottom = map(Fraction.from_float, region)
    polygon = [point(mapping, target) for target in [(left, top), (right, top), (right, bottom), (left, bottom)]]
    denominator = abs(mapping[1] * mapping[5] - mapping[2] * mapping[4]) * (right - left) * (bottom - top)
    return {(column, row): area / denominator for row in range(height) for column in range(width) if (area := cell_area(polygon, column, row)) > 0}


def cases():
    result = [([1., 1., 1., 2., -1., 1.], [0., 0., 1., 1.], 4, 4), ([-1., 2., 0., 0., 0., 1.], [0., 0., 1., 1.], 1, 1), ([0., 3., 0., 0., 1., 1.], [0., 0., 1., 1.], 1, 1), ([1. - 2. ** -40, 1., 0., 0., 0., 1.], [0., 0., 1., 1.], 1, 1)]
    randomizer = random.Random(0x4D574152)
    while len(result) < 128:
        mapping = [randomizer.randint(-8, 20) / 4. for _ in range(6)]
        if mapping[1] * mapping[5] == mapping[2] * mapping[4]:
            continue
        left, top = (randomizer.randint(-4, 4) / 4. for _ in range(2))
        region = [left, top, left + randomizer.randint(1, 6) / 4., top + randomizer.randint(1, 6) / 4.]
        result.append((mapping, region, 6, 6))
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--executable", type=Path, required=True)
    options = parser.parse_args()
    corpus = cases()
    protocol = [str(len(corpus))]
    for mapping, region, width, height in corpus:
        bits = [str(struct.unpack("<Q", struct.pack("<d", value))[0]) for value in mapping + region]
        protocol.append(" ".join(bits + [str(width), str(height)]))
    run = subprocess.run([str(options.executable)], input="\n".join(protocol) + "\n", capture_output=True, text=True, timeout=40)
    assert run.returncode == 0, (run.returncode, run.stdout[-1000:], run.stderr)
    output = iter(run.stdout.splitlines())
    numWeights = 0
    for index, case in enumerate(corpus):
        observed_index, count = map(int, next(output).split())
        assert observed_index == index
        actual = {}
        for _ in range(count):
            column, row, numerator, denominator = map(int, next(output).split())
            assert (column, row) not in actual and numerator > 0 and denominator > 0
            actual[column, row] = Fraction(numerator, denominator)
        reference = expected(case)
        assert actual == reference, (index, case, actual, reference)
        assert sum(actual.values()) <= 1
        numWeights += count
    assert next(output, None) is None
    # 独立真值自检，不让空/全1/重归一的错误结果成为比较器的正向控制。
    assert expected(corpus[1]) == {(0, 0): Fraction(1, 2)}
    assert expected(corpus[2]) == {(0, 0): Fraction(5, 18)}
    assert expected(corpus[3]) == {(0, 0): Fraction(1, 2 ** 40)}
    print(json.dumps({"cases": len(corpus), "exactWeights": numWeights, "oracle": "independent rational vertical-strip integration", "equal": True}))


if __name__ == "__main__":
    main()
