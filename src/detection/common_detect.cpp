// Platform-agnostic detectors shared by Android(Termux) and Linux.
// All reads are bounded; every function never throws and fills its
// disjoint FFContext field.
#include "platform.hpp"
#include <sys/utsname.h>
#include <sys/statvfs.h>
#if defined(__linux__)
#include <sys/sysinfo.h>
#endif
#if defined(__unix__) || defined(__APPLE__)
#include <ifaddrs.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#endif
#include <ctime>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cerrno>
#include <string>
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
    struct utsname un{};
    if (uname(&un) == 0 && un.machine[0] != '\0')
        std::snprintf(out, sizeof out, "%s (%d cores, %s)", name.c_str(), cores, un.machine);
    else
        std::snprintf(out, sizeof out, "%s (%d cores)", name.c_str(), cores);
    ctx.cpuLine = std::string{out};
}

// ---- CPU frequency ----
// sysfs cpufreq (kHz) on cpu0: scaling_cur_freq + scaling_max_freq; falls back
// to cpuinfo_max_freq, then to "cpu MHz" from /proc/cpuinfo (x86). SELinux can
// deny the sysfs nodes unrooted — every read is bounded and degrades to N/A.
static bool readKHz(const char* path, unsigned long long& out) {
    auto r = readFirstLine(path);
    if (!r) return false;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(r->c_str(), &end, 10);
    if (end == r->c_str() || *end != '\0') return false;
    if (v == 0 || v > 100000000ULL) return false; // 0 (suspended/absent) or >100 GHz is bogus
    out = v;
    return true;
}

void detectCpuFreq(FFContext& ctx) {
    unsigned long long cur = 0, max = 0;
    const std::string base = "/sys/devices/system/cpu/cpu0/cpufreq";
    if (readKHz((base + "/scaling_cur_freq").c_str(), cur)) {
        if (!readKHz((base + "/scaling_max_freq").c_str(), max))
            readKHz((base + "/cpuinfo_max_freq").c_str(), max);
        char out[96];
        if (max > 0) std::snprintf(out, sizeof out, "%.2f GHz (max %.2f GHz)", cur / 1e6, max / 1e6);
        else         std::snprintf(out, sizeof out, "%.2f GHz", cur / 1e6);
        ctx.cpufreqLine = std::string{out};
        return;
    }
    auto cpu = readTextFile("/proc/cpuinfo");
    if (cpu) {
        const auto pos = cpu->find("cpu MHz");
        if (pos != std::string::npos) {
            const auto colon = cpu->find(':', pos);
            if (colon != std::string::npos) {
                const double mhz = std::strtod(cpu->substr(colon + 1).c_str(), nullptr);
                if (mhz > 0.0 && mhz < 100000.0) {
                    char out[64];
                    std::snprintf(out, sizeof out, "%.0f MHz", mhz);
                    ctx.cpufreqLine = std::string{out};
                    return;
                }
            }
        }
    }
    ctx.cpufreqLine = std::unexpected(Error{"no cpufreq source (sysfs denied or absent)"});
}

// ---- Local IP ----
// getifaddrs(3): first non-loopback IPv4 address, interface name included;
// loopback (127.x) only when nothing else is assigned. Pure syscall — no
// subprocess and no network I/O (RESEARCH.md non-goal: no public-IP lookup).
#if defined(__unix__) || defined(__APPLE__)
void detectLocalIp(FFContext& ctx) {
    struct ifaddrs* list = nullptr;
    if (::getifaddrs(&list) != 0) {
        ctx.localIpLine = std::unexpected(Error{errCtx("getifaddrs failed", errno)});
        return;
    }
    std::string bestIp, bestIf, loopIp, loopIf;
    for (const struct ifaddrs* p = list; p != nullptr; p = p->ifa_next) {
        if (p->ifa_addr == nullptr || p->ifa_addr->sa_family != AF_INET) continue;
        char buf[INET_ADDRSTRLEN]{};
        const auto* sin = reinterpret_cast<const struct sockaddr_in*>(p->ifa_addr);
        if (::inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof buf) == nullptr) continue;
        const std::string ip{buf};
        const std::string ifname = p->ifa_name ? p->ifa_name : "";
        if (ip.rfind("127.", 0) == 0) {
            if (loopIp.empty()) { loopIp = ip; loopIf = ifname; }
            continue;
        }
        if (bestIp.empty()) { bestIp = ip; bestIf = ifname; }
    }
    ::freeifaddrs(list);
    if (bestIp.empty()) { bestIp = std::move(loopIp); bestIf = std::move(loopIf); }
    if (bestIp.empty()) { ctx.localIpLine = std::unexpected(Error{"no IPv4 interface"}); return; }
    ctx.localIpLine = bestIf.empty() ? std::move(bestIp) : bestIp + " (" + bestIf + ")";
}
#else
void detectLocalIp(FFContext& ctx) {
    ctx.localIpLine = std::unexpected(Error{"getifaddrs unsupported on this platform"});
}
#endif

// ---- Processes ----
// sysinfo(2) `procs`: the same syscall the loadavg detector already uses,
// which SELinux permits unrooted on Android; /proc is not needed (and on
// Android only this UID's processes are visible there). `procs` is a u16 in
// both glibc and Bionic, so the count saturates at 65535 — render that as
// "65535+" so a saturated reading is never mistaken for an exact count.
void detectProcesses(FFContext& ctx) {
#if defined(__linux__)
    struct sysinfo si{};
    if (::sysinfo(&si) == 0 && si.procs > 0) {
        ctx.procLine = si.procs >= 65535 ? "65535+" : std::to_string(si.procs);
        return;
    }
#endif
    ctx.procLine = std::unexpected(Error{"process count unavailable"});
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
    std::snprintf(out, sizeof out, "%.1f GiB used / %.1f GiB (%.0f%%)",
                  used / KIB_PER_GIB, total / KIB_PER_GIB,
                  static_cast<double>(used) * 100.0 / static_cast<double>(total));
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
    std::snprintf(out, sizeof out, "%.1f GiB used / %.1f GiB (%.0f%%)",
                  used / KIB_PER_GIB, total / KIB_PER_GIB,
                  static_cast<double>(used) * 100.0 / static_cast<double>(total));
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
    std::snprintf(out, sizeof out, "%.1f GiB used / %.1f GiB (%.0f%%)",
                  used / 1073741824.0, total / 1073741824.0,
                  static_cast<double>(used) * 100.0 / static_cast<double>(total));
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
        // rpm fallback: desktop Linux only. On Android the default path must
        // stay fork-free (rpm never exists there; execvp would just fork to fail).
#if defined(__linux__) && !defined(__ANDROID__)
        const char* rpm[] = { "rpm", "-qa", nullptr };
        auto r = execCapture(rpm, 1u << 20);
        if (r) {
            int n = 0; for (char c : *r) if (c == '\n') ++n;
            if (!r->empty() && r->back() != '\n') ++n; // last line without trailing newline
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
