"""Audit the emitted move representation and verify it against the player executable."""
from collections import Counter, defaultdict
import hashlib
from pathlib import Path
import re
import struct
import sys
import types

from build_env import ROOT, run
sys.path.insert(0,str(ROOT/'tools/xlat'))
import xasm
import xmoves
import linked_moves

GAME = {'ANIM','SOUND','SETMODE','CLIMB_COMMENT','JUMP_COMMENT','BUTTON_ACTION','WAIT_ANIMATION',
        'ROUND_AWARD','HOLD_REVERSAL','ATTACH_PUPPET','RESTART_HIT_ANIMATION','CHECK_LINKED_HEALTH'}
FLOW = {'CALL','CALLR','JCC','JUMP'}
STACK = {'PUSH1','PULL1','PUSHM','PULLM'}
REGISTER = set('LD ST LDABS STABS CLR MOVI MOVK MOVR CMPI CMP ADDI SUB AND ANDI ORI BTSTK BTSTR SLL SRL SRA ABS NEG INC DEC ANDNI XORI OR CLRC SETC SLLR SRLR SRAR SUBI LMO RL RLR SLA'.split())


def classify(op, cases, kinds):
    if op not in cases or op not in kinds: return 'unknown'
    if op in GAME: return 'game-command'
    if op=='RETS': return 'return-marker'
    if op in FLOW: return 'indirect-transfer' if op=='CALLR' else 'address-control-flow'
    if op in STACK: return 'machine-stack'
    return 'register-or-flags' if op in REGISTER else 'unknown'


def tables(text):
    def records(name):
        m = re.search(r'const \w+ '+name+r'\[\] = \{\n    (.*?)\};',text,re.S)
        if m is None:
            return []
        return [row[1:-1] for row in m[1].split(',\n    ')]
    steps = [s.split(', ') for s in records('kSteps')]
    result = {}
    for row in records('kProgs'):
        a,w,rest=row.split(', ',2)
        addr=a[2:-1]
        if addr in result:
            raise ValueError('duplicate move program')
        if rest.split(', ',1)[0] in ('true','false'):
            result[addr]=(int(w),rest,[],None)
            continue
        a,w,first,n,rest=row.split(', ',4)
        i,count=int(first),int(n)
        addr=a[2:-1]
        if i<0 or count<0 or i+count>len(steps): raise ValueError('invalid move table')
        result[addr]=(int(w),rest,steps[i:i+count],i)
    if sum(len(p[2]) for p in result.values())!=len(steps): raise ValueError('step coverage')
    return result


