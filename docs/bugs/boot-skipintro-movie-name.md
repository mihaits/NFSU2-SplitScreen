# Boot crash: WidescreenFix SkipIntro passes a pointer as the movie name (0x6F7429)
Status:       cause found, in WidescreenFix; no change in this mod.
Report:       found 2026-12-31 during automated boots of 0.15.0: the game stopped about 1 s after load.
Repro:        `SkipIntro = 1` in `NFSUnderground2.WidescreenFix.ini`, on a boot where WidescreenFix loads at an address
              that puts a `:` (0x3A) in the pointer below. Windows tends to reuse the address, so the crashes come in
              streaks.
Workaround:   `SkipIntro = 0` (WidescreenFix ships with 1).
Cause:
- WidescreenFix (Misc.ixx) replaces the movie name operands (0x4A888B, 0x4A895B, ...) with `&SkipThis`, the address of
  its `const char*`, not the string. The game reads the pointer's own bytes as text, followed by the string after it.
- At WidescreenFix base 0x58280000 the pointer is 0x583A048C, so the path is `MOVIES\<8C><04>:XSkipThis.vp6`. The file
  layer (0x6F78DC) takes what is before `:` as a device name, finds none and returns null; 0x6F7429 reads null + 4.
  With other addresses the name is just a file that doesn't exist, and the movie is skipped as meant.
- FusionFix's source still has it (`master` c423266a5b, 2026-12-31: Misc.ixx, the same four `&SkipThis` writes, with
  `MAIN.SkipIntro` on by default). Read, not run. The fix is `SkipThis` instead of `&SkipThis`. Reported 2026-12-31:
  https://github.com/ThirteenAG/WidescreenFixesPack/issues/2836.
Evidence (2026-12-31):
- The path was read from the stack in 13 of 13 minidumps, all the same bytes. Stack: 0x566273 (movie object) ->
  0x6F909D -> 0x6F87FB -> 0x6F7B60 -> 0x6F819C -> 0x6F7429.
- At base 0x58280000: `SkipIntro = 1` crashed 5 of 5, `SkipIntro = 0` booted 5 of 5.
- Swapping that one byte in memory at startup (byte 2 of the name, through the operand at 0x4A888B) decides it: without
  this mod, 0x7C -> 0x3A crashed 3 of 3 at the same address (Windows event log: speed2.exe + 0x2F7429), and writing 0x7C
  back over itself booted 2 of 2. With this mod, at the crashing address, 0x3A -> 0x7C booted (1 boot; Windows then
  picked another address, byte 0xA3, and the 4 boots after it were fine, 2 of them with the byte left alone).
- No crash report from before 2026-12-31 has this address (15 other crashes since 2026-10-30).
- The nine good matrix boots of 2026-12-30 had WidescreenFix at other addresses.
Ruled out:
- This mod's code as the cause: nothing of it is on the stack, and the garbled name is there without it too. It only
  moves the address, as any other plugin can: on the same day WidescreenFix loaded at 0x586A0000 without this mod (byte
  0x7C, 4 of 4 boots fine) and at 0x58280000 with it (byte 0x3A, 3 of 3 crashed).
Not the same as the boot crash at 0x4405A9, which is in the audio code.
