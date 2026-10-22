"""Verify the fixed WMS corpus without fetching any network resource."""

import hashlib
import json
from pathlib import Path
import re
import sys
from urllib.parse import parse_qsl, urlsplit
import xml.etree.ElementTree as ET


def main():
    root = Path(__file__).resolve().parents[1] / "fixtures" / "wms" / "real-world"
    manifest = json.loads((root / "manifest.json").read_text(encoding="utf-8"))
    expected_layers = [33, 4, 457, 16, 5, 4, 80, 14, 3, 2, 1608, 1096, 845, 227, 193, 103, 81, 18, 20, 6, 2, 2, 17, 145, 12, 12, 3, 7, 7, 11, 2, 2, 2, 2]
    expected_named = [32, 3, 456, 14, 5, 4, 76, 13, 2, 1, 1608, 1095, 844, 227, 192, 102, 80, 17, 19, 5, 1, 1, 16, 145, 11, 11, 1, 6, 6, 10, 1, 1, 1, 1]
    expected_hosts = [
        "sample-01.example.invalid", "www.ign.es", "data.geopf.fr",
        "demo.cubewerx.com", "idecan1.grafcan.es", "idecan1.grafcan.es",
        "kaart.maaamet.ee", "ovc.catastro.meh.es", "www.ign.es",
        "guangdong.tianditu.gov.cn", "gibs.earthdata.nasa.gov", "wms.geo.admin.ch",
        "wms.inspire.geoportail.lu", "wms.geonorge.no", "wms.ign.gob.ar",
        "terrabrasilis.dpi.inpe.br", "tigerweb.geo.census.gov", "maps.geogratis.gc.ca",
        "service.pdok.nl", "service.pdok.nl", "basemap.nationalmap.gov",
        "basemap.nationalmap.gov", "ows.emodnet-bathymetry.eu", "mesonet.agron.iastate.edu",
        "ows.mundialis.de", "ows.terrestris.de", "sampleserver6.arcgisonline.com",
        "iserver.supermap.io", "iserver.supermap.io", "iserver.supermap.io",
        "guangdong.tianditu.gov.cn", "guangdong.tianditu.gov.cn",
        "guangdong.tianditu.gov.cn", "guangdong.tianditu.gov.cn",
    ]
    if manifest["schemaVersion"] != 1 or manifest["networkRequired"] is not False:
        raise ValueError("Unexpected corpus contract")
    samples = manifest["samples"]
    if len(samples) != 34:
        raise ValueError("Expected exactly thirty-four samples")
    expected_files = {f"sample-{index:02d}.xml" for index in range(1, 35)}
    if {path.name for path in root.glob("*.xml")} != expected_files:
        raise ValueError("Fixture file set differs from the reviewed corpus")
    for index, sample in enumerate(samples, 1):
        if sample["id"] != f"wms-{index:02d}" or sample["file"] != f"sample-{index:02d}.xml":
            raise ValueError(f"Sample {index}: identity or path mismatch")
        raw = (root / sample["file"]).read_bytes()
        if len(raw) != sample["numBytes"] or hashlib.sha256(raw).hexdigest() != sample["sha256"]:
            raise ValueError(f"Sample {index}: byte identity mismatch")
        declaration = re.search(br"<\?xml[^>]*encoding=['\"]([^'\"]+)", raw[:150], re.I)
        declared_encoding = declaration.group(1).decode("ascii") if declaration else "utf-8"
        if declared_encoding != sample["encoding"]:
            raise ValueError(f"Sample {index}: encoding declaration mismatch")
        text = raw.decode(sample["encoding"])
        if "<!ENTITY" in text.upper() or "<!--" in text or "ContactInformation" in text:
            raise ValueError(f"Sample {index}: unreviewed entity or redacted field")
        # A public aviation-standard clause is not a network address; keep its source text.
        privacy_text = text.replace("ICAO Annex 14, Vol. I, Kapitel 5.3.1.3", "reviewed-public-standard-clause") if index == 12 else text
        if re.search(r"\b(?:\d{1,3}\.){3}\d{1,3}\b|[\w.%+-]+@[\w.-]+\.[A-Za-z]{2,}|\b[A-Za-z]:[\\/]|\\\\[\w.-]+\\", privacy_text):
            raise ValueError(f"Sample {index}: address or environment identifier")
        if re.search(r"(?i)(?:[?&;]|&amp;)(?:token|api[_-]?key|access_token|signature|password)=", text):
            raise ValueError(f"Sample {index}: secret-bearing query field")
        document = ET.fromstring(raw)
        version = "1.1.1" if index in (8, 10, 18, 24, 28, 30, 31, 32, 33, 34) else "1.3.0"
        namespace = "" if version == "1.1.1" else "{http://www.opengis.net/wms}"
        root_name = "WMT_MS_Capabilities" if version == "1.1.1" else namespace + "WMS_Capabilities"
        if document.tag != root_name or document.get("version") != version:
            raise ValueError(f"Sample {index}: protocol identity mismatch")
        layers = list(document.iter(namespace + "Layer"))
        named = sum(layer.find(namespace + "Name") is not None for layer in layers)
        if len(layers) != expected_layers[index - 1] or named != expected_named[index - 1]:
            raise ValueError(f"Sample {index}: hierarchy differs from independent counts")
        if sample["version"] != version or sample["numLayers"] != len(layers) or sample["numNamedLayers"] != named:
            raise ValueError(f"Sample {index}: manifest structure differs from fixed expectations")
        url = urlsplit(sample["capabilitiesUrl"])
        parameters = parse_qsl(url.query)
        normalized = {key.lower(): value.lower() for key, value in parameters}
        if len(parameters) != len(normalized) or set(normalized) - {"service", "request", "version"}:
            raise ValueError(f"Sample {index}: unexpected URL parameters")
        if normalized.get("service") != "wms" or normalized.get("request") != "getcapabilities":
            raise ValueError(f"Sample {index}: wrong operation")
        if url.hostname != expected_hosts[index - 1] or url.username or url.password or url.fragment:
            raise ValueError(f"Sample {index}: unexpected link authority")
        if url.scheme not in ("http", "https") or sample["urlAnonymized"] != (index == 1):
            raise ValueError(f"Sample {index}: link publication contract mismatch")
    print("PASS: 34 fixed fixtures; hashes, encodings, structure, links and redactions verified; no network")


if __name__ == "__main__":
    try:
        main()
    except (KeyError, ValueError, OSError, ET.ParseError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        raise SystemExit(1)
