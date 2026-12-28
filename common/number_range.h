#pragma once
// Numbers whose range depends on the inverter: on its rating, or on the grid it is set for.  core.yaml includes
// this, and docs/MAPPING.md (Which firmware has what) says when to use it.
//
// Every value here was found by booting the factory images with each setting and writing to them, in emulation
// (lxp-firmware/docs/78-setting-dependencies.md).  Registers are passed as the state of their hrNNN_internal copy, which
// is NAN until it has been read.

#include <cmath>
#include <cstdint>
#include "esphome/components/number/number.h"

namespace lxp {

/// The range of one number, from the first call on: a static in its lambda.
template<typename N> class Range {
 public:
  explicit Range(N *number) : number_(number), min_(number->traits.get_min_value()), max_(number->traits.get_max_value()) {}

  /// Offer the part of the YAML's range that the inverter takes.  NAN for a limit that doesn't apply or isn't
  /// known: then the YAML's stays.  Returns true if the range changed.
  bool limit(float lowest, float highest) {
    const float min = lowest > this->min_ ? lowest : this->min_;  // false for NAN
    const float max = highest < this->max_ ? highest : this->max_;
    auto &traits = this->number_->traits;
    if (std::fabs(traits.get_min_value() - min) < 0.001f && std::fabs(traits.get_max_value() - max) < 0.001f)
      return false;
    traits.set_min_value(min);
    traits.set_max_value(max);
    return true;
  }

 protected:
  N *number_;
  float min_, max_;
};

enum class Model { M12000XP, M6000XP, M18KPV, XR60 };

/// The highest value that the inverter's rating allows, in the unit of the entity (A or kW), or NAN if the rating
/// doesn't limit that register or isn't known.  The rating is a code: HR 0 bits 5-7, and HR 1 bit 8 above
/// them on the XR 60 and from FAAB-1Exx.
inline float rating_limit(Model model, int reg, float hr0, float hr1, float hr9, float hr110) {
  if (std::isnan(hr0) || std::isnan(hr1) || std::isnan(hr9))
    return NAN;
  const int firmware = (int) hr9 >> 8;
  int code = ((int) hr0 >> 5) & 7;

  if (model == Model::M12000XP || model == Model::M6000XP) {
    // In parallel, with a shared battery (HR 110 bit 3), these limits are the whole system's.
    const bool system = reg == 101 || reg == 102 || reg == 176;
    if (system && (std::isnan(hr110) || ((int) hr110 & 0x0008) != 0))
      return NAN;
    if (model == Model::M12000XP) {
      if (firmware < 0x07 || (reg != 101 && reg != 102 && reg != 168 && reg != 198))
        return NAN;
      return code == 1 ? 180 : code == 3 ? 230 : code == 5 ? 270 : 250;
    }
    const bool larger = code >= 6;
    switch (reg) {
      case 101:
      case 168:
        return larger ? 125 : 110;
      case 102:
        // One of the two ccaa-xx0Bxx builds stops at 125.
        return !larger ? 110 : firmware == 0x0B ? 125 : 140;
      case 176:
        return code == 7 ? 9.5f : code == 6 ? 9.0f : 8.0f;
    }
    return NAN;
  }

  if ((model == Model::XR60 || firmware >= 0x1E) && ((int) hr1 & 0x0100) != 0)
    code += 8;
  switch (reg) {
    case 101:
    case 102: {
      if (model != Model::M18KPV || firmware < 0x0D || firmware >= 0x1E)
        return NAN;
      static const uint8_t AMPS[8] = {104, 158, 167, 238, 208, 200, 250, 146};
      if (firmware == 0x0D && code == 3)
        return 188;
      if (firmware == 0x0D && code == 7)
        return 208;
      if (firmware < 0x13 && code == 5)
        return 229;
      return AMPS[code];
    }
    case 66:   // AC charge
    case 343:
    case 344:
    case 74:   // PV charge priority
    case 337:
    case 338:
    case 82:   // Forced discharge
    case 275:
    case 276:
      break;
    default:
      return NAN;
  }
  static const uint8_t TENTHS[8] = {50, 76, 80, 114, 100, 96, 120, 70};
  if (code < 8) {
    if (model == Model::M18KPV) {
      if (firmware < 0x0E && code == 3)
        return 9;
      if (firmware < 0x0E && code == 7)
        return 10;
      if (firmware < 0x13 && code == 5)
        return 11;
    }
    return TENTHS[code] / 10.0f;
  }
  if (model == Model::XR60) {
    switch (code) {
      case 8:
      case 12:
        return 16.5f;
      case 10:
        return firmware >= 0x07 ? 14.0f : 14.5f;
      case 11:
        return firmware >= 0x07 && reg != 66 ? 15.0f : 15.5f;
    }
    return 10;
  }
  switch (code) {
    case 8:
      return 12;
    case 10:
    case 11:
      return firmware >= 0x23 ? 12 : 10;
    case 13:
      return firmware < 0x2A ? 10.0f : reg == 82 || reg == 275 || reg == 276 ? 9.6f : 12.0f;
    case 14:
      return firmware >= 0x2A ? 6 : 10;
    case 15:
      return firmware >= 0x2A ? 12 : 10;
  }
  return 10;
}

/// The voltage between the low and the high limits of the 18kPV's grid protection.  Hardware for other countries
/// than the US (HR 1 bit 3 clear) has 230 V whatever HR 205 says.  NAN if it isn't known.
inline float grid_volts(float hr1, float hr205) {
  if (std::isnan(hr1))
    return NAN;
  if (((int) hr1 & 0x0008) == 0)
    return 230;
  if (std::isnan(hr205))
    return NAN;
  switch ((int) hr205) {
    case 0:
      return 240;
    case 1:
      return 208;
    case 5:
      return 220;
  }
  return NAN;
}

/// The same for its frequency limits.  Before FAAB-23xx they don't follow the nominal frequency (HR 91).
inline float grid_hertz(float hr9, float hr91) {
  if (std::isnan(hr9) || std::isnan(hr91) || ((int) hr9 >> 8) < 0x23)
    return NAN;
  return hr91 == 50 || hr91 == 60 ? hr91 : NAN;
}

}  // namespace lxp
