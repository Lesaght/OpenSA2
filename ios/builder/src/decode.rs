//! Desktop equivalent of ios/translate.py for the supported image.
//! Never produces executable memory. The interpreter reads fixed 20-byte records.
use iced_x86::{Decoder, DecoderOptions, Instruction, OpKind, Register};
use std::io::{self, Write};

fn reg_index(reg: Register) -> u8 {
    if (Register::EAX..=Register::EDI).contains(&reg) {
        reg as u8 - Register::EAX as u8
    } else {
        8
    }
}

fn record(i: &Instruction) -> [u8; 20] {
    let mut bytes = [0; 20];
    bytes[..2].copy_from_slice(&(i.mnemonic() as u16).to_le_bytes());
    bytes[2] = i.len() as u8;
    let mut imm = 0u32;
    for n in 0..i.op_count() {
        let kind = i.op_kind(n);
        if n < 3 {
            bytes[3 + n as usize] = match kind {
                OpKind::Register => i.op_register(n) as u8,
                OpKind::Memory => 254,
                _ => 255,
            };
        }
        if (OpKind::Immediate8..=OpKind::Immediate32to64).contains(&kind) {
            imm = i.immediate(n) as u32;
        } else if (OpKind::NearBranch16..=OpKind::NearBranch64).contains(&kind) {
            imm = i.near_branch_target() as u32;
        }
    }
    bytes[6] = reg_index(i.memory_base());
    bytes[7] = reg_index(i.memory_index());
    bytes[8] = i.memory_index_scale() as u8;
    bytes[9] = i.has_rep_prefix() as u8
        | ((i.has_repne_prefix() as u8) << 1)
        | (((i.segment_prefix() == Register::FS) as u8) << 2);
    bytes[10] = i.memory_size().size() as u8;
    let width = if bytes[3] < 254 { i.op0_register().size() as u8 } else { bytes[10] };
    bytes[11] = if width == 0 { 4 } else { width };
    bytes[12..16].copy_from_slice(&i.memory_displacement32().to_le_bytes());
    bytes[16..].copy_from_slice(&imm.to_le_bytes());
    bytes
}

pub fn decode(image: &[u8], mut out: impl Write) -> io::Result<()> {
    if image.len() < 0x471800 {
        return Err(io::ErrorKind::UnexpectedEof.into());
    }
    let mut text = image[0x400..0x46fa00].to_vec();
    text.resize(0x470000, 0);
    text.extend_from_slice(&image[0x46fa00..0x471800]);
    let mut decoder = Decoder::new(32, &text, DecoderOptions::NONE);
    for pos in 0..text.len() {
        // Indirect branches may enter at any byte, even inside another instruction.
        decoder.set_position(pos).map_err(|_| io::ErrorKind::InvalidData)?;
        decoder.set_ip(0x401000 + pos as u64);
        out.write_all(&record(&decoder.decode()))?;
    }
    out.flush()
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn rejects_truncated_images() {
        assert!(decode(&[0; 32], io::sink()).is_err());
    }

    #[test]
    fn relative_call_and_memory_operand() {
        let mut d = Decoder::with_ip(32, &[0xe8, 3, 0, 0, 0, 0x8b, 0x44, 0x8b, 0x10], 0x401000, 0);
        let call = record(&d.decode());
        assert_eq!(&call[16..], &0x401008u32.to_le_bytes());
        let mov = record(&d.decode());
        assert_eq!(&mov[3..9], &[Register::EAX as u8, 254, 0, 3, 1, 4]);
        assert_eq!(mov[11], 4);
    }
}
