"""有界验证驱动；真实不满足/未证返回2，工具或回执损坏返回3，不吸收严格失败。"""

import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import xml.etree.ElementTree as ET

from check_isolation import ROOT, capture, fingerprint


def names(prefix, values):
    return {prefix + "." + value for value in values.split()}


REQUIRED_TESTS = {
    "characterization": names("validation_lock", "BehavioralPreparationBoundary")
    | names("validation_boundary", "Cpp14BoundaryClosesStaticDependencies")
    | names("validation_geometry", "NonSquareAxesAndExactCallback RestrictedProjHasNoImplicitResources InvalidBuffersFailBeforeBackendWrites")
    | names("validation_sampling", "CenterGridHalfOpenAndUnequalArea LinearPremultipliedColorAndIndependentCoverage ZeroContributionAndGdalMaskAreDifferentModes ObservedAreaAndEdgeDifferences IdentityPreservesFloatBitsAndInitializesPadding")
    | names("validation_memory", "MemoryOptionIsNotLedgerLimit LeaseOwnershipSurvivesRetainedOutput CrossDomainReallocationKeepsOwner FaultsDoNotFabricateRecoverableSuccess")
    | names("validation_lifecycle", "StopWaitsForActualCleanup DeadlineAndCancelStayDistinct TwoDomainsDoNotCancelOrUnchargeEachOther ExistingCoreRemainsUsableInBothOrders"),
    "contract": names("validation_sampling", "RotatedAverageMustUseTargetArea NonlinearAverageMustUseTargetArea InvalidCenterCannotBorrowValidNeighbors OutsideBilinearNeighborMustNotClamp HalfOutsideAreaMustKeepFullDenominator")
    | names("validation_memory", "AllNativePathsMustBeMetered") | names("validation_lifecycle", "AllStopWindowsMustBeCovered"),
    "fault": names("validation_fault", "NativeAllocationFaults"),
    "report": names("validation_report", "FaultClassification AggregationIdentityAndIsolation"),
}
SAMPLE_EXPECTATIONS = {
    "RotatedAverageMustUseTargetArea": {"red": 0.5},
    "NonlinearAverageMustUseTargetArea": {"red": 1.0 - 1.0 / math.sqrt(2.0)},
    "InvalidCenterCannotBorrowValidNeighbors": {"alpha": 0.0, "coverage": 0.0},
    "OutsideBilinearNeighborMustNotClamp": {"alpha": 0.75},
    "HalfOutsideAreaMustKeepFullDenominator": {"red": 0.5, "alpha": 0.5},
}


def parse_junit(text, expected, label, exit_code):
    try:
        suite = ET.fromstring(text)
    except ET.ParseError as error:
        raise ValueError("CorruptJunit") from error
    cases = {}
    for case in suite.findall("testcase"):
        name = case.get("name")
        labels = [item.get("value") for item in case.findall("./properties/property") if item.get("name") == "cmake_labels"]
        failure = case.find("failure")
        if name in cases or labels != [label] or case.find("skipped") is not None or case.get("status") not in ("run", "fail"):
            raise ValueError("DuplicateSkippedOrUnlabeledTest")
        outcome = "Failed" if failure is not None else "Passed"
        if (case.get("status") == "fail") != (outcome == "Failed") or (failure is not None and failure.get("message") != "Failed"):
            raise ValueError("UnexpectedNativeTestTermination")
        cases[name] = {"outcome": outcome, "output": case.findtext("system-out", "")}
    if suite.tag != "testsuite" or set(cases) != set(expected) or int(suite.get("tests", "-1")) != len(expected):
        raise ValueError("MissingOrUnexpectedNativeCases")
    block = {"exitCode": exit_code, "tests": cases}
    validate_block(block, set(expected))
    return block


