"""Generate native C++ for profiled blocks of this specific PE, without a JIT.

Ranges are half-open PCs from the title and City Escape profiles. All other
paths and unsupported opcodes return to the checked interpreter. Generated
sources are private and are rebuilt from game.ops on the user's machine.
"""
from pathlib import Path
from collections import defaultdict
import re, struct

out = Path('private/generated')
ops = (out/'game.ops').read_bytes()
names = {int(n):name for name,n in re.findall(r'OP_(\w+)=(\d+)',(out/'opcodes.h').read_text())}
start = 0x401000
# Hooks with scheduling or presentation side effects must use the runtime path.
reserved = {0x427ee0,0x439290,0x4393e0,0x439430,0x439490,0x43945e,0x439519,0x442a87,0x439470,0x442f70,0x442fdd,0x443020}
cc = dict(A='!(f&65)',AE='!(f&1)',B='f&1',BE='f&65',E='f&64',NE='!(f&64)',
          L='less',GE='!less',LE='less||(f&64)',G='!less&&!(f&64)',
          S='f&128',NS='!(f&128)',O='f&2048',NO='!(f&2048)',P='f&4',NP='!(f&4)')
types = {1:'b',2:'uint16_t',4:'u'}
def translate(pc):
    code,length,a,d,c,base,idx,scale,mode,size,w,disp,imm = struct.unpack_from('<H10BII',ops,(pc-start)*20)
    name = names[code]
    address = f'{disp}u'
    if base<8: address+=f'+r[{base}]'
    if idx<8: address+=f'+r[{idx}]*{scale}u'
    if mode&4: address+='+cpu.state.fs_base'
    def read(n):
        if 37<=n<45: return f'r[{n-37}]'
        if n==255: return f'{imm}u'
        if n==254: return f'u(load<{types[size]}>({address},{pc}))'
        if 21<=n<29: return f'(r[{n-21}]&65535u)'
        if 1<=n<=8: return f'((r[{(n-1)&3}]>>{8 if n>4 else 0})&255u)'
        raise KeyError(n)
    def write(expr):
        if 37<=a<45:return f'r[{a-37}]={expr};'
        if a==254:return f'store<{types[size]}>({address},{types[size]}({expr}),{pc});'
        if 21<=a<29:return f'r[{a-21}]=(r[{a-21}]&0xffff0000u)|(({expr})&65535);'
        if 1<=a<=8:
            reg=f'r[{(a-1)&3}]'; shift=8 if a>4 else 0
            return f'{reg}=({reg}&~(255u<<{shift}))|((({expr})&255)<<{shift});'
        raise KeyError(a)
    def fp(n,integer=False):
        if 217<=n<=224:return f'st[{n-217}]'
        if n!=254:raise KeyError(n)
        t=({2:'int16_t',4:'int32_t',8:'int64_t'} if integer else {4:'float',8:'double'})[size]
        return f'double(load<{t}>({address},{pc}))'
    def body():
        if name in ('MOV','MOVZX'):return write(read(d))
        if name=='MOVSX':return write(f'sext({read(d)},{size if d==254 else 1 if d<21 else 2})')
        if name=='LEA':return write(address)
        if name=='PUSH':return f'u tmp={read(a)};r[4]-=4;store(r[4],tmp,{pc});'
        if name=='POP' and a!=254:return f'u tmp=load<u>(r[4],{pc});r[4]+=4;'+write('tmp')
        if name=='CALL':
            entry_targets.add(pc+length)
            if a==255:entry_targets.add(imm)
            return f'u next={read(a)};r[4]-=4;store<u>(r[4],{pc+length}u,{pc});return next;'
        if name=='IMUL' and d and w==4:
            left,right=(read(d),read(c)) if c else (read(a),read(d))
            return f'int64_t product=int64_t(int({left}))*int({right});f=(f&DF)|(int(product)==product?0:CF|OF);'+write('u(product)')
        if name=='FLDCW':
            return f'cpu.state.x87_cw=uint16_t({read(a)});fesetround(sa2_rt_round_from_cw(cpu.state.x87_cw));'
        if name=='RET':return f'u tmp=load<u>(r[4],{pc});r[4]+={4+imm};return tmp;'
        if name=='JMP':
            if a==255:
                entry_targets.add(imm)
                return f'@{imm}@'
            return f'return {read(a)};'

        if name=='LEAVE':return f'r[4]=r[5];r[5]=load<u>(r[4],{pc});r[4]+=4;'
        if name=='CDQ':return 'r[2]=u(int(r[0])>>31);'
        if name.startswith(('J','SET','CMOV')):
            cond=cc[re.sub('^(J|SET|CMOV)','',name)].replace('less','(!!(f&SF)!=!!(f&OF))')
            if name.startswith('J'):
                entry_targets.add(imm)
                return f'if({cond})@{imm}@'
            if name.startswith('SET'):return write(f'u(!!({cond}))')
            return f'if({cond})'+write(read(d))
        if name in ('CMP','ADD','SUB','SBB','ADC'):
            op=f"h.alu({read(a)},{read(d)},{w},{int(name in ('CMP','SUB','SBB'))},{'f&1' if name in ('SBB','ADC') else '0'})"
            return op+';' if name=='CMP' else write(op)
        if name in ('TEST','XOR','OR','AND'):
            op={'XOR':'^','OR':'|','AND':'&','TEST':'&'}[name]
            expr=f'h.logic({read(a)}{op}{read(d)},{w})'
            return expr+';' if name=='TEST' else write(expr)
        if name=='NEG':return write(f'h.alu(0,{read(a)},{w},1)')
        if name=='NOT':return write('~'+read(a))
        if name in ('INC','DEC'):return 'u cf=f&1;'+write(f'h.alu({read(a)},1,{w},{int(name=="DEC")})')+'f=(f&~1u)|cf;'
        if name in ('SHL','SAL','SAR','SHR'):return write(f'h.shift({read(a)},{read(d)},{w},{code})')
        if name=='FLD' or name=='FILD':return f'h.fpPush({fp(a,name=="FILD")});'
        if name in ('FLD1','FLDZ'):return f'h.fpPush({int(name=="FLD1")});'
        if name in ('FST','FSTP'):
            if a==254:
                t={4:'float',8:'double'}[size]
                expr=f'store<{t}>({address},{t}(st[0]),{pc});'
            else:expr=fp(a)+'=st[0];'
            return expr+('h.fpPop();' if name=='FSTP' else '')
        if name=='FXCH':return f'std::swap(st[0],{fp(d)});'
        if name=='FCHS':return 'st[0]=-st[0];'
        if name=='FABS':return 'st[0]=fabs(st[0]);'
        if name=='FNSTSW':return write('cpu.state.x87_sw')
        if name=='FNSTCW':return write('cpu.state.x87_cw')
        if name=='FTST':return 'h.fpCmp(st[0],0);'
        if name in ('FCOMPP','FUCOMPP'):return 'h.fpCmp(st[0],st[1]);h.fpPop();h.fpPop();'
        if name in ('FCOM','FCOMP','FUCOM','FUCOMP','FICOM','FICOMP'):
            return f'h.fpCmp(st[0],{fp(d or a,name.startswith("FI"))});'+('h.fpPop();' if name.endswith('P') else '')
        match=re.fullmatch('FI?(ADD|MUL|SUB|DIV)(R?)(P?)',name)
        if match:
            dest='st[0]' if a==254 else fp(a)
            src=fp(a if a==254 else d,name.startswith('FI'))
            op=dict(ADD='+',SUB='-',MUL='*',DIV='/')[match[1]]
            l,r=(src,dest) if match[2] else (dest,src)
            return f'{dest}=h.roundFP({l}{op}{r});'+('h.fpPop();' if match[3] else '')
        if name in ('WAIT','NOP'):return ';'
    try:stmt=body()
    except KeyError:stmt=None
    return pc+length,stmt if pc not in reserved else None

