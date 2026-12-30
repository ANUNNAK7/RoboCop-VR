"""Export an allowlisted GitHub working tree, without installed games or test output."""
from pathlib import Path
import re
import sys
import zipfile

root = Path(__file__).resolve().parents[1]
version = re.search(r"\$name = 'RCVR-Native-([\d.]+)'", (root / "tools/build_native.ps1").read_text(encoding="utf-8-sig"))[1]
dest = Path(sys.argv[1]).resolve()
dest.mkdir(parents=True, exist_ok=True)
items = {}


def include(src, name=None):
    p = root / src
    if not p.is_file() or p.is_symlink() or not p.resolve().is_relative_to(root):
        raise ValueError(f"Unknown input: {src}")
    path = name or p.relative_to(root).as_posix()
    b = p.read_bytes()
    if len(b) > 2**21 or b'\x00' in b or b.startswith((b'MZ', b'PK\x03\x04')):
        raise ValueError(f"Binary file: {path}")
    text = b.decode('utf-8-sig')
    if re.search(r'(?i)[a-z]:[\\/](?:users|[^\x00-\x7f]+)[\\/]|7656119\d{10}|github_pat_[a-z0-9_]{20,}|ghp_[A-Za-z0-9]{30,}|-----BEGIN [A-Z ]*PRIVATE KEY-----|\.cache[\\/]codex', text):
        raise ValueError(f"Check private content: {path}")
    if path in items:
        raise ValueError(f"Duplicate: {path}")
    items[path] = b


for f in sorted((root / "native").rglob("*")):
    if f.is_file() and (f.suffix.lower() in {".cs", ".cpp", ".h", ".hpp", ".lua", ".inl", ".hlsl", ".py"} or f.name in {"LICENSE", "GUIDE.txt"}):
        include(f)
for f in ("tools/build_native.ps1", "tools/Install-RCVRStereo.ps1", "tools/check_stereo_pair.py",
          "docs/INSTALL.en.md", "docs/INSTALL.ru.md", "docs/CONTROLS.en.md", "docs/CONTROLS.ru.md",
          "packaging/guides.py", "packaging/export_source.py", "packaging/Setup.wxs",
          "packaging/Setup.en.wxl", "packaging/Setup.ru.wxl",
          "packaging/build-release.ps1", "packaging/test-package.ps1", "packaging/AdapterTest.cs"):
    include(f)
for f in sorted((root / "packaging/licenses").glob("*.txt")):
    include(f)
scripts = (root / "tools/build_native.ps1").read_text(encoding="utf-8-sig")
line = next(v for v in scripts.splitlines() if "foreach ($file in 'grasp.lua'" in v)
for f in re.findall(r"'(\w+\.lua)'", line) + ["tracking.lua"]:
    include("src/rcvr/" + f)
for name in ("README.md", "BUILD.md", "THIRD_PARTY.md", "RELEASE.md", "LICENSE", ".gitignore", ".gitattributes"):
    public = root / "packaging/public" / name
    include(public if public.exists() else name, name)
output = dest / f"RCVR-Native-{version}-source.zip"
with zipfile.ZipFile(output, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for path, data in sorted(items.items()):
        info = zipfile.ZipInfo(path, date_time=(2026, 1, 1, 0, 0, 0))
        info.compress_type = zipfile.ZIP_DEFLATED
        info.external_attr = 0o100644 << 16
        info.create_system = 3
        z.writestr(info, data)
print(f"Source: {len(items)} files, {output.name}")
