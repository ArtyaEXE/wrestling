"""Cold championship, persisted score display, attract demo and secret input."""
from pathlib import Path
import re
import struct
import subprocess
import sys


def require(condition, message):
    if not condition:
        raise ValueError(message)


def play(exe, reference, trace, frames, cmos, buttons, watches=(), extra=()):
    command = [exe, "--headless", str(frames), "--trace-game", "--cmos", cmos]
    command.extend(["--no-natives", "--trace", trace] if reference else ["--compare-trace", trace])
    for event in buttons:
        command.extend(["--input", event])
    for name in watches:
        command.extend(["--watch", name])
    result = subprocess.run(command + list(extra), capture_output=True, text=True, errors="replace")
    require(result.returncode == 0, f"{trace.name} ({exe.name}): exit {result.returncode}: {result.stderr}")
    return result.stdout


def expect(log, *events):
    for event in events:
        require("watch " + event + "\n" in log, f"missing {event}")


def check_row(dump, symbols):
    # DISPLAY.EQU foreground object list. OXPOS/OYPOS are the integer halves of the positions.
    ram = dump.read_bytes()[:512 * 1024]
    def read(address, fmt):
        offset, bits = divmod(address - 0x01000000, 8)
        require(not bits and 0 <= offset <= len(ram) - struct.calcsize(fmt), f"invalid address {address:#x}")
        return struct.unpack_from(fmt, ram, offset)[0]

    glyphs = {addr: name.removeprefix("OSGEMD_") for name, addr in symbols.items() if name.startswith("OSGEMD_")}
    slot = read(symbols["OBJLST"], "<I")
    visited = set()
    row = []
    while slot:
        require(slot not in visited, "cyclic foreground object list")
        visited.add(slot)
        image = read(slot + 0x170, "<I")
        if read(slot + 0xB0, "<h") == 150 and image in glyphs:
            row.append((read(slot + 0x90, "<h"), glyphs[image]))
        slot = read(slot, "<I")
    require(sorted(row) == list(zip((58, 72, 84, 98, 110), "BCDEF")), f"unexpected initials on screen: {row}")


def check_wipe_saves(player, probe, root, buttons):
    # Character select waits for two display interrupts. Starting the match uses SPECIAL_WIPEOUT.
    for label, frame in (("select-before-reset", 302), ("select-before-return", 303), ("match", 861)):
        trace = root / f"{label}.trace"
        cmos = root / f"{label}.cmos"
        snapshots = [root / f"{label}-{kind}.state" for kind in ("original", "native")]
        for index, exe in enumerate((player, probe)):
            cmos.unlink(missing_ok=True)
            play(exe, index == 0, trace, frame + 1, cmos, buttons,
                 extra=["--snapshot", str(frame), snapshots[index]])
        expected = root / f"{label}-resume.trace"
        play(player, True, expected, frame + 12, cmos, buttons, extra=["--start-state", str(frame), snapshots[0]])
        for state in snapshots:
            restore = ["--start-state", str(frame), state]
            if state != snapshots[0]:
                original_trace = root / f"{label}-reverse.trace"
                play(player, True, original_trace, frame + 12, cmos, buttons, extra=restore)
                require(original_trace.read_bytes() == expected.read_bytes(), f"{label}: the original could not replay the player snapshot")
            log = play(probe, False, expected, frame + 12, cmos, buttons, extra=restore)
            require(re.search(r"branch frame: restored process queue during screen wait +1\n", log),
                    f"{state.name}: the snapshot did not restore queue ownership")
            require(re.findall(r"^CPU (?:frame dispatches|synchronous dispatches|synchronous calls|traps) (\d+)$",
                               log, re.MULTILINE) == ["0"] * 4, f"{state.name}: restored screen used the CPU")
    print("Both selection wipe phases and the match wipe replayed original and player snapshots in both builds.")


