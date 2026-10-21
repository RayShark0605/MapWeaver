"""Generate disposable private TLS fixtures with an explicitly supplied OpenSSL."""

import hashlib
import os
from pathlib import Path
import subprocess


def generate_tls(directory: Path, openssl: Path):
    version = subprocess.check_output([str(openssl), "version"], text=True)
    if not version.startswith("OpenSSL 3.5.9 "):
        raise RuntimeError("The fixture requires the explicitly prepared OpenSSL 3.5.9")
    directory.mkdir(parents=True, exist_ok=False)
    environment = os.environ.copy()
    configuration = directory / "openssl.cnf"
    configuration.write_text("[req]\ndistinguished_name=dn\n[dn]\n", encoding="ascii")
    environment["OPENSSL_CONF"] = str(configuration)

    def run(*arguments):
        result = subprocess.run([str(openssl), *map(str, arguments)], cwd=directory, env=environment, capture_output=True, timeout=30)
        if result.returncode:
            (directory / "generator-error.log").write_bytes(result.stdout + result.stderr)
            raise RuntimeError("Fixed OpenSSL fixture generation failed; local diagnostic retained")

    for name in ("root", "wrong-root", "intermediate"):
        run("req", "-new", "-newkey", "rsa:2048", "-nodes", "-keyout", f"{name}.key", "-out", f"{name}.csr", "-subj", f"/CN=MapWeaver fixture {name}", "-config", configuration)
    for name in ("root", "wrong-root"):
        extensions = directory / f"{name}.ext"
        extensions.write_text("basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n", encoding="ascii")
        run("x509", "-req", "-in", f"{name}.csr", "-signkey", f"{name}.key", "-out", f"{name}.pem", "-days", "5", "-extfile", extensions)
    intermediate_extensions = directory / "intermediate.ext"
    intermediate_extensions.write_text("basicConstraints=critical,CA:TRUE,pathlen:0\nkeyUsage=critical,keyCertSign,cRLSign\n", encoding="ascii")
    run("x509", "-req", "-in", "intermediate.csr", "-CA", "root.pem", "-CAkey", "root.key", "-set_serial", "2", "-out", "intermediate.pem", "-days", "4", "-extfile", intermediate_extensions)
    for name, hostname in (("valid", "localhost"), ("wrong-host", "wrong.example.invalid"), ("expired", "localhost")):
        run("req", "-new", "-newkey", "rsa:2048", "-nodes", "-keyout", f"{name}.key", "-out", f"{name}.csr", "-subj", f"/CN={hostname}", "-config", configuration)
        extensions = directory / f"{name}.ext"
        extensions.write_text(f"basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature,keyEncipherment\nextendedKeyUsage=serverAuth\nsubjectAltName=DNS:{hostname}\n", encoding="ascii")
        if name == "expired":
            (directory / "index.txt").write_text("", encoding="ascii")
            (directory / "serial.txt").write_text("1000\n", encoding="ascii")
            ca_configuration = directory / "ca.cnf"
            ca_configuration.write_text("[ca]\ndefault_ca=issuer\n[issuer]\ndatabase=index.txt\nserial=serial.txt\nnew_certs_dir=.\ncertificate=intermediate.pem\nprivate_key=intermediate.key\ndefault_md=sha256\npolicy=policy\n[policy]\ncommonName=supplied\n", encoding="ascii")
            run("ca", "-batch", "-notext", "-config", ca_configuration, "-in", f"{name}.csr", "-out", f"{name}.pem", "-startdate", "20200101000000Z", "-enddate", "20200102000000Z", "-extfile", extensions)
        else:
            run("x509", "-req", "-in", f"{name}.csr", "-CA", "intermediate.pem", "-CAkey", "intermediate.key", "-set_serial", "10" if name == "valid" else "11", "-out", f"{name}.pem", "-days", "3", "-extfile", extensions)
        (directory / f"{name}-chain.pem").write_bytes((directory / f"{name}.pem").read_bytes() + (directory / "intermediate.pem").read_bytes())
    resources = {}
    for name, root_name in (("trusted", "root"), ("wrong", "wrong-root")):
        resource_directory = directory / name
        resource_directory.mkdir()
        content = (directory / f"{root_name}.pem").read_bytes()
        (resource_directory / "ca.pem").write_bytes(content)
        (resource_directory / "network-resources.txt").write_text(f"mapweaver-network-resources-v1\nCA_BYTES={len(content)}\nCA_SHA256={hashlib.sha256(content).hexdigest()}\n", encoding="ascii", newline="\n")
        resources[name] = str(resource_directory)
    return resources
