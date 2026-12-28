#!/usr/bin/env python3
"""Test common/offgrid_simulation.h against a pretend inverter, without ESPHome.  Needs g++.

    python3 tools/test_offgrid_simulation.py

The main test plays a whole test, from switching it on to HF1 being back, and cuts the dongle's power before every
single flash write, Modbus write and read of it, then once more in what follows.  Whatever happens, HF1 has to end at its
original value, with nothing left in flash.
"""

import pathlib
import subprocess
import sys
import tempfile

HEADER = pathlib.Path(__file__).resolve().parent.parent / "common" / "offgrid_simulation.h"
CODE = r"""
#include "%s"
#include <cstdlib>
#include <memory>
#include <random>
#include <string>
#include <vector>
using Sim = lxp::OffgridSimulation;
int checks = 0;
std::string context;
#define CHECK(x) do { checks++; if (!(x)) { printf("FAILED line %%d: %%s [%%s]\n", __LINE__, #x, context.c_str()); exit(1); } } while (0)

struct PowerCut {};

// The inverter, the dongle's flash, and the dongle, which can lose power at any step.
struct World {
  uint16_t lf1 = 5850, hf1 = 6120;
  Sim::Record flash{};
  bool answers = true, flash_works = true, refuses = false;
  uint32_t now;
  int steps = 0, cut_at = -1, second_cut = -1, writes = 0;
  bool reading = false;
  std::string last;
  std::unique_ptr<Sim> sim;

  explicit World(uint32_t start = 1000) : now(start) { boot(); }
  void step() {
    const int n = steps++;
    if (n == cut_at || n == second_cut) throw PowerCut();
  }
  void boot() {
    reading = false;
    now += 20000;
    sim = std::make_unique<Sim>();
    sim->read = [this] { step(); reading = true; };
    sim->write = [this](uint16_t v) {
      step();
      writes++;
      CHECK(!sim->blocks(43, v));  // our own writes pass the veto
      // Never touch the inverter without its original value in flash.
      CHECK(!flash_works || (flash.phase != Sim::IDLE && flash.original == 6120));
      if (answers && !refuses) hf1 = v;
      step();  // the power fails right after the write
    };
    sim->save = [this](const Sim::Record &r) {
      step();
      if (!flash_works) return false;
      flash = r;
      step();
      return true;
    };
    sim->log = [this](bool, const char *t) { last = t; };
    sim->setup(flash, now);
  }
  template<typename F> void guarded(F f) {
    try { f(); } catch (PowerCut &) { reboot(); }
  }
  void reboot() {
    try { boot(); } catch (PowerCut &) { reboot(); }
  }
  void second() {
    now += 1000;
    guarded([&] {
      if (reading) { reading = false; if (answers) sim->on_read(lf1, hf1, now); }
      sim->tick(now);
    });
  }
  void run(int seconds, int keepalive_every = 0) {
    for (int i = 1; i <= seconds; i++) {
      second();
      if (keepalive_every && i %% keepalive_every == 0) guarded([&] { sim->keepalive(now); });
    }
  }
  void on() { guarded([&] { sim->start(now); }); }
  void off() { guarded([&] { sim->stop(now); }); }
  bool clean() { return hf1 == 6120 && lf1 == 5850 && flash.phase == Sim::IDLE && !sim->is_on() && sim->record().phase == Sim::IDLE; }
};

int main() {
  { context = "normal test";
    World w; w.run(5); w.on(); CHECK(w.sim->is_on());
    w.run(30, 10); CHECK(w.hf1 == 5849); CHECK(w.flash.original == 6120);
    w.run(7200, 60); CHECK(w.hf1 == 5849); CHECK(w.sim->is_on()); CHECK(w.writes == 1);
    w.off(); CHECK(!w.sim->is_on()); w.run(60); CHECK(w.clean()); }
  { context = "keepalive lost";
    World w; w.on(); w.run(590); CHECK(w.hf1 == 5849); w.run(80); CHECK(w.clean()); }
  { context = "keepalive never starts a test";
    World w; w.run(3600, 60); CHECK(w.clean()); CHECK(w.writes == 0);
    w.on(); w.run(30); w.off(); w.run(3600, 60); CHECK(w.clean()); }
  { context = "the clock wraps around";
    World w(0xFFFFFFFFu - 200000u); w.on(); w.run(1200, 60); CHECK(w.hf1 == 5849); w.run(700); CHECK(w.clean()); }
  { context = "limits it can't start from";
    for (auto p : std::vector<std::pair<int, int>>{{5001, 6120}, {4500, 6500}, {6000, 6120}, {5850, 6000}, {5850, 5849}, {5850, 6701}, {0, 0}, {65535, 65535}}) {
      World w; w.lf1 = p.first; w.hf1 = p.second; w.on(); w.run(60, 10);
      CHECK(!w.sim->is_on()); CHECK(w.writes == 0); CHECK(w.flash.phase == Sim::IDLE); CHECK(w.hf1 == p.second); } }
  { context = "the lowest and highest LF1";
    for (int lf1 : {5002, 5700, 5740, 5820, 5850, 5920, 5999}) {
      World w; w.lf1 = lf1; w.on(); w.run(30); CHECK(w.hf1 == lf1 - 1); w.off(); w.run(60); CHECK(w.hf1 == 6120); } }
  { context = "crossed limits without a record are reported";
    World w; w.hf1 = 5849; w.run(30); CHECK(w.last.find("by hand") != std::string::npos); CHECK(w.writes == 0); }
  { context = "no answer at the start";
    World w; w.answers = false; w.on(); w.run(40); CHECK(!w.sim->is_on()); w.answers = true; w.run(60); CHECK(w.clean()); CHECK(w.writes == 0); }
  { context = "flash fails at the start";
    World w; w.flash_works = false; w.on(); w.run(60); CHECK(w.clean()); CHECK(w.writes == 0); }
  { context = "flash fails later";
    World w; w.on(); w.run(30); w.flash_works = false; w.off(); w.run(60); CHECK(w.hf1 == 6120); w.flash_works = true; w.run(60); CHECK(w.clean()); }
  { context = "the inverter refuses the value";
    World w; w.refuses = true; w.on(); w.run(180, 10); CHECK(w.clean()); }
  { context = "the inverter is gone for a day while restoring";
    World w; w.on(); w.run(30); w.answers = false; w.off(); w.run(86400); CHECK(w.flash.phase == Sim::RESTORING); w.answers = true; w.run(60); CHECK(w.clean()); }
  { context = "HF1 changed by someone else";
    World w; w.on(); w.run(30, 10); w.hf1 = 6200; w.run(120, 10); CHECK(w.hf1 == 6200); CHECK(w.flash.phase == Sim::IDLE); CHECK(!w.sim->is_on()); }
  { context = "off and on again at once";
    World w; w.on(); w.run(30); w.off(); w.on(); CHECK(!w.sim->is_on()); w.run(60); CHECK(w.clean()); w.on(); w.run(30); CHECK(w.hf1 == 5849); }
  { context = "off before the first read";
    World w; w.on(); w.off(); w.run(60); CHECK(w.clean()); CHECK(w.writes == 0); }
  { context = "writes blocked during a test";
    World w; CHECK(!w.sim->blocks(42, 1)); CHECK(!w.sim->blocks(43, 1)); w.on(); w.run(30);
    CHECK(w.sim->blocks(42, 5850)); CHECK(w.sim->blocks(43, 6120)); CHECK(w.sim->blocks(47, 6200)); CHECK(!w.sim->blocks(12, 1)); }
  { context = "a reboot, then keepalives";
    World w; w.on(); w.run(30); w.reboot(); CHECK(w.sim->is_on()); w.run(3600, 60); CHECK(w.hf1 == 5849); CHECK(w.flash.boots == 0); w.off(); w.run(60); CHECK(w.clean()); }
  { context = "a reboot, no keepalive";
    World w; w.on(); w.run(30); w.reboot(); w.run(680); CHECK(w.clean()); }
  { context = "rebooting every few minutes";
    World w; w.on(); w.run(30); for (int i = 0; i < 3; i++) { w.run(300); w.reboot(); } w.run(60); CHECK(w.clean()); }

  // The power fails at every step, and then at every step of what follows.
  int points = 0;
  for (bool keepalives : {false, true})
    for (int first = 0;; first++) {
      bool reached = false;
      for (int second = first; second < first + 40; second++) {
        World w; w.run(5);
        context = "power cut at step " + std::to_string(first) + ", then " + std::to_string(second) + (keepalives ? ", keepalives" : "");
        w.cut_at = w.steps + first; w.second_cut = second == first ? -1 : w.steps + second;
        w.on(); w.run(90, keepalives ? 10 : 0); w.off(); w.run(30);
        // The keepalives stop.  A cut just before "off" is in flash gives the test 10 more minutes, here twice at most.
        w.run(2000);
        reached = w.steps > w.cut_at;
        CHECK(w.clean());
        points++;
      }
      if (!reached) break;
    }

  // And anything at random, for a while.
  std::mt19937 random(1);
  for (int n = 0; n < 3000; n++) {
    context = "random run " + std::to_string(n);
    World w; w.run(5);
    for (int i = 0; i < 40; i++) {
      switch (random() %% 7) {
        case 0: w.on(); break;
        case 1: w.off(); break;
        case 2: w.reboot(); break;
        case 3: w.answers = random() %% 2; break;
        case 4: w.cut_at = w.steps + random() %% 6; break;
        case 5: w.guarded([&] { w.sim->keepalive(w.now); }); break;
        default: break;
      }
      w.run(random() %% 100);
      CHECK(w.hf1 == 6120 || (w.hf1 == 5849 && w.flash.phase != Sim::IDLE && w.flash.original == 6120));
    }
    w.answers = true; w.cut_at = -1; w.run(1400);
    CHECK(w.clean());
  }
  printf("OK: %%d checks, %%d power cuts\n", checks, points);
}
"""

with tempfile.TemporaryDirectory() as tmp:
    source, program = pathlib.Path(tmp, "test.cpp"), pathlib.Path(tmp, "test")
    source.write_text(CODE % HEADER)
    build = ["g++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined", "-o", program, source]
    sys.exit(subprocess.run(build).returncode or subprocess.run([program]).returncode)
