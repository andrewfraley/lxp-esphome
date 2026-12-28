#pragma once
// The logic behind experimental_offgrid_simulation.yaml: make the inverter leave a good grid, and always put the setting
// back.  Nothing here needs ESPHome, so tools/test_offgrid_simulation.py can run it against a pretend inverter, with the
// power failing at every step.
//
// How it works (lxp-firmware/docs/79-simulating-a-grid-outage.md): the inverter accepts a grid between LF1 (HR 42) and
// HF1 (HR 43).  With HF1 0.01 Hz under LF1 no frequency fits, so it leaves the grid.  Its own output isn't changed.
//
// The rules that keep it safe:
// - HF1's original value is in flash before the inverter is touched, and is only forgotten once the inverter
//   has been seen without our value.
// - HF1 is only restored if it still has our value.  Anything else was set by someone else, and stays.
// - Without a keepalive for LEASE_MS the test ends, also after a reboot.

#include <cstdint>
#include <cstdio>
#include <functional>

namespace lxp {

class OffgridSimulation {
 public:
  enum Phase : uint8_t { IDLE = 0, RUNNING = 1, RESTORING = 2 };

  /// What is kept in flash.  A change here needs a new preference key in the YAML.
  struct Record {
    uint8_t phase;
    uint8_t boots;      // reboots since the last keepalive
    uint16_t original;  // HF1 before the test, 0.01 Hz
    uint16_t test;      // HF1 during the test, 0.01 Hz
  };

  static constexpr uint32_t LEASE_MS = 10 * 60 * 1000;
  static constexpr uint32_t START_TIMEOUT_MS = 30 * 1000;
  static constexpr uint32_t READ_MS = 10 * 1000;       // while something still has to change
  static constexpr uint32_t WATCH_MS = 60 * 1000;      // while the test runs
  static constexpr uint8_t MAX_BOOTS = 3;
  static constexpr uint8_t MAX_WRITES = 6;
  static constexpr uint8_t CLEAN_READS = 2;

  // Set these before setup().
  std::function<void()> read;                                   // read HR 42 and 43, then call on_read()
  std::function<void(uint16_t)> write;                          // write HR 43
  std::function<bool(const Record &)> save;                     // true once it is in flash
  std::function<void(bool warning, const char *text)> log;

  bool is_ready() const { return this->ready_; }
  /// What the switch shows.
  bool is_on() const { return this->starting_ || this->record_.phase == RUNNING; }
  const Record &record() const { return this->record_; }

  /// Once, at boot, with what was in flash, or a zeroed record.
  void setup(const Record &record, uint32_t now) {
    this->ready_ = true;
    this->record_ = record;
    if (record.phase == RUNNING) {
      this->lease_ = now;
      this->record_.boots++;
      this->say(true, "Rebooted during the test: waiting for a keepalive (HF1 was %u, test value %u)", record.original, record.test);
      if (this->record_.boots >= MAX_BOOTS)
        this->end(now, "too many reboots without a keepalive");
      else if (!this->save(this->record_))
        this->end(now, "can't write to flash");
    } else if (record.phase == RESTORING) {
      this->say(true, "Rebooted while restoring HF1 to %u: carrying on", record.original);
    } else {
      this->record_ = {};
      this->boot_check_ = true;
    }
    this->read_soon(now);
  }

  void start(uint32_t now) {
    if (!this->ready_ || this->is_on())
      return;
    if (this->record_.phase != IDLE) {
      this->say(true, "Not started: still restoring HF1 from the last test");
      return;
    }
    this->starting_ = true;
    this->started_ = now;
    this->read_soon(now);
  }

  void stop(uint32_t now) {
    if (this->starting_) {
      this->starting_ = false;
      this->say(false, "Cancelled before it began");
    } else if (this->record_.phase == RUNNING) {
      this->end(now, "switched off");
    }
  }

  /// Only keeps a running test going; it never starts one.
  void keepalive(uint32_t now) {
    if (this->record_.phase != RUNNING)
      return;
    this->lease_ = now;
    if (this->record_.boots != 0) {
      this->record_.boots = 0;
      this->save(this->record_);  // if it fails, the next boots only end the test sooner
      this->say(false, "Keepalive received after the reboot: the test goes on");
    }
  }

  /// About once a second.
  void tick(uint32_t now) {
    if (!this->ready_)
      return;
    if (this->starting_ && now - this->started_ >= START_TIMEOUT_MS) {
      this->starting_ = false;
      this->say(true, "Not started: the inverter doesn't answer");
    }
    if (this->record_.phase == RUNNING && now - this->lease_ >= LEASE_MS)
      this->end(now, "no keepalive for 10 minutes");
    const bool busy = this->starting_ || this->boot_check_ || this->record_.phase != IDLE;
    if (!busy || now - this->last_read_ < this->read_after_)
      return;
    this->last_read_ = now;
    this->read_after_ = this->record_.phase == RUNNING && this->confirmed_ ? WATCH_MS : READ_MS;
    this->read();
  }

