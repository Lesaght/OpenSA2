"""Generate the desktop packer's asset allowlist from public metadata."""
import json
from pathlib import Path
import zipfile

root = Path(__file__).resolve().parents[2]
with zipfile.ZipFile(root / 'build/OpenSA2-iOS-runtime.ipa') as archive:
    prefix = 'Payload/OpenSA2.app/'
    required = {'Info.plist', 'PkgInfo', 'OpenSA2', 'Game/UserConfig.cfg', 'Game/Keyboard.cfg',
                'Icon60@2x.png', 'Icon60@3x.png', 'Icon76@2x.png', 'Icon83.5@2x.png'}
    names = archive.namelist()
    if len(set(names)) != len(names) or archive.testzip() is not None:
        raise SystemExit('Damaged runtime IPA or duplicate files')
    for item in archive.infolist():
        if not item.filename.startswith(prefix) or '..' in item.filename.split('/') or item.is_dir():
            raise SystemExit('Unexpected runtime layout')
        file = item.filename[len(prefix):]
        if file in required and item.file_size:
            required.remove(file)
        elif not file.startswith('Licenses/'):
            raise SystemExit('Only a clean unsigned OpenSA2 runtime may be embedded')
    if required:
        raise SystemExit(f'Missing runtime files: {sorted(required)}')
rows = json.loads((root / 'Documentation/receipts/install-hashes-v1.json').read_text())['files']
out = root / 'private/generated/ios-resources.tsv'
out.parent.mkdir(parents=True, exist_ok=True)
with out.open('w', encoding='utf-8', newline='\n') as stream:
    for row in rows:
        path = row['path']
        if path.startswith('resource/'):
            if '..' in path.split('/') or '\\' in path or '\t' in path or '\n' in path:
                raise ValueError(path)
            stream.write(f"{row['sha256']}\t{row['bytes']}\t{path}\n")
