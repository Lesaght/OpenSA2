//! Build a personal IPA next to the launcher. No network or external tools.
mod decode;

use sha2::{Digest, Sha256};
use std::fs::{self, File};
use std::io::{self, BufWriter, Cursor, IsTerminal, Read, Write};
use std::path::{Path, PathBuf};
use zip::{write::SimpleFileOptions, ZipArchive, ZipWriter};

const RUNTIME: &[u8] = include_bytes!("../../../build/OpenSA2-iOS-runtime.ipa");
const FILES: &str = include_str!("../../../private/generated/ios-resources.tsv");
const GAME: &str = "Payload/OpenSA2.app/Game/";
const EXE_HASH: &str = "543d50b4180d0a1119d102f174a2fb66394d284d565a55b2741f0bb01bce993a";
const OPS_HASH: &str = "fd177b0205ee2da71b52bca78a99454f2073d40013bdae6d967e8aa0a9940dec";
type Result<T> = std::result::Result<T, Box<dyn std::error::Error>>;

fn data_dir(base: &Path) -> Result<PathBuf> {
    let game = base.join("Game");
    for root in [&game, base] {
        if root.join("sonic2app.exe").is_file() && root.join("resource").is_dir() {
            return Ok(root.to_path_buf());
        }
    }
    Err("Скопируйте sonic2app.exe и папку resource в Game, затем повторите запуск.".into())
}

fn check_file(root: &Path, name: &str, size: u64) -> Result<()> {
    let path = root.join(name);
    let meta = fs::symlink_metadata(&path).map_err(|_| format!("Нет файла {name}"))?;
    if !meta.is_file() || meta.len() != size {
        return Err(format!("Проверьте размер и версию файла {name}").into());
    }
    Ok(())
}

fn read_verified(root: &Path, name: &str, hash: &str) -> Result<Vec<u8>> {
    let data = fs::read(root.join(name)).map_err(|e| format!("Не удалось прочитать {name} — {e}"))?;
    if format!("{:x}", Sha256::digest(&data)) != hash {
        return Err(format!("Версия файла {name} не поддерживается. Нужна оригинальная совместимая копия для ПК.").into());
    }
    Ok(data)
}

fn pack(base: &Path) -> Result<PathBuf> {
    let dest = base.join("OpenSA2-personal.ipa");
    if dest.exists() {
        return Err("OpenSA2-personal.ipa уже существует. Переместите его перед повторной сборкой.".into());
    }
    let root = data_dir(base)?;
    println!("1/3  Проверка файлов");
    let source = fs::canonicalize(root)?;
    check_file(&source, "sonic2app.exe", 21308416)?;
    let image = read_verified(&source, "sonic2app.exe", EXE_HASH)?;
    let mut files = Vec::new();
    let mut total = 0u64;
    for line in FILES.lines() {
        let mut fields = line.splitn(3, '\t');
        let hash = fields.next().unwrap();
        let size: u64 = fields.next().unwrap().parse()?;
        let name = fields.next().unwrap();
        check_file(&source, name, size)?;
        if !fs::canonicalize(source.join(name))?.starts_with(&source) {
            return Err(format!("Файл за пределами папки игры — {name}").into());
        }
        total += size;
        files.push((name, hash));
    }

    println!("2/3  Подготовка игры для iPhone");
    let mut ops = Vec::with_capacity(93_214_720);
    decode::decode(&image, &mut ops)?;
    if format!("{:x}", Sha256::digest(&ops)) != OPS_HASH {
        return Err("Ошибка проверки декодера.".into());
    }

    let tmp = base.join(format!("OpenSA2-{}.part", std::process::id()));
    let file = File::create_new(&tmp)?;
    let result = (|| -> Result<()> {
        let mut zip = ZipWriter::new(BufWriter::new(file));
        let mut runtime = ZipArchive::new(Cursor::new(RUNTIME))?;
        for i in 0..runtime.len() {
            zip.raw_copy_file(runtime.by_index(i)?)?;
        }
        let options = SimpleFileOptions::default()
            .compression_method(zip::CompressionMethod::Deflated)
            .compression_level(Some(1))
            .unix_permissions(0o644);
        zip.start_file(format!("{GAME}sonic2app.exe"), options)?;
        zip.write_all(&image)?;
        zip.start_file(format!("{GAME}game.ops"), options)?;
        zip.write_all(&ops)?;
        drop(ops);
        drop(image);
        let mut done = 0u64;
        let mut milestone = 0;
        let mut buffer = vec![0u8; 256 * 1024];
        for (name, hash) in files {
            // Movie files can exceed 800 MB. Hash and compress in one bounded pass.
            let mut input = File::open(source.join(name))?;
            let mut digest = Sha256::new();
            zip.start_file(format!("{GAME}{name}"), options)?;
            loop {
                let n = input.read(&mut buffer)?;
                if n == 0 { break; }
                digest.update(&buffer[..n]);
                zip.write_all(&buffer[..n])?;
                done += n as u64;
                let percent = done * 100 / total;
                if percent >= milestone {
                    println!("3/3  Создание IPA   {percent}%");
                    milestone = percent + 5;
                }
            }
            if format!("{:x}", digest.finalize()) != hash {
                return Err(format!("Не совпадает контрольная сумма файла {name}. Проверьте копию игры.").into());
            }
        }
        let mut writer = zip.finish()?;
        writer.flush()?;
        writer.get_ref().sync_all()?;
        drop(writer);
        // The temporary file and output live on the same volume, including exFAT.
        if dest.exists() {
            return Err("Другой запуск уже создал OpenSA2-personal.ipa.".into());
        }
        fs::rename(&tmp, &dest)?;
        Ok(())
    })();
    if result.is_err() {
        let _ = fs::remove_file(&tmp);
    }
    result?;
    Ok(dest)
}

