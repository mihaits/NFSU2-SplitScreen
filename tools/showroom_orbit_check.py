"""Showroom orbit check (docs/frontend.md, "Showroom orbit"): the car behind the menus turns with a pad's free stick.
python -I showroom_orbit_check.py [--carselect | --split]   (Debug = 1 for the mailbox)

The stick reaches the showroom through the console's own path: the orbit stick bytes of the port state, the event
records JOY_EVENT_CARSEL_ORBIT_LEFTRIGHT / _UPDOWN and the game's handler 0x4A5740 (full tilt: 60 deg/s, camera height
6 units/s, stick right turns the yaw down). Reads the showroom's own state, not screenshots (the idle attract camera moves the view by itself): turntable yaw
+0x274, spin input +0x248, camera height (mover +0xA8), attract flag 0x8363FC. Virtual pad 0 (pad 4) drives. Stages:
idle, right stick right / left / part way (spin rate), release, up / down (height), the attract camera ended by the
stick, steering on the right stick (the left stick then orbits, the right one doesn't), and with --carselect the same
spin on the Quick Race car select. One line per stage; stops at the first failure."""
import os, sys, struct, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import trainer as t, fe
import ctypes, ctypes.wintypes as w

SHOWROOM_VTABLE = 0x7954C0
IDLE_NOW, IDLE_FROM, ATTRACT = 0x8651AC, 0x837AA0, 0x8363FC
REC0 = 0x874C40 + 0x370          # slot-0 pad record (record 0 is the keyboard)
T0 = time.time()
g = t.Game()


def say(s):
    print(f'[{time.time() - T0:6.2f}] {s}', flush=True)


def fail(s):
    say('FAIL: ' + s)
    fe.vpad(g, 0)
    sys.exit(1)


class MBI(ctypes.Structure):
    _fields_ = [('BaseAddress', ctypes.c_void_p), ('AllocationBase', ctypes.c_void_p), ('AllocationProtect', w.DWORD),
                ('RegionSize', ctypes.c_size_t), ('State', w.DWORD), ('Protect', w.DWORD), ('Type', w.DWORD)]


def find_showroom():
    k32 = ctypes.windll.kernel32
    k32.VirtualQueryEx.argtypes = [w.HANDLE, ctypes.c_void_p, ctypes.POINTER(MBI), ctypes.c_size_t]
    pat, addr, found = struct.pack('<I', SHOWROOM_VTABLE), 0x10000, []
    while addr < 0x7FFF0000:
        m = MBI()
        if not k32.VirtualQueryEx(g.h, ctypes.c_void_p(addr), ctypes.byref(m), ctypes.sizeof(m)): break
        if m.State == 0x1000 and m.Protect == 0x04 and m.RegionSize < 0x4000000:
            try: data = g.read(addr, m.RegionSize & ~3)
            except OSError: data = b''
            i = data.find(pat)
            while i != -1:
                if i % 4 == 0: found.append(addr + i)
                i = data.find(pat, i + 1)
        addr += m.RegionSize
    return found


f32 = lambda a: struct.unpack('<f', g.read(a, 4))[0]


def yaw_rate(s, seconds):
    """Mean turntable rate (deg/s) over `seconds`, unwrapping the 0..360 yaw."""
    prev, total, end = f32(s + 0x274), 0.0, time.time() + seconds
    start = time.time()
    while time.time() < end:
        time.sleep(0.02)
        y = f32(s + 0x274)
        d = y - prev
        if d > 180: d -= 360
        if d < -180: d += 360
        total += d; prev = y
    return total / (time.time() - start)


def stick(pad=0, **kw):
    fe.vpad(g, pad, **kw)
    time.sleep(0.15)   # a few frames for the input to land


def expect_rate(s, name, want, tol, pad=0, **kw):
    stick(pad, **kw)
    r = yaw_rate(s, 0.6)
    say(f'{name}: {r:7.1f} deg/s (want {want:.0f} +- {tol:.0f}), spin input {f32(s + 0x248):.2f}')
    if abs(r - want) > tol: fail(name)


