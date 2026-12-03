# reset-black-screen-tooling
Status:       closed (2026-12-03): a test-tool artefact, not a game or plugin bug
Report:       automated mirror check, 2026-12-02: after a device reset in exclusive fullscreen (WidescreenFix
              `WindowedMode = 0`) the screen stayed black in single player; in split the 3D views came back without
              the frame-end FE pass (HUD, mirrors).
Area:         [tooling.md](../tooling.md) "Device loss / flicker log", `tools/mirror_check.py --reset`.

## Cause
The test minimised and restored the game from another process: `ShowWindow(GameFrame, SW_MINIMIZE)`, then
`SW_RESTORE` and `SetForegroundWindow`. That path leaves the picture black. The paths a player takes do not:
- Alt+Tab away and back (real keystrokes): 1P and 4P come back complete, HUD and mirrors included, mirror textures
  created again (`mirror_check.sh` with `RESET=1`).
- Win+D, then Alt+Tab back: 1P comes back complete.

- Alt+Tab away, then `trainer.focus()` back (`ShowWindow(SW_RESTORE)` + `SetForegroundWindow` from outside): 1P
  comes back complete. So the scripted restore is fine; the step that breaks the picture is the minimise by
  `ShowWindow(SW_MINIMIZE)` from another process. Why was not followed further: no player input minimises that way
  (Win+D doesn't break it either).

Nothing else relied on it: no other tool minimises the game. The boot hang at the splash (exclusive fullscreen) and the
flicker loop (2026-10-19, device lost every ~0.5 s) involve no minimise, and their symptoms differ (a hung main thread
in the driver; a reset loop with the game in front).

## Measured
- In every case the game keeps running at 60 fps: TestCooperativeLevel goes DEVICELOST, then DEVICENOTRESET, two
  `Reset` calls from 0x5D2B04 return 0, and D3DProxyWindow is recreated (new handle).
- The black picture was real, not a capture problem: the front buffer read back with `GetFrontBufferData` (debug
  mailbox cmd 8) was black too (mean brightness 0.3 against 64 before).
- The same black picture with `NFSU2SplitScreen.asi` removed, so the plugin played no part.
- With Alt+Tab or Win+D: GameFrame is minimised (160x28) and D3DProxyWindow hidden while away; after the return both
  are visible at 1920x1080 and GameFrame is in front.

## Lesson
To reset the device from a script, send Alt+Tab keystrokes; don't minimise the window with ShowWindow. Check the
result with the front buffer (cmd 8), since window captures don't work in exclusive fullscreen.