fn main() -> std::process::ExitCode {
    println!("OpenSA2  /  iOS\n");
    let result = std::env::current_exe()
        .map_err(Into::into)
        .and_then(|path| {
            let folder = path.parent().unwrap();
            let base = if cfg!(target_os = "macos") && folder.ends_with("Tools") {
                folder.parent().unwrap()
            } else {
                folder
            };
            pack(base)
        });
    let code = match result {
        Ok(path) => {
            println!("\nГотово!\n{}\n\nПодпишите IPA и установите его на iPhone. Не распространяйте личный архив.", path.display());
            std::process::ExitCode::SUCCESS
        }
        Err(error) => {
            eprintln!("\nОшибка. {error}");
            std::process::ExitCode::FAILURE
        }
    };
    if io::stdin().is_terminal() {
        println!("\nНажмите Enter, чтобы закрыть окно.");
        let _ = io::stdin().read_line(&mut String::new());
    }
    code
}


#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn embedded_runtime_is_clean() {
        let zip = ZipArchive::new(Cursor::new(RUNTIME)).unwrap();
        assert!(zip.file_names().any(|name| name == "Payload/OpenSA2.app/OpenSA2"));
        assert!(zip.file_names().all(|name| !name.starts_with(GAME) ||
            matches!(&name[GAME.len()..], "Keyboard.cfg" | "UserConfig.cfg")));
        assert!(!zip.file_names().any(|name| name.contains("mobileprovision")));
        assert_eq!(FILES.lines().count(), 4187);
        assert!(FILES.lines().all(|line| !line.to_lowercase().contains("/savedata/")));
    }

    #[test]
    fn folder_layout_and_existing_output() {
        let base = std::env::temp_dir().join(format!("opensa2-test-{}", std::process::id()));
        fs::create_dir(&base).unwrap();
        assert!(data_dir(&base).is_err());
        for path in [base.clone(), base.join("Game")] {
            fs::create_dir_all(path.join("resource")).unwrap();
            fs::write(path.join("sonic2app.exe"), b"stub").unwrap();
            assert_eq!(data_dir(&base).unwrap(), path);
            assert!(check_file(&path, "sonic2app.exe", 4).is_ok());
            assert!(check_file(&path, "sonic2app.exe", 12).is_err());
            assert!(read_verified(&path, "sonic2app.exe", EXE_HASH).is_err());
        }
        let dest = base.join("OpenSA2-personal.ipa");
        fs::write(&dest, b"preserve").unwrap();
        assert!(pack(&base).is_err());
        assert_eq!(fs::read(dest).unwrap(), b"preserve");
        fs::remove_dir_all(base).unwrap();
    }
}
