"""Check the fixed preview's byte identity and attribute-free coordinate schema."""

import argparse
import hashlib
import json
import math

from pathlib import Path


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--resource-directory", type=Path, required=True)
    arguments = parser.parse_args()
    descriptor = json.loads((arguments.resource_directory / "source.json").read_text(encoding="utf-8"))
    data = (arguments.resource_directory / "land.json").read_bytes()
    actual_hash = hashlib.sha256(data).hexdigest()
    assert actual_hash == descriptor["derivedSha256"], f"Fixed preview byte identity differs: {actual_hash}"
    geometry = json.loads(data.decode("utf-8"))
    assert set(geometry) == {"schemaVersion", "rings"} and geometry["schemaVersion"] == 1
    rings = geometry["rings"]
    assert len(rings) == descriptor["numRings"] and sum(map(len, rings)) == descriptor["numPoints"]
    assert all(len(point) == 2 and all(isinstance(value, (int, float)) and math.isfinite(value) for value in point)
               and -180 <= point[0] <= 180 and -90 <= point[1] <= 90 for ring in rings for point in ring)
    print("Fixed preview byte identity and coordinate-only schema match")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
