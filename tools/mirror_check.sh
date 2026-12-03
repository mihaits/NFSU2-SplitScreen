#!/bin/sh
# Rear-view mirrors: for each player count given (default 6), a split circuit race with the players' cameras set to
# bumper / hood / chase in turn (P1 bumper, P2 hood, P3 chase, ...; ALL=1: bumper / hood only), then mirror_check.py:
# mirror state per player, screenshot build/mirror_<n>p.png and frame rate with the mirrors on and off; then a pause
# menu Restart and the state and a screenshot (mirror_<n>p_restart.png) again.
# RESET=1 also checks a device reset: WidescreenFix is set to exclusive fullscreen (WindowedMode = 0; a borderless
# window never loses its device) and the window is minimised and restored.
# The ini's ExtraPlayers, the players ini (P3-P6's cameras) and WidescreenFix's WindowedMode are restored at the end,
# also on failure.
# The game window must stay focused. About 50 s a player count.
cd "$(dirname "$0")"
INI=../../../scripts/NFSU2SplitScreen.ini
PINI=../../../scripts/NFSU2SplitScreen_Players.ini
WSF=../../../scripts/NFSUnderground2.WidescreenFix.ini
OLD_WINDOWED=$(sed -n 's/^WindowedMode = \([0-9]*\).*/\1/p' "$WSF")
OLD_EXTRA=$(sed -n 's/^ExtraPlayers = //p' "$INI" | tr -d '\r')
cp "$PINI" "$PINI.mirror_check_backup"
finish() {
    sed -i "s/^ExtraPlayers = .*/ExtraPlayers = $OLD_EXTRA/" "$INI"
    sed -i "s/^WindowedMode = [0-9]*/WindowedMode = $OLD_WINDOWED/" "$WSF"
    sh restart.sh >/dev/null 2>&1                   # a clean main menu with the players ini as it was
    mv -f "$PINI.mirror_check_backup" "$PINI"
    sh restart.sh >/dev/null 2>&1
}
trap finish EXIT
RESET_ARG=
if [ "$RESET" = 1 ]; then sed -i "s/^WindowedMode = [0-9]*/WindowedMode = 0/" "$WSF"; RESET_ARG=--reset; fi
stage() { echo "$(date +%H:%M:%S) == $1"; }
cam_of() { if [ "$ALL" = 1 ]; then echo $(( $1 % 2 )); else echo $(( $1 % 3 == 2 ? 2 : $1 % 3 )); fi; }
for n in ${@:-6}; do
    stage "${n}P: cameras"
    sed -i "s/^ExtraPlayers = .*/ExtraPlayers = $((n - 2))/" "$INI"
    for k in 3 4 5 6; do                            # settings byte 0x10 (camera) of [PlayerK]
        c=$(cam_of $((k - 1)))
        sed -i "/^\[Player$k\]/,/^\[/ s/^\(Settings=.\{32\}\)../\10$c/" "$PINI"
    done
    stage "${n}P: race"
    POKES="83AA74=$(cam_of 0) 83AA9C=$(cam_of 1)" sh go_race_nointro.sh 0 2>&1 | tail -1
    python -I -u - <<'PY' || exit 1
import sys, time
sys.path.insert(0, '.')
import trainer as t
g = t.Game()
def stage():
    p = g.u32(0x890118)
    return g.u32(p) if p else -1
end = time.time() + 20
while time.time() < end and stage() < 3: time.sleep(0.2)
if stage() < 3: sys.exit('FAIL: no race start in 20 s')
time.sleep(1.0)
PY
    stage "${n}P: check"
    python -I -u mirror_check.py --fps 4 $RESET_ARG --shot "$(pwd)/../build/mirror_${n}p.png" || exit 1
    stage "${n}P: pause menu Restart"
    python -I -u - <<'PY2' || exit 1
import sys, time
sys.path.insert(0, '.')
import trainer as t, fe
g = t.Game()
fe.press(g, 1, 'start'); time.sleep(1.5); fe.press(g, 1, 'right'); time.sleep(0.6); fe.press(g, 1, 'a', 0.3); time.sleep(1.2)
fe.press(g, 1, 'left', 0.2); time.sleep(0.6); fe.press(g, 1, 'a', 0.3)
end = time.time() + 6
while time.time() < end:
    mgr = g.u32(0x890118)
    if g.u32(0x8654A4) == 6 and mgr and g.u32(mgr) == 3: sys.exit()
    time.sleep(0.03)
sys.exit('FAIL: no countdown after restart')
PY2
    stage "${n}P: check after Restart"
    python -I -u mirror_check.py --shot "$(pwd)/../build/mirror_${n}p_restart.png" || exit 1
done
stage "done"
