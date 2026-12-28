#pragma once
// The fault and warning history of the 12000XP and 6000XP (IR 400-519, 1000-1119): 20 entries of 6 registers,
// newest first.  Each is the time it started, packed as HR 12-14, then the bit number, then two spare words.
// event_history.yaml calls this with the 240 bytes of one list.

#include <cstdio>
#include <span>
#include <string>
#include "esphome/components/text_sensor/text_sensor.h"

/// Publish the list (cut at the last whole entry within 255 characters) and its newest entry.
inline void lxp_event_history(std::span<const uint8_t> data, char letter, esphome::text_sensor::TextSensor *list,
                              esphome::text_sensor::TextSensor *latest) {
  auto word = [&](size_t i) -> unsigned { return i * 2 + 1 < data.size() ? (data[i * 2] << 8) | data[i * 2 + 1] : 0; };
  std::string all, first;
  for (size_t e = 0; e < 20; e++) {
    const unsigned t1 = word(e * 6), t2 = word(e * 6 + 1), t3 = word(e * 6 + 2), code = word(e * 6 + 3);
    if (t1 == 0 && t2 == 0 && t3 == 0)
      continue;  // empty: code 0 is a real code, so only the time tells
    char buf[40];
    snprintf(buf, sizeof(buf), "%c%03u 20%02u-%02u-%02u %02u:%02u:%02u", letter, code, t1 & 0xFF, t1 >> 8, t2 & 0xFF,
             t2 >> 8, t3 & 0xFF, t3 >> 8);
    if (first.empty())
      first = buf;
    const std::string next = all.empty() ? std::string(buf) : all + ", " + buf;
    if (next.size() > 250) {  // keeps room for ", …" (5 bytes) within 255
      all += ", …";
      break;
    }
    all = next;
  }
  list->publish_state(all.empty() ? "None" : all);
  latest->publish_state(first.empty() ? "None" : first);
}
