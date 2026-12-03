"""Rear-view mirrors in a running split race (see docs/rendering.md, "Rear-view mirrors").

python -I mirror_check.py [--fps s] [--reset] [--shot path]

Prints, live: every player's camera setting, mirror view, mirror camera mover and whether the plugin draws its mirror
this frame; view 3 and the world view table. With --fps, the render frame rate over s seconds with the Rear View Mirror
option on and then off (restored). With --reset, Alt+Tabs away and back (a D3D device reset in exclusive fullscreen) and checks
that the mirror textures are created again, the game still renders and the screen is not black (front buffer,
debug mailbox cmd 8). Fails (exit 1) on the first broken check.
"""
import argparse, ctypes, os, struct, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import trainer as t, plugin, paths

VIEWS, MIRROR_OPTION = 0x832DE0, 0x83AA18
MIRROR_VIEWS = [3, 10, 11, 12, 13, 14]


def log(msg):
    print(time.strftime('%X'), msg, flush=True)


def fail(msg):
    log('FAIL: ' + msg)
    sys.exit(1)


def frame_counter(g):
    base = plugin.module_base(g.pid)
    addr = plugin.symbol('?g_mmFrame@@') - 0x10000000 + base
    return lambda: g.u32(addr)


def settings_of(g, k):
    base = plugin.module_base(g.pid)
    return plugin.symbol('?g_settings@@') - 0x10000000 + base + k * 0x28


def state(g, players):
    rows = []
    for k, p in enumerate(players):
        cam = g.read(settings_of(g, k) + 0x10, 1)[0]
        rows.append((k, cam, g.u32(p + 0x1C), g.u32(p + 0x244)))
    return rows


def fps(g, frames, seconds):
    a, t0 = frames(), time.time()
    time.sleep(seconds)
    return (frames() - a) / (time.time() - t0)


def log_lines_since(size, needle):
    path = os.path.join(paths.GAME, 'scripts', 'NFSU2SplitScreen.log')
    with open(path, 'rb') as f:
        f.seek(size)
        return [l.decode('latin-1').strip() for l in f if needle in l.decode('latin-1')]


def alt_tab():
    u = ctypes.windll.user32
    u.keybd_event(0x12, 0x38, 0, 0); time.sleep(0.05)              # Alt down, Tab tap, Alt up
    u.keybd_event(0x09, 0x0F, 0, 0); time.sleep(0.05); u.keybd_event(0x09, 0x0F, 2, 0)
    time.sleep(0.3); u.keybd_event(0x12, 0x38, 2, 0)


def front_buffer_mean(g):
    """Mean brightness of what the monitor shows (plugin debug mailbox cmd 8 writes surfdump.raw, BGRA)."""
    import fe
    path = os.path.join(paths.GAME, 'surfdump.raw')
    if os.path.exists(path): os.remove(path)
    fe.command(g, 8)
    end = time.time() + 3
    while time.time() < end and not (os.path.exists(path) and os.path.getsize(path) > 0): time.sleep(0.1)
    time.sleep(0.2)
    d = open(path, 'rb').read() if os.path.exists(path) else b''
    if not d: fail('no front buffer dump (Debug = 1 needed)')
    px = range(0, len(d) - 4, 4 * 997)
    return sum((d[i] + d[i + 1] + d[i + 2]) / 3 for i in px) / len(px)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--fps', type=float, default=0)
    ap.add_argument('--reset', action='store_true')
    ap.add_argument('--shot')
    a = ap.parse_args()
    g = t.Game()
    players = plugin.LocalPlayers(g)()
    if len(players) < 2: fail(f'no split race ({len(players)} players)')
    frames = frame_counter(g)
    expected = 0
    for k, cam, view, mover in state(g, players):
        want = cam in (0, 1)
        expected += want and g.read(MIRROR_OPTION, 1)[0] != 0
        log(f'P{k + 1}: camera {cam}, mirror view {view}, mover {mover:#x}')
        if view != MIRROR_VIEWS[k]: fail(f'P{k + 1} mirror view {view}, expected {MIRROR_VIEWS[k]}')
        if want and g.read(MIRROR_OPTION, 1)[0] and not mover: fail(f'P{k + 1} in camera {cam} has no mirror mover')
        if not want and mover: fail(f'P{k + 1} in camera {cam} has a mirror mover')
    v3 = g.read(VIEWS + 3 * 0x70 + 8, 1)[0]
    log(f'view 3 active {v3}, {expected} players with a mirror camera')
    if (v3 != 0) != (expected > 0): fail('view 3 active does not match')
    if a.shot:
        g.screenshot(a.shot, max_w=1920)
        log(f'screenshot {a.shot}')
    if a.fps:
        on = fps(g, frames, a.fps)
        log(f'{on:.1f} fps with mirrors on')
        g.write(MIRROR_OPTION, b'\0')
        try:
            time.sleep(0.3)
            if g.read(VIEWS + 3 * 0x70 + 8, 1)[0]: fail('view 3 still active with the option off')
            off = fps(g, frames, a.fps)
            log(f'{off:.1f} fps with mirrors off')
        finally:
            g.write(MIRROR_OPTION, b'\1')
    if a.reset:
        path = os.path.join(paths.GAME, 'scripts', 'NFSU2SplitScreen.log')
        size = os.path.getsize(path)
        h = g.hwnd()
        u = ctypes.windll.user32
        before = front_buffer_mean(g)
        log(f'front buffer brightness {before:.1f}')
        alt_tab()                        # real keystrokes: the path a player takes (ShowWindow from outside is not)
        end = time.time() + 5
        while time.time() < end and not u.IsIconic(h): time.sleep(0.1)
        log('alt+tab away' + ('' if u.IsIconic(h) else ' (the game did not minimise)'))
        time.sleep(1.0)
        alt_tab()
        end = time.time() + 5
        while time.time() < end and (u.IsIconic(h) or u.GetForegroundWindow() != h): time.sleep(0.1)
        if u.GetForegroundWindow() != h: fail('alt+tab back did not return to the game')
        log('alt+tab back')
        f0, end = frames(), time.time() + 5
        while time.time() < end and frames() - f0 < 30: time.sleep(0.1)
        if frames() - f0 < 30: fail('the game does not render after the reset')
        end = time.time() + 6                   # the textures come back a second or two after the restore
        while time.time() < end and len(log_lines_since(size, 'mirror texture')) < expected: time.sleep(0.2)
        made = log_lines_since(size, 'mirror texture')
        log(f'after the reset: {len(made)} mirror textures created ({"; ".join(made) or "none"})')
        if expected and not made: fail('no mirror textures re-created (no device reset seen?)')
        time.sleep(1.0)
        after = front_buffer_mean(g)
        log(f'front buffer brightness {after:.1f} after the reset')
        if after < before / 3: fail('the screen is (nearly) black after the reset')
        if a.shot:
            shot = a.shot.replace('.png', '_reset.png')
            g.screenshot(shot, max_w=1920)
            log(f'screenshot {shot}')
    log('ok')


if __name__ == '__main__':
    main()
