#pragma once
// The rule behind experimental_arc_fault_guard.yaml, with its tests: they run at every build that turns it on.

namespace lxp {

/// Whether writing word to HR reg would turn off a PV arc-fault protection that is on.  firmware is HR 9, NAN until it's
/// read.  Only a 12000XP's ceaa-07xx does that: it clears bit 12 of HR 179 on every write, whatever the write says.
///
/// word is enough to know that the protection is on: write_holding_bits has just read the register, and changes only
/// the bits of the setting.  So bit 12 is 0 if it's off, or if the edit is to turn it off, and both may go ahead.
constexpr bool arc_fault_guard_blocks(float firmware, int reg, int word) {
  if (reg != 179 || !(word & 0x1000)) return false;
  return firmware != firmware || (static_cast<int>(firmware) >> 8) == 0x07;
}

static_assert(arc_fault_guard_blocks(0x0700, 179, 0x1100));          // Generator boost, with the protection on
static_assert(arc_fault_guard_blocks(0x0742, 179, 0x1004));          // Clear PV arc fault; HR 9's low byte doesn't matter
static_assert(arc_fault_guard_blocks(0x0700, 179, 0x1000));          // turning it on, which wouldn't work
static_assert(arc_fault_guard_blocks(__builtin_nanf(""), 179, 0x1100));  // the firmware isn't known yet
static_assert(!arc_fault_guard_blocks(0x0700, 179, 0x0100));         // the protection is off, or being turned off
static_assert(!arc_fault_guard_blocks(0x0700, 110, 0x1000));         // another register
static_assert(!arc_fault_guard_blocks(0x0600, 179, 0x1100));         // older firmware keeps it
static_assert(!arc_fault_guard_blocks(0x0800, 179, 0x1100));         // newer firmware: not looked at

}  // namespace lxp