def check_ladder_debris_save(player, probe, root, overlay):
    buttons = ["300,5,start1", "720,5,punch1", "870,5,punch1", "1150,5,punch1"]
    frame = 1168
    cmos = root / "ladder-debris.cmos"
    prefix = root / "ladder-debris.trace"
    states = [root / f"ladder-debris-{kind}.state" for kind in ("original", "native")]
    for index, exe in enumerate((player, probe)):
        cmos.unlink(missing_ok=True)
        log = play(exe, index == 0, prefix, frame + 1, cmos, buttons, watches=("WHICH_SCREEN",),
                   extra=["--snapshot", str(frame), states[index]])
        history = re.findall(r"^watch WHICH_SCREEN frame \d+ = (0x[\da-fA-F]+)$", log, re.MULTILINE)
        require(history and int(history[-1], 16) == overlay, f"{states[index].name}: no active ladder debris")

    expected = root / "ladder-debris-resume.trace"
    reverse = root / "ladder-debris-reverse.trace"
    for index, state in enumerate(states):
        restore = ["--start-state", str(frame), state]
        trace = reverse if index else expected
        play(player, True, trace, frame + 32, cmos, buttons, extra=restore)
        require(trace.read_bytes() == expected.read_bytes(), f"{state.name}: resumed original frames differ")
        log = play(probe, False, expected, frame + 32, cmos, buttons, extra=restore)
        require(re.findall(r"^CPU (?:frame dispatches|synchronous dispatches|synchronous calls|traps) (\d+)$",
                           log, re.MULTILINE) == ["0"] * 4, f"{state.name}: resumed debris used the CPU")
    print("Active ladder debris snapshots replayed for 32 frames in both builds.")


def check_crowd_saves(player, probe, root, buttons):
    # The title shadow is active at 550. At 750 the ladder and arena flashes are also active.
    for label, frame, duration in (("crowd-shadow", 550, 70), ("crowd-ladder", 750, 150)):
        trace = root / f"{label}.trace"
        cmos = root / f"{label}.cmos"
        states = [root / f"{label}-{kind}.state" for kind in ("original", "native")]
        for index, exe in enumerate((player, probe)):
            cmos.unlink(missing_ok=True)
            play(exe, index == 0, trace, frame + duration, cmos, buttons,
                 extra=["--snapshot", str(frame), states[index]])
        expected = root / f"{label}-resume.trace"
        reverse = root / f"{label}-reverse.trace"
        for index, state in enumerate(states):
            restore = ["--start-state", str(frame), state]
            original_trace = reverse if index else expected
            play(player, True, original_trace, frame + duration, cmos, buttons, extra=restore)
            require(original_trace.read_bytes() == expected.read_bytes(), f"{state.name}: resumed board frames differ")
            log = play(probe, False, expected, frame + duration, cmos, buttons, extra=restore)
            require(re.search(r"branch ANIM_CROWD: imported board continuation +[1-9]\d*\n", log),
                    f"{state.name}: no crowd task imported from the snapshot")
            require(re.findall(r"^CPU (?:frame dispatches|synchronous dispatches|synchronous calls|traps) (\d+)$",
                               log, re.MULTILINE) == ["0"] * 4, f"{state.name}: resumed crowd used the CPU")
    print("Active shadow, ladder and arena animations matched over 220 resumed frames in all four save/load combinations.")


def check_full_initials_pool(player, probe, root, symbols, frame):
    ram = (root / "initials-pool.ram").read_bytes()

    def link(address):
        offset, bits = divmod(address - 0x01000000, 8)
        require(not bits and 0 <= offset <= len(ram) - 4, f"invalid free slot link {address:#x}")
        return struct.unpack_from("<I", ram, offset)[0]

    # The tiles and the cursor use the two remaining slots before initials tries to allocate.
    second = link(link(symbols["FREE"]))
    require(second and link(second), "initials fixture needs at least three free slots")
    start = ["--start-state", str(frame), root / "initials-pool.state",
             "--poke", str(frame), hex(second), "0"]
    trace = root / "initials-full-pool.trace"
    play(player, True, trace, frame + 17, "", [], extra=start)
    log = play(probe, False, trace, frame + 17, "", [], extra=start)
    require(re.search(r"branch champion screen: direct return with full process pool +1\n", log),
            "initials did not use its direct full-pool continuation")
    require(re.findall(r"^CPU (?:frame dispatches|synchronous dispatches|synchronous calls|traps) (\d+)$",
                       log, re.MULTILINE) == ["0"] * 4, "full initials pool used the CPU")
    print("Initials matched the board diagnostics and returned directly with the pool exhausted.")