def button_actions(text, programs, rom, flows=()):
    declaration = re.search(r'const uint32_t kButtonActions\[\] = \{(.*?)\};', text, re.S)
    slots = tuple(int(value.strip().rstrip('u'), 16) for value in declaration[1].split(',')) if declaration else ()
    routes = {}
    bodies = ([tuple(s[4:]) for s in body if s[0]=='BUTTON_ACTION']
              for _, _, body, _ in programs.values())
    operands = [(int(x.rstrip('u'), 16), int(y.rstrip('u'), 16))
                for body in bodies for x,y in body]
    operands.extend((x,y) for _,body in flows for op,_,_,_,x,y in body if op==xmoves.K['BUTTON_ACTION'])
    for base, start in operands:
        targets = slots[start:start + 32]
        if not targets or targets != struct.unpack_from('<32I', rom, (base - xasm.IMAGE_BASE) // 8):
            raise ValueError(f'button table {base:08X} differs from linked ROM')
        if routes.setdefault(base, start) != start:
            raise ValueError(f'button table {base:08X} has inconsistent offsets')
    if sorted(routes.values()) != list(range(0, len(slots), 32)) or len(slots) % 32:
        raise ValueError('button table coverage')
    return slots


def fighter_modes(text, rom, roster_addr):
    section = re.search(r'constexpr FighterModeRoutes kFighterModeRoutes\[\] = \{(.*?)\n?\};', text, re.S)
    roster = list(struct.unpack_from('<9I', rom, (roster_addr - xasm.IMAGE_BASE) // 8))
    if roster[7]:
        raise ValueError('nonempty reserved slot in the fighter control roster')
    del roster[7]
    rows = {}
    for character, entry, table, body in re.findall(r'\{(\d+), 0x([\dA-F]+)u, 0x([\dA-F]+)u, \{\{(.*?)\}\}\}',
                                                     section[1], re.S):
        character, entry, table = int(character), int(entry, 16), int(table, 16)
        routes = [(int(target, 16), xmoves.FIGHTER_MODE_ACTIONS.index(kind)) for target, kind in
                  re.findall(r'\{0x([\dA-F]+)u, FighterModeAction::(\w+)\}', body)]
        expected = struct.unpack_from('<26I', rom, (table - xasm.IMAGE_BASE) // 8)
        if tuple(target for target, _ in routes) != expected:
            raise ValueError(f'fighter mode table {table:08X} differs from ROM')
        if character in rows or not 0 <= character <= 8 or character == 7:
            raise ValueError(f'invalid fighter control slot {character}')
        rows[character] = (character, entry, table, *(value for route in routes for value in route))
    if [row[1] for _, row in sorted(rows.items())] != roster:
        raise ValueError('fighter control roster differs from ROM')
    return tuple(rows.values())


def historical(asm, cases):
    def read(rev):
        path='tools/xlat/xmoves.py'
        source=run(['git','show',rev+':'+path],cwd=ROOT,capture_output=True).stdout
        mod=types.ModuleType('historical_xmoves')
        mod.__file__=str(ROOT/path)
        exec(compile(source,path,'exec'),mod.__dict__)
        return tables(mod.header(asm)[0])
    old,new=map(read,('87f90f0^','87f90f0'))
    history=[]
    for a,(_,rep,body,_) in new.items():
        before=old[a][2]
        if before and not body:
            ops=[s[0] for s in before]
            kind='velocity' if 'set_move_velocity<' in rep else rep.split('MoveFlag::')[-1].rstrip('>')
            expected=['MOVI','ST','RETS'] if kind=='velocity' else ['LD','ORI' if kind=='set' else 'ANDNI','ST','RETS']
            if ops!=expected: raise ValueError((a,ops,rep))
            cost=sum(classify(op,cases,xmoves.K)=='register-or-flags' for op in ops)
            if cost!=len(before)-1: raise ValueError((a,'history classification changed'))
            history.append(dict(address=a,before=before,after=rep,rule=kind,
                                interpreter_debt_before=cost,interpreter_debt_after=len(body)))
    if Counter(p['rule'] for p in history)!={'velocity':19,'set':29,'clear':9}: raise ValueError('history control')
    return history


def group(body,progs=None):
    # Preserve scratch registers, condition, widths, offsets and masks. Only
    # relocatable targets and domain payloads become parameters; preserve target equality.
    targets={}
    pattern=[]
    for op,r,s,f,x,y in body:
        if op in GAME:
            pattern.append(op)
        else:
            if op in ('CALL','JUMP','JCC'):
                target=progs.get(x[2:-1]) if progs is not None else None
                binding=target[1] if target and not target[2] else 'program' if target else 'external'
                x=targets.setdefault(x,'target'+str(len(targets)))+'='+binding
            elif op in ('MOVI','CMPI'):
                x='immediate'  # the exact value remains in every program instance
            pattern.append('/'.join([op,r,s,f,x,y]))
    seq=' '.join(pattern)
    return seq,hashlib.sha256(seq.encode()).hexdigest()[:16]


def analyze(build,report,observations):
    asm=xasm.assemble(orig=str(ROOT/'third_party/orig'),gen=str(build/'xlat/gen'),
                      extras=str(ROOT/'tools/xlat/fixes.txt'))
    emitted=(build/'xlat/moves.inc').read_text()
    fields = {}
    flows = {}
    if xmoves.header(asm, fields, flows)[0]!=emitted: raise ValueError('linked input moves.inc differs from fresh xmoves output')
    report['move_tables']=[]
    for block in re.finditer(r'(?:const|constexpr) (\w+) (\w+)\[\] = \{\n    (.*?)\};',emitted,re.S):
        report['move_tables'].append(dict(table=block[2],type=block[1],rows=len(block[3].split(',\n    ')),
                                         evidence='regenerated xmoves output byte-equivalent after newline normalization'))
    progs=tables(emitted)
    decoder=(ROOT/'engine/src/game/strikes.cpp').read_text()
    enum = re.search(r'enum Op\s*:\s*uint8_t\s*\{(.*?)\};', decoder, re.S)
    if any(body for _,_,body,_ in progs.values()) and (
            not enum or [item.strip() for item in enum[1].split(',')]!=xmoves.KINDS):
        raise ValueError('generator opcode numbers differ from the C++ decoder')
    rom = (build/'xlat/rom.bin').read_bytes()
    buttons=button_actions(emitted,progs,rom,flows.values())
    block = re.search(r'constexpr BlockActions kBlockActions\[\] = \{(.*?)\};', emitted, re.S)
    block_actions = tuple(int(value, 16) for value in re.findall(r'0x([0-9A-F]+)u', block[1]))
    wrestle = next(mod for mod in asm.modules if mod.name.upper() == 'WRESTLE')
    roster_addr, _ = xmoves.control_pointer_table(wrestle, 'move_wrestler', 'wrestlernum', '#code_addr')
    modes = fighter_modes(emitted, rom, roster_addr)
    report['linked_moves']=linked_moves.compare(build/'wwf_game.exe',(build/'wwf_game.map').read_text(),
                                               progs,xmoves.K,buttons,block_actions,modes)
    cases={m[1]:decoder.count('\n',0,m.start())+1 for m in re.finditer(r'\bcase ([A-Z][A-Z_0-9]*):',decoder)}
    rules={}
    original={f'{m.pc_of(st):08X}':str(st.loc) for m in asm.modules for st in m.stmts if st.kind=='insn'}
    report['native_field_rules'] = [
        dict(address=f'{addr:08X}', handler=handler, original_source=original.get(f'{addr:08X}'),
             native_register_boundary='live inputs and outgoing scratch registers at the move entry and exits',
             former_steps=[xmoves.KINDS[s[0]] for s in body])
        for addr, (handler, body) in fields.items()
    ]
    if len(fields) != report['linked_moves']['native_field_entries']:
        raise ValueError('native field rule coverage differs between the generator and PE')
    report['native_move_flows'] = [
        dict(address=f'{addr:08X}', handler=handler, original_source=original.get(f'{addr:08X}'),
             compatibility_operations=[list(step) for step in body
                                       if xmoves.KINDS[step[0]] not in GAME | {'RETS'}])
        for addr,(handler,body) in flows.items()
    ]
    if len(flows) != report['linked_moves']['native_flow_entries']:
        raise ValueError('native flow coverage differs between the generator and PE')
    report['step_schema']=['decoder_op','category','destination_or_condition','source_or_base','field','a','b']
    report['step_location']='xlat/moves.inc:first_line + zero-based index; strikes.cpp:decoder_lines[op]'
    report['step_reachability']='possible within parent program; entry observations do not identify executed branches'
    step_line=emitted[:emitted.index('const Step kSteps[]')].count('\n')+2 if enum else None
    for a,(fighter,rep,body,first) in progs.items():
        steps=[]
        for i,(op,r,s,f,x,y) in enumerate(body):
            category=classify(op,cases,xmoves.K)
            if category=='unknown':
                report['gaps'].append(dict(location=f'moves.inc:{step_line+first+i}',reason='unmapped decoder case '+op))
            steps.append([op,category,r,s,f,x,y])
        debt=sum(s[1] not in ('game-command','return-marker') for s in steps)
        rule=None
        if debt:
            signature,rule=group(body,progs)
            rules[rule]=signature
        refs=observations['reference'].get(a,[])
        player=observations['player'].get(a,[])
        report['moves'].append(dict(address=a,original_source=original.get(a),wrestler=xmoves.MODULES[fighter],representation=rep,first_line=step_line+first if body else None,
                                    steps=steps,processor_steps=debt,rule=rule,reference_scenarios=refs,player_entries=player,
                                    interpreter_debt_status='confirmed' if debt else 'excluded',
                                    status='confirmed' if player else 'possible',
                                    evidence='native entry counter' if player else 'generated player entry; original block witnesses listed separately'))
    report['move_rules']=rules
    report['decoder_lines']=cases
    report['history_57']=historical(asm,cases if enum else xmoves.K)
    return asm
