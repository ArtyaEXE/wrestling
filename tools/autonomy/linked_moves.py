"""Verify the generated move rows against the actual MSVC x64 PE data, before relocation."""
import re
import struct


def compare(executable, link_map, programs, opcodes, button_slots=()):
    pe=executable.read_bytes()
    nt=struct.unpack_from('<I',pe,0x3c)[0]
    if pe[nt:nt+4]!=b'PE\0\0' or struct.unpack_from('<H',pe,nt+4)[0]!=0x8664:
        raise ValueError('expected an x64 PE')
    sections=struct.unpack_from('<H',pe,nt+6)[0]
    optional=nt+24
    base=struct.unpack_from('<Q',pe,optional+24)[0]
    first=optional+struct.unpack_from('<H',pe,nt+20)[0]
    def offset(name):
        matches=re.findall(r'^\s*\w+:\w+\s+\?'+name+r'@\S+\s+([0-9A-Fa-f]+)\s+strikes\.cpp\.obj\s*$',link_map,re.M)
        if len(matches)!=1: raise ValueError(f'missing or ambiguous linked {name}')
        rva=int(matches[0],16)-base
        for i in range(sections):
            start,size,raw=struct.unpack_from('<III',pe,first+40*i+12)
            if start<=rva<start+size: return raw+rva-start
        raise ValueError(f'{name} outside initialized PE sections')
    progs=offset('kProgs')
    steps=offset('kSteps') if any(p[2] for p in programs.values()) else 0
    count=0
    for index,(a,(w,representation,body,first_step)) in enumerate(programs.items()):
        public,*action=representation.split(', ',2)
        playback=int(action[0]) if action else -1
        addr,owner,i,n,external,pb,fn=struct.unpack_from('<Iiii?3xiQ',pe,progs+32*index)
        if (addr,owner,i,n,external,pb,bool(fn))!=(int(a,16),w,first_step,len(body),public=='true',playback,len(action)==2):
            raise ValueError(f'linked program differs from generated row {a}')
        for j,(op,r,s,f,x,y) in enumerate(body):
            row=struct.unpack_from('<BBBBII',pe,steps+12*(i+j))
            if row!=(opcodes[op],int(r),int(s),int(f),int(x.rstrip('u'),16),int(y.rstrip('u'),16)):
                raise ValueError(f'linked instruction differs at {a} + {j}')
            count+=1
    if button_slots:
        linked = struct.unpack_from(f'<{len(button_slots)}I', pe, offset('kButtonActions'))
        if linked != button_slots:
            raise ValueError('linked button actions differ from generated slots')
    return dict(program_rows=len(programs),instruction_rows=count,button_slots=len(button_slots),
                evidence='PE bytes: programs, Step operands and button action slots')