def main():
    player, probe, symbol_file = map(Path, sys.argv[1:4])
    symbols = {name: int(addr, 16) for addr, name in
               (line.split() for line in symbol_file.read_text().splitlines())}
    root = Path("record_and_screens")
    root.mkdir(exist_ok=True)
    buttons = sys.argv[4:] + [
        "31600,4,right1", "31612,3,punch1", "31628,4,right1", "31640,3,punch1", "31656,4,right1",
        "31668,3,punch1", "31684,4,right1", "31696,3,punch1", "31712,4,right1", "31724,3,punch1", "31740,3,punch1",
    ]
    check_wipe_saves(player, probe, root, buttons)
    check_ladder_debris_save(player, probe, root, symbols["BLAST_OUT_PROGRESS_TRANS"])
    check_crowd_saves(player, probe, root, buttons)
    secret = ["80,12,up1+punch1+block1+spunch1+up2+punch2+block2+spunch2", "92,66,down1+down2",
              "160,2,kick1", "164,2,block1", "168,2,spunch1", "172,2,punch1", "176,2,block1"]
    initials_frame = 31473
    for side, exe in (("original", player), ("native", probe)):
        reference = side == "original"
        cmos = root / f"{side}.cmos"
        cmos.unlink(missing_ok=True)
        capture = ["--snapshot", str(initials_frame), root / "initials-pool.state",
                   "--dump-ram", str(initials_frame), root / "initials-pool.ram"] if reference else []
        log = play(exe, reference, root / "champion.trace", 35060, cmos, buttons,
                   ["entered_inits", "entered_inits+0x20", "GAMSTATE", "BAKMODS", "mess_objid"], extra=capture)
        expect(log, "entered_inits frame 31685 = 0x45444342", "entered_inits+0x20 frame 31713 = 0x00000046",
               "BAKMODS frame 31774 = 0xFF96A450", "mess_objid frame 32151 = 0x08D00701",
               "GAMSTATE frame 35054 = 0x00000001")
        if not reference:
            require(re.search(r"branch round awards: granted directly +[1-9]\d*\n", log),
                    "the match loop never granted round awards directly")
            require(re.search(r"branch champion screen: continued directly after creating initials task +[1-9]\d*\n", log),
                    "champion screen never continued directly after creating the initials task")
        # LINK.EQU: fourth Intercontinental row, five initials after the score, a byte per 16 bits.
        offset = (0x0140AEC0 - 0x01400000 + 3 * 0xA0 + 64) // 8
        require(cmos.read_bytes()[offset:offset + 10:2] == b"BCDEF", f"{side}: incorrect saved score")
        dump = root / f"{side}.ram"
        dump.unlink(missing_ok=True)
        log = play(exe, reference, root / "restart.trace", 7280, cmos, [], ["BAKMODS"],
                   ["--dump-ram", "181", dump])
        check_row(dump, symbols)
        expect(log, "BAKMODS frame 4092 = 0xFF826350", "BAKMODS frame 4898 = 0xFF907130",
               "BAKMODS frame 5171 = 0xFF8D3160", "BAKMODS frame 6625 = 0xFF907130",
               "BAKMODS frame 6936 = 0xFF8D1660")
        secret_cmos = root / f"secret-{side}.cmos"
        secret_cmos.unlink(missing_ok=True)
        log = play(exe, reference, root / "secret.trace", 830, secret_cmos, secret)
        if not reference:
            for step in range(1, 6):
                require(re.search(rf"branch octopus buttons: accepted step {step} +[1-9]\d*\n", log),
                        f"secret button {step} was never accepted")
            require(re.search(r"branch octopus buttons: final step timed out +[1-9]\d*\n", log),
                    "the final secret button did not take the timeout route")
    check_full_initials_pool(player, probe, root, symbols, initials_frame)
    print("BCDEF saved and displayed on restart; demo, Free Play, title, hints and secret sequence matched (43170 frames).")


if __name__ == "__main__":
    main()
