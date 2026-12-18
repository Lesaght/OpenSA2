"""Verify every member and the complete read-only resource tree in the local IPA."""
import hashlib
from pathlib import Path
import sys
import zipfile

app = Path(sys.argv[1])
root = Path('../OpenSA2-input/resource')
prefix = 'Payload/OpenSA2.app/'


def tree(folder):
    return {p.relative_to(folder): p.stat().st_size for p in folder.rglob('*') if p.is_file()}


def digest(file):
    h = hashlib.sha256()
    for chunk in iter(lambda: file.read(1 << 20), b''):
        h.update(chunk)
    return h.digest()


expected = tree(root)
if not expected or tree(app/'Game/resource') != expected:
    sys.exit('Bundle resource tree differs from input')
with zipfile.ZipFile(sys.argv[2]) as archive:
    entries = {prefix+p.as_posix(): size for p, size in tree(app).items()}
    zipped = [z for z in archive.infolist() if not z.is_dir()]
    if len(entries) != len(zipped) or {z.filename: z.file_size for z in zipped} != entries:
        sys.exit('IPA contents differ from app')
    for member in zipped:
        path = member.filename[len(prefix):]
        with archive.open(member) as archived, (app/path).open('rb') as bundled:
            value = digest(archived)  # Reading to EOF checks the CRC too.
            if value != digest(bundled):
                sys.exit('IPA mismatch in '+path)
        if path.startswith('Game/resource/'):
            with (root/path[len('Game/resource/'):]).open('rb') as supplied:
                if value != digest(supplied):
                    sys.exit('Original resource differs in '+path)
print(f'Verified {len(expected)} resources and {len(entries)} packaged files')
