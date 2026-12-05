"""Verify the generated move rows against the actual MSVC x64 PE data, before relocation."""
import re
import struct


def compare(executable, link_map, programs, opcodes, button_slots=(), block_actions=(), fighter_modes=()):
    pe=executable.read_bytes()
    nt=struct.unpack_from('<I',pe,0x3c)[0]
    if pe[nt:nt+4]!=b'PE\0\0' or struct.unpack_from('<H',pe,nt+4)[0]!=0x8664:
        raise ValueError('expected an x64 PE')
    sections=struct.unpack_from('<H',pe,nt+6)[0]
    optional=nt+24
    base=struct.unpack_from('<Q',pe,optional+24)[0]
    first=optional+struct.unpack_from('<H',pe,nt+20)[0]
    symbols = {}
    pattern = r'^\s*\w+:\w+\s+\?(\w+)@\S+\s+([0-9A-Fa-f]+)\s+(?:[fi]\s+)*strikes\.cpp\.obj\s*$'
    for name, address in re.findall(pattern, link_map, re.M):
        symbols.setdefault(name, []).append(int(address, 16))

    def symbol(name):
        matches = symbols.get(name, ())
        if len(matches) != 1:
            raise ValueError(f'missing or ambiguous linked {name}')
        return matches[0]

    def offset(name):
        rva=symbol(name)-base
        for i in range(sections):
            start,size,raw=struct.unpack_from('<III',pe,first+40*i+12)
            if start<=rva<start+size: return raw+rva-start
        raise ValueError(f'{name} outside initialized PE sections')
    progs=offset('kProgs')
    steps=offset('kSteps') if any(p[2] for p in programs.values()) else 0
    count=0
    native_fields=0
    native_flows=0
    for index,(a,(w,representation,body,first_step)) in enumerate(programs.items()):
        public,*action=representation.split(', ',2)
        playback=int(action[0]) if action else -1
        callback = action[1] if len(action)>=2 else 'nullptr'
        location = progs+32*index
        if first_step is None:
            addr,owner,external,pb,fn,flow=struct.unpack_from('<Ii?3xiQQ',pe,location)
            i,n=None,0
            expected_flow = 0
            if callback.startswith('nullptr, '):
                callback, _, handler = callback.partition(', ')
                expected_flow = symbol(handler)
            if flow != expected_flow:
                raise ValueError(f'linked flow handler differs at {a}')
            native_flows += bool(flow)
        else:
            addr,owner,i,n,external,pb,fn=struct.unpack_from('<Iiii?3xiQ',pe,location)
        if (addr,owner,i,n,external,pb,bool(fn))!=(int(a,16),w,first_step,len(body),public=='true',playback,callback!='nullptr'):
            raise ValueError(f'linked program differs from generated row {a}')
        if callback.startswith('move_fields_'):
            if fn != symbol(callback):
                raise ValueError(f'linked field handler differs at {a}')
            native_fields += 1
        for j,(op,r,s,f,x,y) in enumerate(body):
            row=struct.unpack_from('<BBBBII',pe,steps+12*(i+j))
            if row!=(opcodes[op],int(r),int(s),int(f),int(x.rstrip('u'),16),int(y.rstrip('u'),16)):
                raise ValueError(f'linked instruction differs at {a} + {j}')
            count+=1
    if button_slots:
        linked = struct.unpack_from(f'<{len(button_slots)}I', pe, offset('kButtonActions'))
        if linked != button_slots:
            raise ValueError('linked button actions differ from generated slots')
    if block_actions:
        linked = struct.unpack_from(f'<{len(block_actions)}I', pe, offset('kBlockActions'))
        if linked != block_actions:
            raise ValueError('linked block actions differ from generated rows')
    if fighter_modes:
        start = offset('kFighterModeRoutes')
        for index, expected in enumerate(fighter_modes):
            layout = struct.Struct(f'<{len(expected)}I')
            if layout.unpack_from(pe, start) != expected:
                raise ValueError(f'linked fighter controls differ from generated row {index}')
            start += layout.size
    return dict(program_rows=len(programs),instruction_rows=count,button_slots=len(button_slots),
                block_actions=len(block_actions)//4,
                fighter_mode_slots=sum((len(row)-3)//2 for row in fighter_modes),
                native_field_entries=native_fields,native_flow_entries=native_flows,
                evidence='PE bytes: program rows, button slots, block actions, fighter controls and native handler pointers')