pages=defaultdict(dict)
entry_targets=set()
# Always return calls to the central dispatcher. This keeps imported functions,
# the ARM64 audio/math kernels and the scheduler hooks on exactly one path.

for line in Path('ios/hot-ranges.txt').read_text().splitlines():
    p,limit=(int(x,16) for x in line.split())
    while p<limit:
        nxt,stmt=translate(p)
        if stmt:pages[p>>10][p]=(nxt,stmt)
        p=nxt
    assert p==limit
units=['#include "hot.h"\n']*16
init=['#include "cpu.h"','HotBlock hotPages[0x9000];','b hotEntries[end-start];']
bindings=[]
for ix,(page,code) in enumerate(sorted(pages.items())):
    fn=f'page_{page:x}'
    decl=f'q {fn}(Cpu &cpu,u &f,u pc)'
    init.append(decl+';')
    bindings.append(f'hotPages[{page}]={fn};')
    starts=set(code)-{n for n,s in code.values() if 'return ' not in s and not s.startswith('@')}
    starts.update(entry_targets.intersection(code))


    for _,stmt in code.values():
        for to in re.findall(r'@(\d+)@',stmt):
            if int(to) in code:starts.add(int(to))
    # Enter the native region even if all its instructions form a closed cycle.
    starts.add(min(code))
    lines=[decl+'{Hot h(cpu,f);auto r=h.r;auto st=h.st;switch(pc){']
    for addr in sorted(starts):
        lines.append(f'case {addr}: goto L{addr};')
        bindings.append(f'hotEntries[{addr}-start]=1;')
    lines.append('default: return pc;}')
    for addr,(nxt,stmt) in sorted(code.items()):
        def branch(m):
            to=int(m[1])
            return f'goto L{to};' if to in code else f'return {to};'
        if names[struct.unpack_from('<H',ops,(addr-start)*20)[0]]=='CALL':
            stmt=stmt.replace('return next;', 'return q(next)|0x100000000ull;')
        stmt=re.sub(r'@(\d+)@',branch,stmt)
        lines.append((f'L{addr}:' if addr in starts else '')+'{'+stmt+'}')
        if nxt not in code and not stmt.startswith('return '):lines.append(f'return {nxt};')
    lines.append('}')
    units[ix%len(units)]+='\n'.join(lines)+'\n'
units[0]+='\n'.join(init+['void initHot(){']+bindings+['}'])+'\n'
for i,text in enumerate(units):
    path=out/f'hot{i:02}.cpp'
    if not path.exists() or path.read_text()!=text:path.write_text(text)
print('Native hot instructions:',sum(map(len,pages.values())))
