"""Write a public desktop kit from explicit inputs, never from a game directory."""
import argparse
import json
from pathlib import Path
import subprocess
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def add_licenses(archive, prefix):
    for name in ('LICENSE', 'NOTICE', 'THIRD_PARTY_NOTICES.md'):
        archive.write(ROOT / name, prefix + name)
    for path in sorted((ROOT / 'licenses').glob('*.txt')):
        archive.write(path, prefix + 'licenses/' + path.name)
    sysroot = subprocess.check_output(['rustc', '--print', 'sysroot'], text=True).strip()
    archive.write(Path(sysroot) / 'share/doc/rust/COPYRIGHT-library.html', prefix + 'Rust.html')
    meta = json.loads(subprocess.check_output(
        ['cargo', 'metadata', '--locked', '--format-version=1', '--manifest-path', str(HERE / 'Cargo.toml')]))
    for crate in meta['packages']:
        if crate['source'] is None or crate['name'] == 'iced-x86':
            continue
        folder = Path(crate['manifest_path']).parent
        notices = [p for p in sorted(folder.iterdir()) if p.is_file() and
                   p.name.upper().startswith(('LICENSE', 'NOTICE', 'COPYING'))]
        if not notices:
            raise ValueError(f"No notice for {crate['name']}")
        for path in notices:
            archive.write(path, prefix + f"crates/{crate['name']}-{crate['version']}/{path.name}")


def package(platform, binary):
    dest = ROOT / 'build' / f'OpenSA2-Builder-{platform}.zip'
    folder = 'OpenSA2/'
    with zipfile.ZipFile(dest, 'w', compression=zipfile.ZIP_DEFLATED, strict_timestamps=False) as archive:
        archive.mkdir(folder + 'Game/')
        archive.write(HERE / 'README.txt', folder + 'README.txt')
        if platform == 'Mac':
            archive.write(HERE / 'Build.command', folder + 'Build IPA.command')
            archive.write(binary, folder + 'Tools/Build')
        else:
            archive.write(binary, folder + 'Build IPA.exe')
        add_licenses(archive, folder + 'Licenses/')
    print(dest.name, dest.stat().st_size)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('platform', choices=['Mac', 'Windows'])
    parser.add_argument('binary', type=Path)
    args = parser.parse_args()
    package(args.platform, args.binary)
