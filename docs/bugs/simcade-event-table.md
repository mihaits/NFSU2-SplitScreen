# Pedal retarget missed with NFSU2Simcade loaded: the event table had moved
Status:       fixed 2026-12-02 (commit e23cfed): the plugin finds the event-record table through its lookup.
Report:       found while adding the showroom orbit records, with NFSU2Simcade.asi installed. No user report.
Repro:        NFSU2Simcade.asi in `scripts/`, boot to the main menu, read the table base at 0x572149 (imm32 of
              `mov eax, 0x7FDD10` in 0x572120) and the count at 0x7FE770: base outside the game, count 84. Records
              0x93/0x96 there read bit 0x58 (+0x13) with mode 1/2; the copy at 0x7FDD10 had the retargeted records.
Area:         [input.md](../input.md) "Analog bytes", "Event records".

## Cause
The game looks event records up only in 0x572120, which takes the base from its own `mov eax, imm32` and the count from
0x7FE770. NFSU2Simcade loads first (plugins load alphabetically), copies the 83 records to its own memory, appends
event 0x9F and points the lookup at the copy. `RetargetPedalEvents` then edited the original table at 0x7FDD10, which
nothing reads anymore. So the copy's THROTTLE/BRAKE_ANALOG_ALTERNATE records (0x93/0x96) still read +0x13, the steering
stick's Y, as a pedal (mode 1 below 0x40, mode 2 above 0xBF).

## Fix
`EventRecords` reads the base and count the lookup uses (checking the `mov eax` opcode and 83 ≤ count ≤ 1024), and
`EventRecord`, the pedal retarget and `AddOrbitEvents` work on that table. A plugin that edits records has to do the
same, and one that moves the table has to copy the records already there, as Simcade does.

## Verified (2026-12-02)
- Live with Simcade: records 0x93/0x96 in the table the lookup uses read +0x10/+0x11 in mode 0; the orbit records are
  appended after Simcade's 0x9F (count 86).
- `pedal_check.py`: every player's car pedals follow the trigger pulls in a 3P race.
