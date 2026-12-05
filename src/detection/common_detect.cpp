// Platform-agnostic detectors shared by Android(Termux) and Linux.
// All reads are bounded; every function never throws and fills its
// disjoint FFContext field.
#include "platform.hpp"
#include <sys/utsname.h>
#include <sys/statvfs.h>
#if defined(__linux__)
#include <sys/sysinfo.h>
#endif
#include <ctime>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>

namespace plf {

// Divisor that converts a KiB value (as reported by /proc/meminfo) to GiB:
// 1024 KiB/MiB * 1024 MiB/GiB.
constexpr double KIB_PER_GIB = 1048576.0;

// ---- CPU ----
void detectCpu(FFContext& ctx) {
    auto cpu = readTextFile("/proc/cpuinfo");
    if (!cpu) { ctx.cpuLine = std::unexpected(Error{"cpuinfo unavailable"}); return; }
    std::string name;
    int cores = 0;
    std::string line;
    std::size_t pos = 0;
    while (pos < cpu->size()) {
        std::size_t eol = cpu->find('\n', pos);
        if (eol == std::string::npos) eol = cpu->size();
        line = cpu->substr(pos, eol - pos);
        pos = eol + 1;
        // arm64: "Processor  : ..." / x86: "model name\t: ..." / "Hardware\t:"
        if (name.empty()) {
            const char* keys[] = { "model name", "Hardware", "Processor", nullptr };
            for (const char** k = keys; *k; ++k) {
                auto t = line.find(*k);
                if (t != std::string::npos) {
                    auto c = line.find(':', t);
                    if (c != std::string::npos) {
                        name = trimVal(line.substr(c + 1)).value_or("");
                        break;
                    }
                }
            }
        }
        if (line.rfind("processor", 0) == 0) ++cores;
    }
    if (name.empty()) name = "unknown CPU";
    if (cores <= 0) {
        const char* const nprocArgv[] = { "nproc", nullptr };
        auto nprocRes = execCapture(nprocArgv, 64);
        cores = nprocRes ? std::atoi(nprocRes->c_str()) : 0;
        if (cores <= 0) cores = 1;
    }
    char out[288];
    std::snprintf(out, sizeof out, "%s (%d cores)", name.c_str(), cores);
    ctx.cpuLine = std::string{out};
}

// ---- Memory ----
void detectMemory(FFContext& ctx) {
    auto mem = readTextFile("/proc/meminfo");
    if (!mem) { ctx.memLine = std::unexpected(Error{"meminfo unavailable"}); return; }
    auto fieldKiB = [&](std::string_view key) -> uint64_t {
        std::size_t pos = mem->find(key);
        if (pos == std::string::npos) return 0;
        auto colon = mem->find(':', pos);
        if (colon == std::string::npos) return 0;
        std::size_t end = mem->find_first_not_of(" \t", colon + 1);
        if (end == std::string::npos) return 0;
        std::size_t stop = mem->find_first_not_of("0123456789", end);
        if (stop == std::string::npos) stop = mem->size();
        return std::strtoull(mem->substr(end, stop - end).c_str(), nullptr, 10);
    };
    uint64_t total = fieldKiB("MemTotal:");
    // MemAvailable is absent on kernels < 3.14; fall back to MemFree rather
    // than reporting all of RAM as used. Presence is checked explicitly so a
    // genuine 0 KiB available reading is not mistaken for "missing".
    uint64_t avail = mem->find("MemAvailable:") != std::string::npos ? fieldKiB("MemAvailable:") : fieldKiB("MemFree:");
    if (total == 0) { ctx.memLine = std::unexpected(Error{"MemTotal missing"}); return; }
    uint64_t used = avail < total ? total - avail : 0;
    char out[160];
    std::snprintf(out, sizeof out, "%.1f GiB used / %.1f GiB",
                  used  / KIB_PER_GIB, total / KIB_PER_GIB);
    ctx.memLine = std::string{out};
}

// ---- Swap ----
void detectSwap(FFContext& ctx) {
    auto mem = readTextFile("/proc/meminfo");
    if (!mem) { ctx.swapLine = std::unexpected(Error{"meminfo unavailable"}); return; }
    auto fieldKiB = [&](std::string_view key) -> uint64_t {
        std::size_t pos = mem->find(key);
        if (pos == std::string::npos) return 0;
        auto colon = mem->find(':', pos);
        if (colon == std::string::npos) return 0;
        std::size_t begin = mem->find_first_not_of(" \t", colon + 1);
        if (begin == std::string::npos) return 0;
        std::size_t stop = mem->find_first_not_of("0123456789", begin);
        if (stop == std::string::npos) stop = mem->size();
        return std::strtoull(mem->substr(begin, stop - begin).c_str(), nullptr, 10);
    };
    uint64_t total = fieldKiB("SwapTotal:");
    uint64_t freek = fieldKiB("SwapFree:");
    if (total == 0) { ctx.swapLine = std::string{"disabled"}; return; }
    uint64_t used = freek < total ? total - freek : 0;
    char out[128];
    std::snprintf(out, sizeof out, "%.1f GiB used / %.1f GiB", used / KIB_PER_GIB, total / KIB_PER_GIB);
    ctx.swapLine = std::string{out};
}

// ---- Load average ----
void detectLoadavg(FFContext& ctx) {
    auto s = readTextFile("/proc/loadavg");
    if (s) {
        double a = 0, b = 0, c = 0;
        if (std::sscanf(s->c_str(), "%lf %lf %lf", &a, &b, &c) == 3) {
            char out[64];
            std::snprintf(out, sizeof out, "%.2f  %.2f  %.2f", a, b, c);
            ctx.loadLine = std::string{out};
            return;
        }
    }
#if defined(__linux__)
    // Android blocks /proc/loadavg via SELinux, but the sysinfo(2) syscall is
    // allowed and carries the same fixed-point load averages.
    struct sysinfo si{};
    if (sysinfo(&si) == 0) {
        char out[64];
        std::snprintf(out, sizeof out, "%.2f  %.2f  %.2f",
                      si.loads[0] / 65536.0, si.loads[1] / 65536.0, si.loads[2] / 65536.0);
        ctx.loadLine = std::string{out};
        return;
    }
#endif
    ctx.loadLine = std::unexpected(Error{"loadavg unavailable"});
}

// ---- Disk ----
// Android: / is a tiny read-only system partition ("just android system stuff");
// the user's storage lives on /data. Linux keeps /.
void detectDisk(FFContext& ctx) {
    struct statvfs st{};
#if defined(__ANDROID__)
    const char* diskTarget = "/data";
#else
    const char* diskTarget = "/";
#endif
    if (statvfs(diskTarget, &st) != 0 || st.f_blocks == 0) {
        ctx.diskLine = std::unexpected(Error{std::string("statvfs(") + diskTarget + ") failed"});
        return;
    }
    uint64_t bs = st.f_frsize ? st.f_frsize : st.f_bsize; // f_frsize may be 0 on some filesystems
    uint64_t total = static_cast<uint64_t>(st.f_blocks) * bs;
    uint64_t free  = static_cast<uint64_t>(st.f_bfree)  * bs;
    uint64_t used  = total > free ? total - free : 0;
    char out[160];
    std::snprintf(out, sizeof out, "%.1f GiB used / %.1f GiB", used / 1073741824.0, total / 1073741824.0);
    ctx.diskLine = std::string{out};
}

// ---- Kernel ----
void detectKernel(FFContext& ctx) {
    struct utsname u{};
    if (uname(&u) != 0) { ctx.kernelLine = std::unexpected(Error{"uname failed"}); return; }
    ctx.kernelLine = std::string(u.sysname) + " " + u.release;
}

// ---- Uptime ----
// Primary: CLOCK_BOOTTIME — time since boot incl. suspend. Works unrooted
// (SELinux denies /proc/uptime on Termux; AndroidSystemClock equivalent).
// Fallback: /proc/uptime (Linux).
void detectUptime(FFContext& ctx) {
    struct timespec ts{};
#if defined(__ANDROID__) || defined(__linux__) || defined(__FreeBSD__)
    const clockid_t cid = CLOCK_BOOTTIME;
#else
    const clockid_t cid = CLOCK_MONOTONIC;
#endif
    double secs = 0;
    bool have = false;
    if (clock_gettime(cid, &ts) == 0 && ts.tv_sec > 0) { secs = (double)ts.tv_sec; have = true; }
    else {
        auto up = readTextFile("/proc/uptime");
        if (up) { secs = std::strtod(up->c_str(), nullptr); have = true; }
    }
    if (!have) { ctx.uptimeLine = std::unexpected(Error{"uptime unavailable"}); return; }
    uint64_t s = (uint64_t)secs;
    uint64_t d = s / 86400, h = (s % 86400) / 3600, m = (s % 3600) / 60;
    char out[128];
    if (d) std::snprintf(out, sizeof out, "%llud %lluh %llum", (unsigned long long)d, (unsigned long long)h, (unsigned long long)m);
    else if (h) std::snprintf(out, sizeof out, "%lluh %llum", (unsigned long long)h, (unsigned long long)m);
    else std::snprintf(out, sizeof out, "%llum %llus", (unsigned long long)m, (unsigned long long)(s % 60));
    ctx.uptimeLine = std::string{out};
}

// ---- Shell ----
void detectShell(FFContext& ctx) {
    const char* sh = std::getenv("SHELL");
    if (!sh || !*sh) { ctx.shellLine = std::unexpected(Error{"SHELL unset"}); return; }
    std::string s{sh};
    auto slash = s.rfind('/');
    ctx.shellLine = slash == std::string::npos ? s : s.substr(slash + 1);
}

// ---- Terminal ----
void detectTerminal(FFContext& ctx) {
    const char* t = std::getenv("TERM");
    if (!t || !*t) { ctx.terminalLine = std::unexpected(Error{"TERM unset"}); return; }
    ctx.terminalLine = std::string{t};
}

// ---- Locale ----
void detectLocale(FFContext& ctx) {
    const char* keys[] = { "LC_ALL", "LC_CTYPE", "LC_MESSAGES", "LANG", nullptr };
    for (const char** k = keys; *k; ++k) {
        const char* v = std::getenv(*k);
        if (v && *v) { ctx.localeLine = std::string{v}; return; }
    }
    ctx.localeLine = std::unexpected(Error{"no locale env set"});
}

// ---- DateTime ----
void detectDateTime(FFContext& ctx) {
    std::time_t now = std::time(nullptr);
    const std::tm* tmPtr = std::localtime(&now);
    if (!tmPtr) { ctx.dateTimeLine = std::unexpected(Error{"localtime failed"}); return; }
    std::tm tmBuf = *tmPtr;
    char out[128];
    if (std::strftime(out, sizeof out, "%a %b %d, %H:%M:%S", &tmBuf) == 0) {
        ctx.dateTimeLine = std::unexpected(Error{"strftime failed"});
        return;
    }
    ctx.dateTimeLine = std::string{out};
}

// ---- Packages (dpkg status paragraphs) ----
void detectPackages(FFContext& ctx) {
    std::string target;
    if (const char* envPref = std::getenv("PREFIX")) target = std::string(envPref) + "/var/lib/dpkg/status";
    else target =
#ifdef __ANDROID__
        "/data/data/com.termux/files/usr/var/lib/dpkg/status";
#else
        "/var/lib/dpkg/status";
#endif
    auto whole = readTextFile(target, 8u << 20);
    if (!whole) {
#ifdef __linux__
        const char* rpm[] = { "rpm", "-qa", nullptr };
        auto r = execCapture(rpm, 1u << 20);
        if (r) {
            int n = 0; for (char c : *r) if (c == '\n') ++n;
            ctx.pkgLine = std::to_string(std::max(0, n)) + " rpm";
            return;
        }
#endif
        ctx.pkgLine = std::unexpected(Error{"no dpkg/rpm database found"});
        return;
    }
    uint64_t pkgs = 0;
    std::size_t pos = 0;
    while (pos < whole->size()) {
        pos = whole->find("Package:", pos);
        if (pos == std::string::npos) break;
        if (pos == 0 || (*whole)[pos - 1] == '\n') ++pkgs; // dpkg fields start at column 0
        pos += sizeof("Package:") - 1;
    }
    ctx.pkgLine = std::to_string(pkgs) + " (dpkg)";
}

} // namespace plf