def validate_block(block, expected):
    if not isinstance(block, dict) or type(block.get("exitCode")) is not int or block["exitCode"] not in (0, 8) or not isinstance(block.get("tests"), dict) or set(block["tests"]) != expected:
        raise ValueError("MissingExitOrCases")
    if any(not isinstance(row, dict) or row.get("outcome") not in ("Passed", "Failed") or not isinstance(row.get("output"), str) for row in block["tests"].values()):
        raise ValueError("UnknownOrSkippedCase")
    if (block["exitCode"] == 0) != all(row["outcome"] == "Passed" for row in block["tests"].values()):
        raise ValueError("ExitAndCasesContradict")


def tagged_json(output, tag):
    lines = [line[len(tag):] for line in output.splitlines() if line.startswith(tag)]
    if len(lines) != 1:
        raise ValueError("MissingOrDuplicateObservation")
    value = json.loads(lines[0])
    if not isinstance(value, dict):
        raise ValueError("ObservationMustBeObject")
    return value


def verify_variant(expected, recorded, library, root):
    if expected not in ("Baseline", "Adapted") or expected != recorded or Path(library).resolve() != (root / "deps" / expected.lower() / "Release/lib/gdal.lib").resolve():
        raise ValueError("VariantIdentityMixed")


def evaluate(evidence):
    if evidence.get("variant") not in ("Baseline", "Adapted") or evidence.get("identityVerified") is not True:
        raise ValueError("IdentityNotVerified")
    labels = evidence.get("labels", {})
    if set(labels) != set(REQUIRED_TESTS):
        raise ValueError("MissingLabelResults")
    for label, required in REQUIRED_TESTS.items():
        validate_block(labels[label], required)
    if labels["characterization"]["exitCode"] != 0 or labels["report"]["exitCode"] != 0:
        raise ValueError("ValidationFrameworkFailed")
    strict = labels["contract"]["tests"]
    for name, expected in SAMPLE_EXPECTATIONS.items():
        row = strict["validation_sampling." + name]
        actual = tagged_json(row["output"], "WARP_VALUE ")
        if any(type(actual.get(key)) not in (int, float) or not math.isfinite(actual[key]) for key in expected):
            raise ValueError("MissingOrNonfiniteActualSample")
        matches = all(abs(actual[key] - value) <= 1e-6 for key, value in expected.items())
        if matches != (row["outcome"] == "Passed"):
            raise ValueError("NumericResultAndNativeExitContradict")
    allocation_row = strict["validation_memory.AllNativePathsMustBeMetered"]
    stop_row = strict["validation_lifecycle.AllStopWindowsMustBeCovered"]
    allocation = tagged_json(allocation_row["output"], "WARP_COVERAGE ").get("allocationComplete")
    stop = tagged_json(stop_row["output"], "WARP_COVERAGE ").get("stopComplete")
    for value, row in ((allocation, allocation_row), (stop, stop_row)):
        if type(value) is not int or value not in (0, 1) or bool(value) != (row["outcome"] == "Passed"):
            raise ValueError("CoverageAndExitContradict")
    fault = json.loads(labels["fault"]["tests"]["validation_fault.NativeAllocationFaults"]["output"])
    records = fault.get("records", [])
    if not isinstance(records, list) or len(records) != 3 or any(not isinstance(row, dict) for row in records) or [row.get("ordinal") for row in records] != [1, 2, 8]:
        raise ValueError("MissingFaultOrdinals")
    allowed_faults = {"Returned-ResourceExhausted", "Completed-after-injection-with-checked-pixels", "Fatal-native-exit", "Unproven-timeout", "Unproven-no-native-hook", "Unproven-no-recoverable-evidence"}
    if any(row.get("classification") not in allowed_faults or type(row.get("timedOut")) is not bool or (not row["timedOut"] and type(row.get("returnCode")) is not int) for row in records):
        raise ValueError("CorruptFaultClassification")
    if any((row["classification"] == "Fatal-native-exit") != (not row["timedOut"] and row["returnCode"] != 0) for row in records):
        raise ValueError("FatalExitPromoted")
    if any(row["timedOut"] != (row["classification"] == "Unproven-timeout") for row in records):
        raise ValueError("TimeoutPromoted")
    fault_unknown = any(row["classification"].startswith("Unproven") for row in records)
    fault_fatal = any(row["classification"] == "Fatal-native-exit" for row in records)
    if (labels["fault"]["exitCode"] == 0) != (not fault_unknown and not fault_fatal):
        raise ValueError("FaultAggregateContradictsNativeRecords")
    groups = {f"V{number:02}": {"state": "Satisfied", "scope": "Fixed validation cases only"} for number in range(1, 9)}
    for group, case_names in (("V03", ("InvalidCenterCannotBorrowValidNeighbors", "OutsideBilinearNeighborMustNotClamp")), ("V04", ("RotatedAverageMustUseTargetArea", "NonlinearAverageMustUseTargetArea", "HalfOutsideAreaMustKeepFullDenominator"))):
        if any(strict["validation_sampling." + name]["outcome"] == "Failed" for name in case_names):
            groups[group] = {"state": "Unsatisfied", "scope": "Observed numerical mismatch against independent target truth"}
    groups["V05"] = {"state": "Unsatisfied" if fault_fatal else ("Unproven" if not allocation or fault_unknown else "Satisfied"), "scope": "VSI payload subset; full STL/PROJ/init/metadata allocation coverage not inferred", "allocationComplete": allocation, "faultFatal": fault_fatal}
    groups["V06"] = {"state": "Satisfied" if stop else "Unproven", "scope": "Three gates and join; deadline reason injection is not wall-clock integration", "stopComplete": stop}
    groups["V07"] = {"state": "Unproven", "scope": "Cancel/output/Core coexistence observed; real-operation budget ownership and uncharging not directly observed"}
    if evidence.get("productVerified") is not True:
        groups["V08"] = {"state": "Unproven", "scope": "Fresh product verification receipt not supplied"}
    satisfied = all(row["state"] == "Satisfied" for row in groups.values())
    return {"schemaVersion": 1, "variant": evidence["variant"], "groups": groups, "verdict": "Go" if satisfied else "No-Go", "exitCode": 0 if satisfied else 2}