  /// HR 42 and 43 as the inverter has them now.
  void on_read(uint16_t lf1, uint16_t hf1, uint32_t now) {
    if (this->starting_) {
      this->begin(lf1, hf1, now);
    } else if (this->record_.phase == RUNNING) {
      this->watch(hf1, now);
    } else if (this->record_.phase == RESTORING) {
      this->restore(hf1);
    } else if (this->boot_check_ && hf1 < lf1) {
      this->say(true, "HF1 (%u) is below LF1 (%u), so the inverter accepts no grid, and no test is saved here. "
                "If a test was lost, set HF1 back by hand", hf1, lf1);
    }
    this->boot_check_ = false;
  }

  /// True if a write would get in the way of the test, from Home Assistant or the web page.  Ours pass.
  bool blocks(int reg, int word) const {
    if (this->record_.phase == IDLE)
      return false;
    if (reg == 43)
      return word != (this->record_.phase == RUNNING ? this->record_.test : this->record_.original);
    return reg == 42 || reg == 47;  // HF2 (HR 47) under the original HF1 would make the inverter refuse it
  }

 protected:
  void begin(uint16_t lf1, uint16_t hf1, uint32_t now) {
    this->starting_ = false;
    // HF1 takes 50.01 Hz and up, so LF1 has to be above that.  And only a 60 Hz grid, in its normal state.
    if (lf1 < 5002 || lf1 > 5999 || hf1 <= 6000 || hf1 > 6700) {
      this->say(true, "Not started: unexpected limits, LF1 %u and HF1 %u", lf1, hf1);
      return;
    }
    const Record next{RUNNING, 0, hf1, (uint16_t) (lf1 - 1)};
    if (!this->save(next)) {
      this->say(true, "Not started: can't write to flash");
      this->save(Record{});
      return;
    }
    this->record_ = next;
    this->lease_ = now;
    this->confirmed_ = false;
    this->writes_ = 1;
    this->say(true, "Test started: HF1 from %u to %u.  The inverter leaves the grid after its HF1 trip time", hf1, next.test);
    this->write(next.test);
    this->last_read_ = now;
    this->read_after_ = READ_MS;
  }

  void watch(uint16_t hf1, uint32_t now) {
    if (hf1 == this->record_.test) {
      if (!this->confirmed_)
        this->say(false, "HF1 is %u, as the test needs", hf1);
      this->confirmed_ = true;
    } else if (this->confirmed_ || hf1 != this->record_.original) {
      this->end(now, "HF1 was changed by something else");
    } else if (this->record_.boots != 0) {
      // Rebooted before the write went out.  Go on only if someone still wants the test.
    } else if (this->writes_ >= MAX_WRITES) {
      this->end(now, "the inverter doesn't take the new HF1");
    } else {
      this->writes_++;
      this->write(this->record_.test);
    }
  }

  void end(uint32_t now, const char *why) {
    this->record_.phase = RESTORING;
    this->clean_ = 0;
    this->say(true, "Test ends: %s", why);
    if (!this->save(this->record_))
      this->say(true, "Can't write to flash: a reboot now would wait for a keepalive before it restores HF1");
    this->read_soon(now);
  }

  void restore(uint16_t hf1) {
    if (hf1 == this->record_.test) {
      this->clean_ = 0;
      this->write(this->record_.original);
      return;
    }
    // Twice, in case a write of the test value was still on its way.
    if (++this->clean_ < CLEAN_READS)
      return;
    if (!this->save(Record{})) {
      this->say(true, "HF1 is %u, but clearing the saved test failed: trying again", hf1);
      return;
    }
    if (hf1 == this->record_.original)
      this->say(true, "HF1 is back at %u.  The inverter reconnects after its grid reconnect delay", hf1);
    else
      this->say(true, "HF1 is %u, set by something else, so it stays.  Before the test it was %u", hf1, this->record_.original);
    this->record_ = {};
  }

  void read_soon(uint32_t now) {
    this->last_read_ = now;
    this->read_after_ = 0;
  }

  template<typename... Args> void say(bool warning, const char *format, Args... args) {
    char text[200];
    if constexpr (sizeof...(args) == 0)
      snprintf(text, sizeof(text), "%s", format);
    else
      snprintf(text, sizeof(text), format, args...);
    this->log(warning, text);
  }

  Record record_{};
  bool ready_{false};
  bool starting_{false};
  bool boot_check_{false};
  bool confirmed_{false};
  uint8_t writes_{0};
  uint8_t clean_{0};
  uint32_t started_{0};
  uint32_t lease_{0};
  uint32_t last_read_{0};
  uint32_t read_after_{0};
};

/// The one of this device.  Not a global in the YAML, as ESPHome declares those before it includes this file.
inline OffgridSimulation offgrid_simulation;

}  // namespace lxp