def main_checks(s):
    mv = g.u32(s + 0x118)
    stick()
    r = yaw_rate(s, 0.3)
    say(f'idle: {r:.1f} deg/s, spin input {f32(s + 0x248):.2f}')
    if abs(r) > 1 or f32(s + 0x248) != 0: fail('idle not still')
    expect_rate(s, 'right stick right', -60, 12, rx=32767)
    expect_rate(s, 'right stick left', 60, 12, rx=-32768)
    expect_rate(s, 'right stick 60 % right', -27, 8, rx=19660)
    expect_rate(s, 'inside the deadzone', 0, 1, rx=6000)
    stick(rx=32767); stick()
    r = yaw_rate(s, 0.3)
    say(f'released: {r:.1f} deg/s, spin input {f32(s + 0x248):.2f}')
    if abs(r) > 1 or f32(s + 0x248) != 0: fail('car keeps turning after release')
    stick(ry=32767); time.sleep(1.6); hi = f32(mv + 0xA8)
    stick(ry=-32768); time.sleep(1.6); lo = f32(mv + 0xA8)
    stick()
    say(f'camera height: stick up -> {hi:.2f}, down -> {lo:.2f} (game limits 1.2 .. 5.2)')
    if not (hi > 5.1 and lo < 1.3): fail('stick Y does not move the camera height')

    # attract camera: pretend the menu has been idle for 6 minutes, then take over with the stick
    g.w32(IDLE_FROM, g.u32(IDLE_NOW) - 6 * 60 * 4000)
    end = time.time() + 2
    while g.u8(ATTRACT) == 0 and time.time() < end: time.sleep(0.02)
    if g.u8(ATTRACT) == 0: fail('attract camera did not start')
    time.sleep(0.5)
    say(f'attract camera on (mover mode {g.i32(mv + 0x2C)}), pushing the stick')
    stick(rx=32767)
    end = time.time() + 0.5
    while g.u8(ATTRACT) and time.time() < end: time.sleep(0.02)
    if g.u8(ATTRACT): fail('stick did not end the attract camera')
    time.sleep(0.6)   # the attract preset's yaw blend, if one was running
    r = yaw_rate(s, 0.6)
    stick()
    say(f'attract ended by the stick, then {r:.1f} deg/s')
    if abs(r + 60) > 12: fail('stick does not turn the car after the attract camera')

    # the console handler has no dialog check (the prompt is GenericDialog_SMALL) and skips while a career reward
    # screen runs (0x838578)
    dialog = lambda: any(a and n == 'GenericDialog_SMALL.fng' for n, o, a in fe.packages(g))
    fe.press(g, 0, 'ls+rs')
    end = time.time() + 2
    while not dialog() and time.time() < end: time.sleep(0.05)
    if not dialog(): fail('Quit Game prompt did not open')
    expect_rate(s, 'Quit Game prompt open', -60, 12, rx=32767)
    stick()
    fe.press(g, 0, 'b')
    end = time.time() + 2
    while dialog() and time.time() < end: time.sleep(0.05)
    if dialog() or top() != 'UI_Main.fng': fail(f'prompt did not close (top {top()})')
    time.sleep(0.3)
    g.w32(0x838578, 1)
    try: expect_rate(s, 'reward screen flag set', 0, 1, rx=32767)
    finally: stick(); g.w32(0x838578, 0)

    # steering on the right stick: the menu scrolls with it, so the left stick orbits
    steer, flag = g.u32(REC0 + 0x344), g.u8(REC0 + 0x364)
    try:
        g.w32(REC0 + 0x344, 0x0C); g.w8(REC0 + 0x364, 1)
        expect_rate(s, 'steering on the right stick: left stick right', -60, 12, lx=32767)
        stick(ry=-32768); time.sleep(0.5); h0 = f32(mv + 0xA8)
        stick(ry=32767); time.sleep(0.5); h1 = f32(mv + 0xA8)
        say(f'steering on the right stick: right stick up, camera height {h0:.2f} -> {h1:.2f}')
        if abs(h1 - h0) > 0.01: fail('the right stick still orbits while it steers the menus')
    finally:
        g.w32(REC0 + 0x344, steer); g.w8(REC0 + 0x364, flag)
    stick()


def top():   # fe.top without the boot ticker overlay
    for name, obj, active in fe.packages(g):
        if active and name not in fe.HELPERS and name != 'Chyron_FE.fng': return name


def wait_top(want, timeout):
    end = time.time() + timeout
    while time.time() < end:
        if top() == want: return True
        time.sleep(0.05)
    return False


def carselect_checks():
    fe.press(g, 0, 'a')
    for want in ('UI_QRModeSelect.fng', 'UI_QRTrackSelect.fng', 'UI_QRModeOptions.fng'):
        if not wait_top(want, 5): fail(f'{want} not reached (top {top()})')
        time.sleep(0.4); fe.press(g, 0, 'a')
    if not wait_top('UI_QRCarSelect.fng', 5): fail(f'car select not reached (top {top()})')
    time.sleep(1.0)
    rooms = find_showroom()
    say(f'car select, car-select mode {g.u32(0x838578)}, showrooms {[hex(a) for a in rooms]}')
    if len(rooms) != 1: fail('expected one showroom')
    s = rooms[0]
    expect_rate(s, 'car select: right stick right', -60, 12, rx=32767)
    stick()
    r = yaw_rate(s, 0.3)
    if abs(r) > 1: fail('car select: keeps turning after release')
    say('car select: released, still')
    for _ in range(4):
        if top() == 'UI_Main.fng': break
        fe.press(g, 0, 'b'); time.sleep(0.6)
    if top() != 'UI_Main.fng': fail('not back at the main menu')
    say(f'back at {top()}')


def split_checks():
    """From P2's Press START popup (VIRTUAL=1 go_race_nointro.sh): P2 joins on pad 2; on P2's turn only P2's pad turns
    the car, P1's (pad 1) doesn't."""
    if not wait_top('2P_PressStart.fng', 3): fail(f'not at the Press START popup (top {top()})')
    fe.press(g, 2, 'start')
    if not wait_top('UI_QRCarSelect.fng', 3): fail(f'P2 car select not reached (top {top()})')
    time.sleep(1.0)
    rooms = find_showroom()
    if len(rooms) != 1: fail(f'expected one showroom, {len(rooms)}')
    s = rooms[0]
    say(f"split car select, P2's turn (FE player {g.i32(0x85AD28)}), car-select mode {g.u32(0x838578)}")
    expect_rate(s, "P2's turn: P2's pad (2) right stick", -60, 12, pad=2, rx=32767)
    stick(2)
    expect_rate(s, "P2's turn: P1's pad (1) right stick", 0, 1, pad=1, rx=32767)
    stick(1)
    say('P1 pad left alone, still')


if __name__ == '__main__':
    g.focus()
    if '--split' in sys.argv:
        split_checks()
        say('PASS')
        sys.exit(0)
    if not wait_top('UI_Main.fng', 3): fail(f'not at the main menu (top {top()})')
    rooms = find_showroom()
    say(f'main menu, showrooms {[hex(a) for a in rooms]}')
    if len(rooms) != 1: fail('expected one showroom')
    fe.press(g, 0, 'up')   # make pad 4 the last active pad (up does nothing on the main menu)
    main_checks(rooms[0])
    if '--carselect' in sys.argv: carselect_checks()
    fe.vpad(g, 0)
    say('PASS')
