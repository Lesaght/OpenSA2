"""Package the unsigned iOS interpreter only, never a personal device build."""
from pathlib import Path
import sys
import zipfile


def package(app: Path, output: Path):
    required = {
        'Info.plist', 'PkgInfo', 'OpenSA2',
        'Game/UserConfig.cfg', 'Game/Keyboard.cfg',
        'Icon60@2x.png', 'Icon60@3x.png', 'Icon76@2x.png', 'Icon83.5@2x.png',
        'Licenses/LICENSE', 'Licenses/NOTICE', 'Licenses/THIRD_PARTY_NOTICES.md',
        'Licenses/SDL3.txt', 'Licenses/MojoShader.txt', 'Licenses/libpng.txt', 'Licenses/zstd.txt',
    }
    required.update('Licenses/upstream/' + p.name for p in Path('licenses').glob('*.txt'))
    files = set()
    for path in app.rglob('*'):
        if path.is_symlink():
            raise ValueError(f'Unexpected symlink: {path.name}')
        if path.is_file():
            files.add(path.relative_to(app).as_posix())
    if files != required:
        raise ValueError(f'Unexpected or missing bundle files: {sorted(files - required)[:8]} {sorted(required - files)[:8]}')
    binary = (app / 'OpenSA2').read_bytes()
    if b'Game data required.' not in binary or b'/Users/' in binary:
        raise ValueError('Expected a runtime-only build without local paths')
    with zipfile.ZipFile(output, 'w', compression=zipfile.ZIP_DEFLATED) as archive:
        for name in sorted(files):
            archive.write(app / name, 'Payload/OpenSA2.app/' + name)
    print(f'Unsigned runtime: {output}')


if __name__ == '__main__':
    package(Path(sys.argv[1]), Path(sys.argv[2]))
