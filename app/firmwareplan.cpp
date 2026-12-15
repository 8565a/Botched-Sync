// zunesync — firmware restore rules. See firmwareplan.h.
// License: GPL-3.0-or-later
#include "firmwareplan.h"

#include <cctype>

namespace fwplan {
namespace {

bool allDigits(const std::string &s)
{
    if (s.empty())
        return false;
    for (char c : s)
        if (!std::isdigit(static_cast<unsigned char>(c)))
            return false;
    return true;
}

bool has(const std::vector<int> &v, int x)
{
    for (int i : v)
        if (i == x)
            return true;
    return false;
}

Boot kindOfBuild(int build, const Builds &b)
{
    if (has(b.ambiguous, build)) return Boot::Ambiguous10;
    if (has(b.test, build)) return Boot::Test;
    if (has(b.retail, build)) return Boot::Retail;
    return Boot::Unknown;
}

const char *checkerName(Boot b)
{
    switch (b) {
    case Boot::Retail: return "a retail bootloader";
    case Boot::Test: return "a TEST bootloader";
    case Boot::Ambiguous10: return "a 1.0-generation bootloader, which can be retail or TEST";
    case Boot::Unknown: break;
    }
    return "a bootloader Botched Sync can't identify";
}

std::string label(const Pick &p, const char *name)
{
    std::string s = name;
    if (p.kind == Custom)
        return s + " (your own file)";
    if (!p.version.empty())
        s += " (" + p.version + ")";
    return s;
}

} // namespace

RunningBoot runningBoot(const std::string &v, const Builds &builds)
{
    RunningBoot r;
    if (v.empty() || v.rfind("00.00.00000", 0) == 0)
        return r;                                 // recovery mode or nothing
    const auto dash = v.find('-');
    if (dash == std::string::npos)
        return r;
    const std::string tail = v.substr(dash + 1);
    if (tail.size() == 5 && allDigits(tail)) {
        r.build = std::stoi(tail);
    } else if (tail.size() == 5 && tail[2] == '.' && allDigits(tail.substr(0, 2)) && allDigits(tail.substr(3))) {
        r.build = std::stoi(tail.substr(0, 2));   // "02.04": 1.0 generation
    } else {
        return r;
    }
    r.kind = kindOfBuild(r.build, builds);
    if (r.kind == Boot::Unknown)
        r.build = 0;
    return r;
}

int bootBuild(const std::string &v)
{
    const auto dash = v.find('-');
    if (dash == std::string::npos)
        return 0;
    const std::string tail = v.substr(dash + 1);
    return tail.size() == 5 && allDigits(tail) ? std::stoi(tail) : 0;
}

Result evaluate(const Input &in)
{
    Result out;
    const bool unknownBattery = in.battery < 0 || in.battery >= 100;

    if (in.eboot.kind == None && in.nk.kind == None && in.recovery.kind == None) {
        out.refusals.push_back("Pick at least one file to install.");
        return out;
    }
    if (in.eboot.kind == Custom) {
        out.refusals.push_back("Botched Sync only installs bootloaders (eboot.bin) from the firmware list. "
                               "A bad bootloader can leave the Zune unable to start at all.");
        return out;
    }

    // The bootloader: skipped when the same build already runs.
    bool sendEboot = in.eboot.kind != None;
    const Boot ebootKind = in.eboot.kind == Test ? Boot::Test : Boot::Retail;
    if (sendEboot && in.running.build != 0 && in.running.kind != Boot::Ambiguous10
        && in.running.build == in.eboot.ebootBuild) {
        sendEboot = false;
        out.notes.push_back("eboot.bin isn't sent: the Zune already runs that bootloader (build "
                            + std::to_string(in.running.build) + ").");
    }

    // Who checks nk.bin and recovery.bin at the next restart.
    const Boot checker = sendEboot ? ebootKind : in.running.kind;
    auto checkFile = [&](const Pick &p, const char *name) {
        if (p.kind == Test) {
            if (checker == Boot::Retail)
                out.refusals.push_back(label(p, name) + " is a TEST build, and the Zune would check it with a retail "
                                       "bootloader. That bootloader would reject it, clear the system area (settings, "
                                       "not your music) and start in recovery mode. Add the TEST eboot.bin of the same "
                                       "version, or pick a retail version.");
            else if (checker != Boot::Test)
                out.confirmations.push_back(label(p, name) + " is a TEST build, and the Zune runs "
                                            + std::string(checkerName(checker)) + ". A retail bootloader rejects it, "
                                            "clears the system area (not your music) and starts in recovery mode. "
                                            "Go ahead only if you know this Zune has a TEST bootloader.");
        } else if (p.kind == Custom) {
            if (checker == Boot::Retail)
                out.refusals.push_back("Custom firmware can't start on this Zune: it has a retail bootloader, which "
                                       "only starts Microsoft's own firmware. It would reject " + std::string(name)
                                       + ", clear the system area and start in recovery mode. Custom firmware needs a "
                                       "TEST bootloader first (a test build with \"replace the bootloader\").");
            else if (checker == Boot::Test)
                out.confirmations.push_back("You're installing your own " + std::string(name)
                                            + ". The TEST bootloader will start it, so what it does is up to that "
                                            "firmware. If it doesn't start, restore the official firmware from "
                                            "recovery mode.");
            else
                out.confirmations.push_back("You're installing your own " + std::string(name) + ", and the Zune runs "
                                            + std::string(checkerName(checker)) + ". Only a TEST bootloader starts "
                                            "custom firmware; a retail one rejects it, clears the system area (not "
                                            "your music) and starts in recovery mode.");
        }
    };
    checkFile(in.nk, "nk.bin");
    checkFile(in.recovery, "recovery.bin");

    if (sendEboot) {
        // A retail bootloader must come with a retail recovery image unless the
        // Zune already runs a retail one: a TEST recovery image left in flash
        // can't be started by it, and the Zune could restart in a loop.
        if (ebootKind == Boot::Retail && in.running.kind != Boot::Retail) {
            if (in.recovery.kind == Custom)
                out.confirmations.push_back("A retail bootloader is going in next to your own recovery.bin. If that "
                                            "file isn't a working retail recovery image, the Zune can end up "
                                            "restarting in a loop.");
            else if (in.recovery.kind != Retail)
                out.refusals.push_back("A retail eboot.bin has to go in together with a retail recovery.bin here: "
                                       "the Zune runs " + std::string(checkerName(in.running.kind)) + ", and if its "
                                       "recovery image is a TEST build the new bootloader couldn't start it. Tick "
                                       "\"also reinstall recovery.bin\".");
            else if (in.running.kind == Boot::Test)
                out.confirmations.push_back("This replaces the Zune's TEST bootloader with a retail one, so custom "
                                            "firmware won't start on it any more. If the recovery image can't be "
                                            "written between the two restarts this takes, the Zune can restart in a "
                                            "loop. Safer: install nk.bin and recovery.bin first, check the Zune "
                                            "starts, then the bootloader with recovery.bin.");
        }
        if (ebootKind == Boot::Test && in.running.kind != Boot::Test)
            out.confirmations.push_back("This installs a TEST bootloader. It starts TEST builds and custom firmware "
                                        "(that's what custom firmware needs), but Microsoft's retail updates may not "
                                        "behave the same on it. You can go back to a retail bootloader later.");
        out.confirmations.push_back("This rewrites the Zune's only bootloader. If the power or the cable is lost "
                                    "while it's written, the Zune may not start at all, not even in recovery mode, "
                                    "and would need a hardware fix. Keep it plugged in and charged.");
        if (!unknownBattery && in.battery < 50)
            out.refusals.push_back("The battery is at " + std::to_string(in.battery)
                                   + "%. Replacing the bootloader needs at least 50%. Let it charge first.");
    }
    if (!unknownBattery && in.battery < 30)
        out.refusals.push_back("The battery is at " + std::to_string(in.battery)
                               + "%. Let it charge to at least 30% first (it charges while plugged in).");

    if (sendEboot)
        out.send.push_back("eboot.bin");
    if (in.nk.kind != None)
        out.send.push_back("nk.bin");
    if (in.recovery.kind != None)
        out.send.push_back("recovery.bin");
    if (out.send.empty())
        out.refusals.push_back("Nothing to install.");
    return out;
}

} // namespace fwplan
