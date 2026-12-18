"""Add the user's own PC files to the unsigned iOS runtime on their computer."""
import argparse
from importlib.metadata import version
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


def pack(runtime: Path, game: Path, output: Path):
    if output.exists():
        raise SystemExit(f'Output already exists: {output}')
    exe = game / 'sonic2app.exe'
    resource = game / 'resource'
    if not (exe.is_file() and (resource / 'gd_PC').is_dir() and
            (resource / 'Shader/win32/obj.pak').is_file()):
        raise SystemExit('Select the PC game folder containing sonic2app.exe and resource/')
    if version('iced-x86') != '1.22.0':
        raise SystemExit('Install iced-x86==1.22.0 for this runtime')
    prefix = 'Payload/OpenSA2.app/'
    with zipfile.ZipFile(runtime) as source:
        if not {prefix + item for item in ('OpenSA2', 'Game/UserConfig.cfg', 'Game/Keyboard.cfg')} <= set(source.namelist()):
            raise SystemExit('Expected the OpenSA2 iOS runtime IPA')
        if any(name.startswith(prefix + 'Game/') and name not in
               (prefix + 'Game/UserConfig.cfg', prefix + 'Game/Keyboard.cfg') for name in source.namelist()):
            raise SystemExit('This IPA already contains game data')
        if output.resolve().is_relative_to(resource.resolve()):
            raise SystemExit('Choose an output path outside resource/')
        output.parent.mkdir(exist_ok=True, parents=True)
        with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
            work = Path(tmp)
            subprocess.run([sys.executable, Path(__file__).with_name('translate.py'), exe, work], check=True)
            print('Packing game files...', flush=True)
            with zipfile.ZipFile(work / 'local.ipa', 'w', zipfile.ZIP_DEFLATED, compresslevel=1) as dest:
                for item in source.infolist():
                    dest.writestr(item, source.read(item))
                dest.write(exe, prefix + 'Game/sonic2app.exe')
                dest.write(work / 'game.ops', prefix + 'Game/game.ops')
                for path in sorted(resource.rglob('*')):
                    rel = path.relative_to(game)
                    if path.is_symlink():
                        raise ValueError(f'Unexpected symlink: {rel}')
                    if path.is_file() and not any(p.startswith('.') or p.upper() == 'SAVEDATA' for p in rel.parts):
                        dest.write(path, prefix + 'Game/' + rel.as_posix())
            (work / 'local.ipa').rename(output)
    print(f'Personal IPA: {output}. Sign before installing. Do not redistribute.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('runtime', type=Path)
    parser.add_argument('game', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    pack(args.runtime, args.game, args.output)
