// zunesync — which firmware files a Zune 30 restore may send, and what to
// tell the user first. Plain C++ (no Qt) so it can be tested on its own.
//
// The Zune's bootloader checks nk.bin and recovery.bin at the next restart. A
// retail bootloader starts only Microsoft's retail files: anything else (a
// TEST build, or custom firmware such as a future Rockbox port) is rejected,
// the system area is cleared (settings reset, music kept) and the Zune starts
// in recovery mode. A TEST bootloader starts TEST and custom files. The rules
// follow ZuneFirmwareTransfer's staging gate (stage_gate.cpp, MIT).
// License: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

namespace fwplan {

enum class Boot { Retail, Test, Ambiguous10, Unknown };

struct RunningBoot {
    Boot kind = Boot::Unknown;
    int build = 0;              // the build number the bootloader reports, 0 if none
};

// From the Zune's DeviceVersion, e.g. "03.30.00039.00-00435" (retail build 435).
// A 1.0-generation one ends in a pair ("-02.04"), which retail and TEST both
// report. Recovery mode ("00.00.00000.00-00.00") tells nothing.
RunningBoot runningBoot(const std::string &deviceVersion);

enum Kind { None = 0, Retail = 1, Test = 2, Custom = 3 };

struct Pick {
    int kind = None;
    int ebootBuild = 0;         // eboot.bin only: the catalog build it installs
    std::string version;        // catalog version, "" for custom
};

struct Input {
    RunningBoot running;
    bool recoveryMode = false;
    int battery = -1;           // percent; -1 or 100 = unknown (the Zune reports 100 when it can't tell)
    Pick eboot, nk, recovery;
};

struct Result {
    std::vector<std::string> send;            // file names, in staging order
    std::vector<std::string> refusals;        // any of these: nothing is sent
    std::vector<std::string> confirmations;   // the user must accept each
    std::vector<std::string> notes;           // for information
    bool ok() const { return refusals.empty() && !send.empty(); }
};

Result evaluate(const Input &in);

} // namespace fwplan