def hash_file(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def read_cache(build):
    values = {}
    for line in (build / "CMakeCache.txt").read_text(encoding="utf-8").splitlines():
        match = re.match(r"([^#/:][^:]*):[^=]+=(.*)", line)
        if match:
            values[match[1]] = match[2]
    return values


def command(command_line, attempt, identity, timeout=180):
    (attempt / (identity + "-command.json")).write_text(json.dumps(command_line, indent=2) + "\n", encoding="utf-8")
    try:
        result = subprocess.run(command_line, cwd=ROOT, capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired as error:
        (attempt / (identity + "-stdout.txt")).write_bytes(error.stdout or b"")
        (attempt / (identity + "-stderr.txt")).write_bytes(error.stderr or b"")
        raise ValueError("DriverCommandTimeout: " + identity) from error
    (attempt / (identity + "-stdout.txt")).write_bytes(result.stdout)
    (attempt / (identity + "-stderr.txt")).write_bytes(result.stderr)
    return result


def verify_sources(root, variant):
    lock = json.loads((ROOT / "tests/warp_validation/dependencies/sources.lock.json").read_text(encoding="utf-8"))["artifacts"][0]
    archive = root / "cache/gdal-3.13.3.tar.xz"
    if lock["bytes"] != 9982976 or lock["sha256"] != "a3348c2102dd91962290007d7c293b467bb1b0cd89f086f24bb97b9b653a9804" or archive.stat().st_size != lock["bytes"] or hash_file(archive) != lock["sha256"]:
        raise ValueError("PublishedSourceIdentityMismatch")
    expected = {}
    with tarfile.open(archive, "r:xz") as package:
        for member in package:
            if member.isfile():
                if not member.name.startswith("gdal-3.13.3/"):
                    raise ValueError("UnexpectedArchiveRoot")
                with package.extractfile(member) as stream:
                    expected[member.name[len("gdal-3.13.3/"):]] = hashlib.file_digest(stream, "sha256").hexdigest()
    accepted = Path((root / "evidence" / variant.lower() / "accepted-attempt.txt").read_text(encoding="utf-8").strip()).resolve()
    if not accepted.is_relative_to(root / "evidence" / variant.lower()):
        raise ValueError("PreparationReceiptEscapesRoot")
    original_pointer = accepted / "original-root.txt"
    if not original_pointer.is_file() and variant == "Baseline":
        original_pointer = root / "evidence/baseline/original-root.txt"
    original = Path(original_pointer.read_text(encoding="utf-8").strip()).resolve()
    trees = [(root / "sources/baseline/gdal-3.13.3", expected), (original, expected)]
    backend_build = root / "deps/build/baseline-mem-Release"
    patch = ROOT / "tests/warp_validation/dependencies/Instrumentation.patch"
    if variant == "Adapted":
        if hash_file(patch) != "1c4250ae46c711d149be30060c63f45a07fccbf34e4c2c85e4c3b2fe72f695c8":
            raise ValueError("SecondPatchRoundNotAccepted")
        derived = Path((accepted / "derived-root.txt").read_text(encoding="utf-8").strip()).resolve()
        derived_expected = dict(expected)
        derived_expected["port/cpl_vsisimple.cpp"] = "c290106cf137a09e43392964ce9c5186087cb22051432e74269468d6fbcbdf4f"
        trees.append((derived, derived_expected))
        backend_build = root / "deps/build" / (derived.name.replace("derived-", "adapted-", 1) + "-Release")
    manifests = []
    for source, expected_files in trees:
        source = source.resolve()
        if not source.is_relative_to(root / "sources"):
            raise ValueError("SourceTreeEscapesValidationRoot")
        actual = {path.relative_to(source).as_posix(): fingerprint(path) for path in sorted(source.rglob("*")) if path.is_file()}
        if actual != expected_files:
            raise ValueError("OriginalOrDerivedSourceChanged")
        manifests.append({"path": str(source), "files": actual})
    cache = read_cache(backend_build)
    if any(cache.get(key) != "OFF" for key in ("BUILD_SHARED_LIBS", "BUILD_APPS", "BUILD_TESTING", "ENABLE_GNM", "ENABLE_PAM", "GDAL_ENABLE_ALGORITHMS")) or cache.get("CMAKE_MSVC_RUNTIME_LIBRARY") != "MultiThreadedDLL":
        raise ValueError("PreparedBackendProfileChanged")
    enabled = sorted(key for key, value in cache.items() if re.match(r"^(GDAL|OGR)_ENABLE_DRIVER_", key) and value == "ON")
    if enabled != ["GDAL_ENABLE_DRIVER_MEM"] or Path(cache.get("CMAKE_HOME_DIRECTORY", "")).resolve() != trees[-1][0].resolve():
        # Baseline的最后一棵是不可变原解压，实际构建源是另一份逐字节相同的Baseline副本。
        if variant != "Baseline" or enabled != ["GDAL_ENABLE_DRIVER_MEM"] or Path(cache.get("CMAKE_HOME_DIRECTORY", "")).resolve() != trees[0][0].resolve():
            raise ValueError("PreparedBackendSourceOrDriverChanged")
    license_path = root / "deps" / variant.lower() / "Release/share/licenses/GDAL/LICENSE.TXT"
    if hash_file(license_path) != expected["LICENSE.TXT"]:
        raise ValueError("InstalledLicenseChanged")
    return {"archiveSha256": lock["sha256"], "trees": manifests, "patchSha256": hash_file(patch), "backendCache": {"path": str(backend_build / "CMakeCache.txt"), "sha256": hash_file(backend_build / "CMakeCache.txt"), "enabledDrivers": enabled}, "installedLicenseSha256": hash_file(license_path)}


def verify_product_receipt(path, root, snapshot):
    path, root = Path(path).resolve(), Path(root).resolve()
    if not path.is_relative_to(root / "evidence"):
        raise ValueError("ProductReceiptEscapesRoot")
    record = json.loads(path.read_text(encoding="utf-8-sig"))
    required = {"win-core-build", "win-core-tests", "win-gui-build", "win-gui-tests", "product-no-tests-configure", "product-no-tests-build"}
    if not isinstance(record, dict) or record.get("schemaVersion") != 1 or record.get("products") != snapshot["products"] or not isinstance(record.get("steps"), list):
        raise ValueError("ProductRawEvidenceMissing")
    steps = record["steps"]
    if len(steps) != len(required) or any(not isinstance(step, dict) or type(step.get("exit")) is not int or step["exit"] != 0 for step in steps) or {step.get("step") for step in steps} != required:
        raise ValueError("ProductExitMissingOrFailed")
    files = {}
    for preset, count in (("win-core", 175), ("win-gui", 232)):
        for action in ("build", "tests"):
            log = path.parent / f"task-6-{preset}-{action}.log"
            text = log.read_text(encoding="utf-8-sig")
            if not text.strip():
                raise ValueError("EmptyProductLog")
            if action == "tests":
                summaries = re.findall(r"(\d+)% tests passed, (\d+) tests failed out of (\d+)", text)
                if not summaries or summaries[-1] != ("100", "0", str(count)):
                    raise ValueError("ProductTestSummaryMismatch")
            files[log.relative_to(root).as_posix()] = hash_file(log)
    for action in ("configure", "build"):
        log = path.parent / f"task-6-product-no-tests-{action}.log"
        if not log.read_text(encoding="utf-8-sig").strip():
            raise ValueError("EmptyNoTestsProductLog")
        files[log.relative_to(root).as_posix()] = hash_file(log)
    build = (root / record.get("buildDirectory", "invalid")).resolve()
    trace = (root / record.get("trace", "invalid")).resolve()
    if not build.is_relative_to(root) or not build.name.startswith("product-no-tests") or not trace.is_relative_to(root):
        raise ValueError("ProductArtifactEscapesRoot")
    cache = read_cache(build)
    if Path(cache.get("CMAKE_HOME_DIRECTORY", "")).resolve() != ROOT or any(cache.get(key) != value for key, value in (("MAPWEAVER_BUILD_GUI", "ON"), ("MAPWEAVER_BUILD_TESTS", "OFF"), ("MAPWEAVER_BUILD_EXAMPLES", "OFF"))):
        raise ValueError("NoTestsConfigurationMismatch")
    find_calls = 0
    for line in trace.read_text(encoding="utf-8").splitlines():
        call = json.loads(line)
        if call.get("cmd") in ("find_package", "find_dependency", "find_program"):
            find_calls += 1
            if any(re.match(r"(?i)^(?:Qt[0-9]*Test|Catch2|Python|Perl)", value) for value in call.get("args", [])):
                raise ValueError("TestDependencyFoundInProductConfiguration")
        if "/tests/warp_validation/" in call.get("file", "").replace("\\", "/"):
            raise ValueError("ValidationProjectEnteredProductConfiguration")
    ninja = (build / "build.ninja").read_text(encoding="utf-8").replace("\\", "/").replace("$:", ":").lower()
    if not find_calls or str(ROOT / "tests").replace("\\", "/").lower() + "/" in ninja or re.search(r"warp_validation_|gdal\.lib|qt6test|catch2", ninja):
        raise ValueError("ValidationOrTestTargetsEnteredProductBuild")
    executable = build / "bin/MapWeaver.exe"
    if not executable.is_file():
        raise ValueError("NoTestsProductExecutableMissing")
    for artifact in (trace, build / "CMakeCache.txt", build / "build.ninja", executable, path):
        files[artifact.relative_to(root).as_posix()] = hash_file(artifact)
    return {"verified": True, "counts": {"win-core": 175, "win-gui": 232}, "findCalls": find_calls, "files": files}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--product-evidence", type=Path)
    options = parser.parse_args()
    root = (ROOT / ".local/warp-validation").resolve()
    build, evidence_root = options.build.resolve(), options.evidence.resolve()
    if not build.is_relative_to(root / "build") or not evidence_root.is_relative_to(root / "evidence"):
        raise ValueError("DriverPathsOutsideValidationTree")
    cache = read_cache(build)
    if Path(cache.get("CMAKE_HOME_DIRECTORY", "")).resolve() != ROOT / "tests/warp_validation" or cache.get("CMAKE_BUILD_TYPE") != "Release":
        raise ValueError("WrongConfiguredProject")
    variant = cache.get("MAPWEAVER_VALIDATION_VARIANT")
    evidence_root.mkdir(parents=True, exist_ok=True)
    attempt = Path(tempfile.mkdtemp(prefix="run-", dir=evidence_root))
    try:
        source_identity = verify_sources(root, variant)
        initial_snapshot = root / "evidence/initial-inputs.json"
        original_snapshot = json.loads(initial_snapshot.read_text(encoding="utf-8"))
        prefixes = [Path(item["prefix"]) for item in original_snapshot["prefixes"]]
        if capture(prefixes) != original_snapshot:
            raise ValueError("ProductInputsChanged")
        validation_sources = {path.relative_to(ROOT).as_posix(): fingerprint(path) for path in sorted((ROOT / "tests/warp_validation").rglob("*")) if path.is_file() and "__pycache__" not in path.parts}
        built = command(["cmake", "--build", str(build), "--clean-first", "--parallel", "2"], attempt, "build", 600)
        if built.returncode != 0:
            raise ValueError("ValidationBuildFailed")
        tools_identity = {"python": sys.version, "pythonExecutable": sys.executable, "pythonSha256": hash_file(sys.executable), "compiler": cache["CMAKE_CXX_COMPILER"], "compilerSha256": hash_file(cache["CMAKE_CXX_COMPILER"])}
        for tool in ("cmake", "ctest"):
            executable_path = shutil.which(tool)
            if executable_path is None:
                raise ValueError("RequiredToolMissing: " + tool)
            version = command([executable_path, "--version"], attempt, tool + "-version")
            if version.returncode != 0:
                raise ValueError("CannotReadToolIdentity")
            tools_identity[tool] = {"path": executable_path, "sha256": hash_file(executable_path), "version": version.stdout.decode("utf-8", errors="replace").splitlines()[0]}
        identity = json.loads((build / "validation-identity.json").read_text(encoding="utf-8"))
        verify_variant(variant, identity.get("variant"), identity.get("gdalLibrary", ""), root)
        if identity.get("gdalVersion") != "3.13.3" or identity.get("consumerStandard") != 14 or identity.get("bridgeStandard") != 17:
            raise ValueError("VersionOrLanguageBoundaryChanged")
        compile_commands = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
        commands = {Path(item["file"]).name: item["command"] for item in compile_commands}
        for source, standard in (("Cpp14Consumer.cpp", 14), ("WarpValidation.cpp", 17)):
            if not re.search(r"[-/]std:c\+\+" + str(standard) + r"\b", commands[source]) or not re.search(r"[-/]MD\b", commands[source]) or re.search(r"[-/]MDd\b", commands[source]):
                raise ValueError("ActualCompileFlagsMismatch")
        if str(Path(identity["gdalLibrary"]).parent.parent / "include").replace("\\", "/").lower() in commands["Cpp14Consumer.cpp"].replace("\\", "/").lower():
            raise ValueError("GdalHeadersPropagateToConsumer")
        library_hashes = {identity[key]: hash_file(identity[key]) for key in ("gdalLibrary", "coreLibrary")}
        executable = build / "warp_validation_cpp14.exe"
        executable_hash = hash_file(executable)
        executable_hashes = {str(build / ("warp_validation_" + name + ".exe")): hash_file(build / ("warp_validation_" + name + ".exe")) for name in ("cpp14", "geometry", "sampling", "memory", "lifecycle")}
        dumpbin = Path(cache["CMAKE_CXX_COMPILER"]).with_name("dumpbin.exe")
        imported = command([str(dumpbin), "/dependents", str(executable)], attempt, "consumer-imports")
        if imported.returncode != 0 or re.search(r"(?i)\b(?:gdal\w*|proj\w*|Qt[0-9]\w*)\.dll", imported.stdout.decode("utf-8", errors="replace")):
            raise ValueError("UnexpectedConsumerDllClosure")
        inventory_result = command(["ctest", "--test-dir", str(build), "--show-only=json-v1"], attempt, "inventory")
        if inventory_result.returncode != 0:
            raise ValueError("CannotReadTestInventory")
        inventory = json.loads(inventory_result.stdout)
        if {item["name"] for item in inventory["tests"]} != set.union(*REQUIRED_TESTS.values()):
            raise ValueError("TestInventoryChanged")
        for item in inventory["tests"]:
            if any(prop["name"] in ("WILL_FAIL", "PASS_REGULAR_EXPRESSION", "SKIP_RETURN_CODE", "SKIP_REGULAR_EXPRESSION", "DISABLED") and prop["value"] not in (False, 0, "", "FALSE") for prop in item.get("properties", [])):
                raise ValueError("ExpectedFailureOrSkipCannotBeEvidence")
        labels = {}
        for label, expected_cases in REQUIRED_TESTS.items():
            junit = attempt / (label + ".xml")
            result = command(["ctest", "--test-dir", str(build), "-L", "^" + label + "$", "--output-on-failure", "--no-tests=error", "--test-output-size-passed", "2097152", "--test-output-size-failed", "2097152", "--output-junit", str(junit)], attempt, label)
            labels[label] = parse_junit(junit.read_text(encoding="utf-8"), expected_cases, label, result.returncode)
        fault_receipt = json.loads(labels["fault"]["tests"]["validation_fault.NativeAllocationFaults"]["output"])
        fault_attempt = Path(fault_receipt["attemptDirectory"]).resolve()
        if not fault_attempt.is_relative_to(root / "evidence") or fault_receipt["executableSha256"] != executable_hash or json.loads((fault_attempt / "faults.json").read_text(encoding="utf-8")) != fault_receipt:
            raise ValueError("FaultReceiptIdentityMismatch")
        current_validation_sources = {path.relative_to(ROOT).as_posix(): fingerprint(path) for path in sorted((ROOT / "tests/warp_validation").rglob("*")) if path.is_file() and "__pycache__" not in path.parts}
        if source_identity != verify_sources(root, variant) or capture(prefixes) != original_snapshot or current_validation_sources != validation_sources or any(hash_file(path) != value for path, value in library_hashes.items()) or any(hash_file(path) != value for path, value in executable_hashes.items()):
            raise ValueError("InputsChangedDuringValidation")
        product_path = (options.product_evidence or root / "evidence/product-run.json").resolve()
        product_verified = None
        product = None
        if product_path.is_file():
            product = verify_product_receipt(product_path, root, original_snapshot)
            product_verified = True
        report = evaluate({"variant": variant, "labels": labels, "identityVerified": True, "productVerified": product_verified})
        git_head = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
        report.update(identity=identity, sourceIdentity=source_identity, libraryHashes=library_hashes, executableSha256=executable_hash, executableHashes=executable_hashes, validationSourceHashes=validation_sources, gitHead=git_head, compileCommands=compile_commands, labels=labels, tools=tools_identity, inputSnapshot=str(initial_snapshot), inputSnapshotSha256=hash_file(initial_snapshot), productReceipt=str(product_path) if product_verified else None, productEvidence=product)
        (attempt / "report.json").write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        (attempt / "report.md").write_text("# Bounded Warp validation\n\n" + "\n".join(f"- {name}: **{row['state']}** — {row['scope']}" for name, row in report["groups"].items()) + f"\n\nVerdict: {report['verdict']}; exit {report['exitCode']}. No product Warp acceptance.\n", encoding="utf-8")
        print(json.dumps({"report": str(attempt / "report.json"), "states": {name: row["state"] for name, row in report["groups"].items()}, "exitCode": report["exitCode"]}))
        return report["exitCode"]
    except Exception as error:
        (attempt / "driver-error.json").write_text(json.dumps({"exitCode": 3, "error": type(error).__name__ + ": " + str(error)}, indent=2), encoding="utf-8")
        raise


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as error:
        print(type(error).__name__ + ": " + str(error), file=sys.stderr)
        sys.exit(3)
