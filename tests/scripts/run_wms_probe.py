"""串行驱动测试专用离屏产品探针；服务失败与自动化基础设施失败分开保存。"""

import argparse
from collections import Counter
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time

sys.dont_write_bytecode = True
sys.stdout.reconfigure(encoding="utf-8")
sys.stderr.reconfigure(encoding="utf-8")


def write_summary(output, services, input_hash, program_hash, finished):
    counts = dict(Counter(item["result"] for item in services))
    summary = {"schemaVersion": 1, "startedFromInputSha256": input_hash, "probeProgramSha256": program_hash, "finished": finished,
               "updatedAtUtc": datetime.now(timezone.utc).isoformat(), "counts": counts, "services": services}
    temporary = output / "summary.json.tmp"
    temporary.write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")
    temporary.replace(output / "summary.json")
    lines = ["# WMS 离屏产品路径观测", "", "每项只验证一个默认有范围图层，不代表服务全组合验收。", "", "| 序号 | 结果 | 发现状态 | 图层数 | 可选层 | 所选图层 |", "| --- | --- | --- | --- | --- | --- |"]
    for item in services:
        title = str(item.get("layerTitle", "")).replace("|", "\\|").replace("\n", " ")
        lines.append(f"| {item['index']} | {item['result']} | {item.get('discoveryStatus', {}).get('code', '')} | {item.get('numLayers', '')} | {item.get('numSelectableLayers', '')} | {title} |")
    (output / "summary.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--program", type=Path, required=True)
    parser.add_argument("--resources", type=Path, required=True)
    parser.add_argument("--qt-prefix", type=Path, required=True)
    parser.add_argument("--qt-test-prefix", type=Path, required=True)
    parser.add_argument("--urls", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--timeout", type=float, default=115)
    parser.add_argument("--pause", type=float, default=0.25)
    parser.add_argument("--proxy-mode", choices=("system", "direct"), default="system", help="Follow the desktop default, or explicitly isolate controlled fixtures")
    parser.add_argument("--canvas-crs", default="", help="Optionally change the canvas through the real selector after the first frame")
    arguments = parser.parse_args()
    if not 1 <= arguments.timeout <= 300 or not 0 <= arguments.pause <= 60:
        parser.error("timeout must be 1..300 seconds; pause must be 0..60 seconds")
    program = arguments.program.resolve(strict=True)
    resources = arguments.resources.resolve(strict=True)
    original = arguments.urls.read_bytes()
    urls = [line.strip() for line in original.decode("utf-8-sig").splitlines() if line.strip()]
    if not urls or any(not url.lower().startswith(("http://", "https://")) for url in urls):
        parser.error("the list must contain one HTTP(S) URL per nonempty line")
    output = arguments.output.resolve()
    output.mkdir(parents=True, exist_ok=False)  # 不覆盖之前的当次证据。
    environment = os.environ.copy()
    environment["PATH"] = os.pathsep.join([str(arguments.qt_prefix.resolve() / "bin"), str(arguments.qt_test_prefix.resolve() / "bin"), environment.get("PATH", "")])
    environment["QT_QPA_PLATFORM"] = "offscreen"
    environment["QT_QPA_PLATFORM_PLUGIN_PATH"] = str(arguments.qt_prefix.resolve() / "plugins/platforms")
    environment["QT_PLUGIN_PATH"] = str(arguments.qt_prefix.resolve() / "plugins")
    environment["QT_SCALE_FACTOR"] = "1"
    records = []
    digest = hashlib.sha256(original).hexdigest()
    with program.open("rb") as executable:
        program_digest = hashlib.file_digest(executable, "sha256").hexdigest()
    write_summary(output, records, digest, program_digest, False)
    for index, url in enumerate(urls, 1):
        directory = output / f"{index:03}"
        directory.mkdir()
        path = directory / "result.json"
        started = time.monotonic()
        command = [str(program), "--resources", str(resources), "--url", url, "--output", str(path), "--proxy-mode", arguments.proxy_mode]
        if arguments.canvas_crs:
            command.extend(["--canvas-crs", arguments.canvas_crs])
        record = {}
        exit_code = None
        failure = None
        with (directory / "process.log").open("wb") as log:
            try:
                process = subprocess.run(command, env=environment, stdout=log, stderr=subprocess.STDOUT, timeout=arguments.timeout,
                                         creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
                exit_code = process.returncode
            except subprocess.TimeoutExpired:
                failure = "probe_timeout"
            except OSError as error:
                failure = "probe_launch_error"
                log.write(str(error).encode("utf-8", errors="replace"))
        if path.is_file():
            try:
                record = json.loads(path.read_text(encoding="utf-8"))
                if not isinstance(record, dict):
                    record = {}
                    failure = failure or "probe_report_error"
            except (ValueError, OSError):
                failure = failure or "probe_report_error"
        if record and (record.get("platform") != "offscreen" or not record.get("nativeDialogsDisabled") or not record.get("closed") or not record.get("screenshotsSaved")):
            failure = failure or "workflow_error"
        if record.get("result") == "frame_complete" and (not record.get("frameCurrent") or not record.get("rgba8Generated") or record.get("numSucceededLayers", 0) < 1):
            failure = failure or "workflow_error"
        if failure or exit_code != 0 or not record or record.get("stage") != "finished":
            record["serviceResult"] = record.get("result")
            record["result"] = failure or "workflow_error"
        record.update(index=index, url=url, exitCode=exit_code, elapsedSeconds=round(time.monotonic() - started, 3))
        path.write_text(json.dumps(record, ensure_ascii=False, indent=2), encoding="utf-8")
        records.append(record)
        write_summary(output, records, digest, program_digest, index == len(urls))
        print(f"{index}/{len(urls)} {record['result']} {record.get('discoveryStatus', {}).get('code', '')}", flush=True)
        if index < len(urls):
            time.sleep(arguments.pause)
    print(json.dumps(dict(Counter(item["result"] for item in records)), ensure_ascii=False), flush=True)
    return 0 if all(item["result"] == "frame_complete" for item in records) else 1


if __name__ == "__main__":
    raise SystemExit(main())
