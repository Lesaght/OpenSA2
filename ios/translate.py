"""Decode the supplied PE at build time, including possible embedded branch targets."""
import hashlib, struct, sys
from pathlib import Path
from iced_x86 import Decoder, Mnemonic, Register, RegisterExt, OpKind, MemorySizeExt

exe, out = Path(sys.argv[1]), Path(sys.argv[2])
out.mkdir(exist_ok=True, parents=True)
names={v:k for k,v in vars(Mnemonic).items() if isinstance(v,int)}
(out/'opcodes.h').write_text('enum Operation {\n'+''.join(f'OP_{k}={v},\n' for v,k in names.items())+'};\n')
if sys.argv[1] == '--header-only':
    sys.exit(0)
image=exe.read_bytes()
if hashlib.sha256(image).hexdigest() != '543d50b4180d0a1119d102f174a2fb66394d284d565a55b2741f0bb01bce993a':
    sys.exit('Unsupported sonic2app.exe. See the required SHA-256 in README-iOS.md.')
text=image[0x400:0x46fa00].ljust(0x470000,b'\0')+image[0x46fa00:0x471800]
d=Decoder(32,text)
pack=struct.Struct('<H10BII').pack
def operand(i,n):
    if n>=i.op_count: return 0
    k=i.op_kind(n)
    if k==OpKind.REGISTER: return i.op_register(n)
    if k==OpKind.MEMORY: return 254
    return 255
def idx(r): return r-Register.EAX if Register.EAX<=r<=Register.EDI else 8
with (out/'game.ops.tmp').open('wb') as f:
    for j in range(len(text)):
        d.position=j
        d.ip=0x401000+j
        i=d.decode()
        a,b,c=operand(i,0),operand(i,1),operand(i,2)
        imm=0
        for n in range(i.op_count):
            k=i.op_kind(n)
            if OpKind.IMMEDIATE8<=k<=OpKind.IMMEDIATE32TO64: imm=i.immediate(n)&0xffffffff
            elif OpKind.NEAR_BRANCH16<=k<=OpKind.NEAR_BRANCH64: imm=i.near_branch_target
        size=MemorySizeExt.size(i.memory_size)&255
        mode=(i.has_rep_prefix + i.has_repne_prefix*2 + (i.segment_prefix==Register.FS)*4)
        width=(RegisterExt.size(a) if a<254 else size) & 255
        if not width: width=4
        f.write(pack(i.mnemonic,i.len,a,b,c,idx(i.memory_base),idx(i.memory_index),
                    i.memory_index_scale,mode,size,width,i.memory_displacement&0xffffffff,imm))
(out/'game.ops.tmp').replace(out/'game.ops')
