# High-rated fields that aren't published

Rule 3 of [MAPPING.md](MAPPING.md) lets a field into Home Assistant when a model rates it high or very
high.  These pass and still aren't there, or not under that name.  lxp-firmware prints the list:

```bash
python3 tools/dongle_data.py --esphome ../lxp-esphome
```

A *rated high but isn't published* line that isn't explained here is new and needs a decision.  Last
checked against lxp-firmware `c062d12`.

## Waiting for the owner

None.  The owner published every field that was here.

## Left out on purpose

| field | register | models | why |
|---|---|---|---|
| `GridVoltLimit…Time`, `GridFreqLimit…Time`, `TriptimeUnit` | HR 31-53, 179 bit 5 | GridBOSS | The trip times of the grid protection. Its voltage and frequency limits are only medium |
| `SmartPort1Mode` to `4` | HR 20 | GridBOSS | Shown as *Mode* on each port, never written (rule 24) |
| `SmartPortMode_input`, `SmartPortMode_alias`, `BusbarRating_alias` | IR 131, HR 2002, HR 2099 | GridBOSS | Repeat HR 20 and HR 321 |
| `Fpll` | IR 128 | GridBOSS | What its own sampling is locked to. Never 0, so it looks like a grid that isn't there. IR 129 and 130 are the real ones |
| `SmartLoadBySOCVolt`, `SmartLoadByTimeAndSOCVolt` | HR 2101 bits 1-8 | GridBOSS | What each port's smart load goes by. The GridBOSS can't answer a standard Modbus read of HR 2101: it sends other data, without an error. Changing one port would overwrite the other ports and the busbar protection. Removed in 1.12 (lxp-firmware docs/31 Q80) |
| `SmartLoadT…`, `ACCoupleT…` | HR 270-317 | GridBOSS | There as times, one per hour and minute pair (rule 14) |
| `ComAddr` | HR 15 | 18kPV | Changing it cuts the dongle off (rule 3b) |
| `EPSVoltSet_copy` | HR 231 | 18kPV | Repeats HR 90 (rule 4a) |
| `BMSFWUpdateState` | IR 105 bits 0-1 | 18kPV | Only says something during a battery firmware update |
| `SerialNumber` | IR 115 | all | The same serial number as HR 2-6 |
| `GenVoltMirror` | IR 13 | 12000XP, 6000XP | The same RAM as `GenVolt`, IR 121 (rule 4a) |
| `BatCapacityMirror` | HR 204 | 12000XP, 6000XP | Repeats `BatteryCapacity`, HR 147 (rule 4a) |
| `ACCoupleActive` | IR 77 bit 2 | 18kPV | Repeats the *AC couple* switch, HR 179 bit 11 (rule 4a) |
| `GridDefaultSel` | HR 0 bits 0-4 | 18kPV | *Grid regulation profile* (HR 203) sets it |
| `PowerRatingCode`, `ModelHigh_b3` | HR 0 bits 5-7, HR 1 bit 3 | 12000XP, 18kPV, XR 60 | Factory settings, seen as part of *Model* |
| `SlaveVer` | HR 9 low byte | 6000XP | The redundant CPU's version, left out of *Firmware version* |
| `LeadAcidCapacity` | HR 0 bits 10-14 | 18kPV | The inverter sets it itself from *Battery capacity (lead-acid)*, HR 204 (rule 4a) |

## Published another way

| field | register | published as |
|---|---|---|
| `ModelLow`, `ModelHigh` | HR 0, HR 1 | *Model* |
| `FWCode`, `ComVer`, `CntlVer` | HR 7-10 | *Firmware version* |
| `Time_*` | HR 12-14 | Only written, by the clock sync and *Force sync time* |
| `…Hour`, `…Minute` | HR 68-73, 76-81, 84-89, 152-157, 209-212, 256-259, 269-274, 370-375 | One time entity for each pair (rule 14) |
| `ResetSetting_InvReboot`, `ResetSetting_AlltoDefault` | HR 11 bits 7 and 1 | *Restart inverter*, *Reset all settings to default*; on the GridBOSS a button, as HR 11 isn't read there |
| `BatStatus_INV` | IR 95 | *Battery charge allowed*, *Battery discharge allowed* and *Battery requests charge*. The 6000XP has only the last two, and the 12000XP also the raw word |
| `AFCIAlarmClr` | HR 179 bit 2 | *Clear PV arc fault* |
| `CTSampleRatio_high` | HR 110 bits 12-13 | *CT ratio*, together with bits 5-6 |
| `Pack…` | IR 5000-5119 | The battery packs' own devices (rule 3a) |
| `ClearFunction` | HR 114 | *Clear parallel fault*, a button (18kPV) |
| `ShedPriority` | HR 2103 | *Smart load shedding order*, written only: a standard read of HR 2101-2107 fails (GridBOSS) |
| `FaultHist…`, `WarnHist…` | IR 400-519, 1000-1119 | *Fault history* and *Warning history*, a list each, and the latest entry (12000XP, 6000XP) |
| `Week…` | HR 500-723 | *Weekly …*: the chosen day of *Weekly schedule day*, from their own controller (18kPV) |
| `MeterCTAmps`, `MeterCTDirection` | HR 248-251 | *Grid meter CT …*, read by *Grid meter CT read* and written all four at once (18kPV) |
