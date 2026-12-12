"""Host-side checks for the AuxOS RAM staging utility."""
import filecmp
import hashlib
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
out = root / "out/p0"
image = out / "rescue.img"
with image.open("rb") as stream:
    digest = hashlib.file_digest(stream, "sha256").hexdigest()


def check(source, directory, success):
    result = subprocess.run([out / "host-copy", source, directory, digest])
    assert result.returncode == (0 if success else 1)


with tempfile.TemporaryDirectory(dir="/dev/shm") as directory:
    target = Path(directory) / "rescue.img"
    target.write_bytes(b"preserve")
    check(root / "scripts/p0-start.cmd", directory, False)
    assert target.read_bytes() == b"preserve"
    target.unlink()
    check(image, directory, True)
    check(image, directory, False)
    assert filecmp.cmp(image, target, shallow=False)
    target.unlink()
    check("/dev/null", directory, False)
    check(root / "scripts/p0-start.cmd", directory, False)
    assert not target.exists()
with tempfile.TemporaryDirectory(dir=out) as directory:
    check(image, directory, False)
    assert not (Path(directory) / "rescue.img").exists()
print("P0 host checks passed")
