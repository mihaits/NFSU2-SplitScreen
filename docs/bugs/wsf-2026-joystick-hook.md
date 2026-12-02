# wsf-2026-joystick-hook
Status:       fixed (2026-12-02), [GitHub #10](https://github.com/mihaits/NFSU2-SplitScreen/issues/10)
Report:       0.14.1, two Xbox-style pads (GameSir T4n Lite 3537:1040, 8BitDo Ultimate 2C 2DC8:310A, read through WGI):
              the Split-Screen Game Options list is stuck at the top as if up were held; both pads join and pick cars,
              but in the race only player 1's pad works. Accelerate on B (the game's default, below). WidescreenFix asi
              of 1,146,880 bytes dated 31.01.2026; no "removed an old WidescreenFix joystick hook" line in the log
              (the repair of that version).
Repro:        WidescreenFix built from WidescreenFixesPack commit 1c7ee67f (2026-01-31, "windowed wrapper fix") with
              its default ini (`LeftStickDeadzone = 10.0`). Every time:
              - Split-Screen Game Options: PAD_UP (0x72619778) about every 100 ms, cursor on the top row
                (33 in 3 s, "list sound 0 for message 72619778" in the log).
              - 2P race: player 2's throttle doesn't follow its pad; player 1's does.
Area:         [input.md](../input.md) "Old widescreen fix builds (`JoySlotLoop`)".

## Cause
The build has the same `LeftStickDeadzone` hook as the old releases (WidescreenFix source unchanged from 2017 until
the 2026-04-13 rewrite a47d9495): it writes its resume address over the saved esi instead of the return address, so
the slot loop 0x5CFA10 stops after slot 0 and joystick slot 1 is never polled. Its injector writes `E9 rel32 90` at
0x5C882B, a jmp to a thunk outside any module, where the 2020-2023 releases wrote `E8 rel32 90`, a call into the asi.
The repair then matched only the call into a module named "WidescreenFix", so it didn't run. The current release
(2026-09-12) also writes `E9 rel32 90` there, with no bug, so no byte pattern tells them apart.

## Measured (2026-12-02)
- Built 1c7ee67f with VS2022 Build Tools 17.14 (`premake5 vs2022`, Release Windows|Win32, the CI's settings at
  the time): 1,146,880 bytes, the reporter's size. The current release is built with VS 2026 (linker 14.51) since
  premake5.bat moved to vs2026 on 2026-03-31.
- Live, Split-Screen Game Options with the build loaded: 33 PAD_UP in 3 s. Original bytes `8B F0 85 F6 7D 38` written
  back at 0x5C882B: 0 in the next 3 s.
- Live, 2P race, virtual pads 1/2, RT full: original bytes → P1 and P2 throttle 255; the build's hook bytes →
  P1 255, P2 unchanged (no input). Toggled twice, same result.
- The stuck up also breaks `go_race_nointro.sh`: the menu flow ends on the Quick Race car select.

## Ruled out
- The reporter's bindings: `SteeringStickY` writes +0x13 only from lX/Rx, and the stuck message is PAD_UP (D-pad),
  not the stick's FENG_PAD_UP_ALTERNATE.
- XtendedInput: not in the log's installed plugins for the reported run.
- Official release history: the nfsu2 release asset served 365-371 KB builds (2020-11, 2022-01, 2022-10, 2023-07)
  until at least 2026-03-23 (Wayback captures), then the 6.6 MB build. The 31.01.2026 build matches the CI artifact
  of that day's push (every push builds all fixes as an Actions artifact), not a release.
- Accelerate on B: the game's own default, not this bug. The defaults (0x5C11A0) for a device with 8 or more buttons
  put brake (action 2) on button 0 (A) and accelerate (action 1) on button 1 (B), next to the shared trigger axis
  ([input.md](../input.md) "Device records and bindings").
- Marking the slot states around the port-0 poll (0x5CFD60, first attempt): the slot loop doesn't run there, so
  neither mark was ever cleared and the check never decided.

## Fix
`JoySlotLoop` (parts/input.cpp) wraps the slot-loop call at 0x5D2C83 and decides from the symptom: slot 0 polled
and slot 1 (holding a device) not, 30 input updates in a row, puts the game's code back at 0x5C882B. Tested with the
virtual pads in three configurations, each to the Split-Screen Game Options and a 2P race:
- 2026-01-31 build: repaired ("was E9 66 7E 89 03 90, hook in unknown module"), 0 PAD_UP, P1 and P2 throttle 255.
- 2020-11 release (365 KB): repaired ("was E8 30 40 0E 59 90, hook in NFSUnderground2.WidescreenFix.asi"), 0 PAD_UP,
  P1 and P2 255.
- Current release: no repair, its hook left in place, 0 PAD_UP, P1 and P2 255.
