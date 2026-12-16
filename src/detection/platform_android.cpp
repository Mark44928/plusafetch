// Android/Termux detection: OS from the Android property service via NDK
// (zero subprocess), host from ro.product.model / ro.product.manufacturer,
// battery: /sys/class/power_supply/battery first (SELinux-denied on most
// unrooted devices), termux-api fallback. Sensors / telephony / wifi are
// termux-api subprocesses (parallel, never on the default path).
#include "platform.hpp"
#include <sys/utsname.h>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstring>
#include "../../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <vector>

namespace plf {

void detectOsAndroid(FFContext& ctx) {
    std::string release;
    bool have = false;
#ifdef __ANDROID__
    release = androidProp("ro.build.version.release");
    have = !release.empty();
#endif
    struct utsname u{};
    std::string kernelRelease;
    if (uname(&u) == 0) kernelRelease = u.release;

    if (have) {
        // Append the API level ("SDK 31") when the property service answers —
        // one more NDK read, zero subprocesses, degrades to the bare release.
        std::string sdk;
#ifdef __ANDROID__
        sdk = androidProp("ro.build.version.sdk");
#endif
        ctx.osLine = sdk.empty() ? std::string("Android ") + release
                                 : std::string("Android ") + release + " (SDK " + sdk + ")";
    }
    else if (!kernelRelease.empty()) ctx.osLine = std::string("Android (kernel ") + kernelRelease + ")";
    else ctx.osLine = std::unexpected(Error{"android release unknown"});
}

void detectHostAndroid(FFContext& ctx) {
    // The Termux hostname is hard-coded to "localhost"; surface the hardware.
    std::string model;
#ifdef __ANDROID__
    model = androidProp("ro.product.model");
#endif
    if (!model.empty()) { ctx.hostLine = std::move(model); return; }
    char buf[256]{};
    if (gethostname(buf, sizeof buf) == 0 && buf[0] != '\0' && std::string_view{buf} != "localhost")
        ctx.hostLine = buf;
    else
        ctx.hostLine = std::unexpected(Error{"host unavailable (no model, localhost)"});
}

// Battery: try linux sysfs (fast, zero fork) — typically SELinux-denied,
// fallback to termux-battery-status (termux-api package required).
void detectBatteryAndroid(FFContext& ctx) {
    const char* bats[] = { "/sys/class/power_supply/battery", "/sys/class/power_supply/bms", nullptr };
    for (const char** b = bats; *b; ++b) {
        auto cap = readFirstLine(std::string(*b) + "/capacity");
        if (cap) {
            std::string status = sanitizeForTerminal(readFirstLine(std::string(*b) + "/status").value_or(""));
            std::string out = sanitizeForTerminal(*cap) + "%";
            if (!status.empty()) out += " (" + status + ")";
            ctx.batteryLine = std::move(out);
            return;
        }
    }
    const char* const argv[] = { "termux-battery-status", nullptr };
    // 10 s budget: termux-api round trips measured 5-15 s on a cold/loaded
    // device; the 2 s local-command default would kill a working call.
    auto raw = execCapture(argv, 4096, 10000);
    if (!raw) { ctx.batteryLine = std::unexpected(Error{"no battery source (sysfs denied, termux-api missing)"}); return; }
    try {
        auto j = nlohmann::json::parse(*raw, nullptr, false);
        if (!j.is_object()) { ctx.batteryLine = std::unexpected(Error{"battery: invalid JSON"}); return; }
        // Safe getter: never throws on null/missing; strings verbatim,
        // numbers/bools dumped (booleans -> true/false).
        auto str = [&](const char* k) -> std::string {
            if (!j.contains(k)) return {};
            const auto& v = j[k];
            if (v.is_string()) return v.get<std::string>();
            if (v.is_null()) return {};
            return v.dump();
        };
        std::string pct = str("percentage");
        std::string status = sanitizeForTerminal(str("status"));
        std::string health = str("health");
        std::string plugged = str("plugged");
        std::string out;
        if (!pct.empty()) out = sanitizeForTerminal(pct) + "%";
        if (!status.empty()) out += out.empty() ? status : " (" + status + ")";
        if (!health.empty() && health != "GOOD") out += out.empty() ? "· " + sanitizeForTerminal(health) : " · " + sanitizeForTerminal(health);
        if (j.contains("temperature")) {
            // v50/v51 termux-api formats: number or locale-decimal string ("27,4" / "27.4")
            std::string t = sanitizeForTerminal(str("temperature"));
            for (auto& ch : t) if (ch == ',') ch = '.';
            if (!t.empty()) out += out.empty() ? t + "°C" : ", " + t + "°C";
        }
        if (!plugged.empty() && plugged != "PLUGGED_USB_ANDROID")
            out += out.empty() ? sanitizeForTerminal(plugged) : ", " + sanitizeForTerminal(plugged);
        if (out.empty()) { ctx.batteryLine = std::unexpected(Error{"battery: empty status"}); return; }
        ctx.batteryLine = std::move(out);
    } catch (...) {
        ctx.batteryLine = std::unexpected(Error{"battery parse failed"});
    }
}

// Sensors: names from `termux-sensor -l` (exact first, case-insensitive
// fallback); values array joined with ", ".
void detectSensorsAndroid(FFContext& ctx) {
    const char* const listArgv[] = { "termux-sensor", "-l", nullptr };
    auto raw = execCapture(listArgv, 8192, 10000);
    if (!raw) { ctx.sensorLine = std::unexpected(Error{"termux-api missing"}); return; }
    std::vector<std::string> names;
    try {
        auto j = nlohmann::json::parse(*raw, nullptr, false);
        if (j.is_object() && j.contains("sensors") && j["sensors"].is_array())
            for (const auto& s : j["sensors"]) if (s.is_string()) names.push_back(s.get<std::string>());
    } catch (...) {}
    if (names.empty()) { ctx.sensorLine = std::unexpected(Error{"no sensors listed"}); return; }

    struct Wish { const char* want; const char* label; };
    const Wish wishes[] = {
        {"Accelerometer", "Accel"},
        {"Light sensor", "Light"},
        {"Proximity sensor", "Prox"},
        {"Gyroscope", "Gyro"},
    };
    std::string out;
    int shown = 0;
    for (const auto& w : wishes) {
        auto it = std::find(names.begin(), names.end(), w.want);
        if (it == names.end()) {
            // Case-insensitive fallback: devices report e.g. "ACCELEROMETER"
            // for the same sensor; exact names from -l still win.
            std::string wantLower{w.want};
            for (auto& c : wantLower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            it = std::find_if(names.begin(), names.end(), [&](const std::string& n) {
                std::string low{n};
                for (auto& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                return low == wantLower;
            });
        }
        if (it == names.end()) continue;
        const std::string& sensorName = *it; // the -l name, used verbatim for -s and as the JSON key
        const char* const argv[] = { "termux-sensor", "-s", sensorName.c_str(), "-n", "1", nullptr };
        auto one = execCapture(argv, 8192, 10000);
        if (!one) continue;
        try {
            auto j = nlohmann::json::parse(*one, nullptr, false);
            if (!j.is_object() || !j.contains(sensorName) || !j[sensorName].is_object()) continue;
            const auto& vs = j[sensorName]["values"];
            if (!vs.is_array() || vs.empty()) continue;
            if (!out.empty()) out += "  ";
            std::string seg;
            bool first = true;
            for (const auto& v : vs) {
                if (!v.is_number()) continue;
                if (!first) seg += ", ";
                first = false;
                char nb[32];
                std::snprintf(nb, sizeof nb, "%.2f", v.get<double>());
                seg += nb;
            }
            if (seg.empty()) continue;
            out += w.label;
            out += ": ";
            out += seg;
            ++shown;
        } catch (...) {}
    }
    if (shown == 0) ctx.sensorLine = std::unexpected(Error{"no wishlist sensors present"});
    else ctx.sensorLine = std::move(out);
}

void detectTelephonyAndroid(FFContext& ctx) {
    const char* const argv[] = { "termux-telephony-deviceinfo", nullptr };
    auto raw = execCapture(argv, 8192, 10000);
    if (!raw) { ctx.telephonyLine = std::unexpected(Error{"termux-api missing"}); return; }
    try {
        auto j = nlohmann::json::parse(*raw, nullptr, false);
        if (!j.is_object()) { ctx.telephonyLine = std::unexpected(Error{"invalid JSON"}); return; }
        auto str = [&](const char* k) -> std::string {
            if (!j.contains(k)) return {};
            const auto& v = j[k];
            if (v.is_string()) return sanitizeForTerminal(v.get<std::string>());
            if (v.is_null()) return {};
            return sanitizeForTerminal(v.dump()); // booleans/numbers render verbatim
        };
        std::string op = str("network_operator_name");
        std::string net = str("network_type");
        std::string pt  = str("phone_type");
        std::string de  = str("data_enabled");
        std::vector<std::string> parts;
        if (!op.empty())  parts.push_back(op);
        if (!net.empty()) parts.push_back("(" + net + ")");
        if (!pt.empty())  parts.push_back(pt);
        if (!de.empty())  parts.push_back(std::string("data ") + (de == "true" ? "on" : "off"));
        std::string out;
        for (const auto& p2 : parts) { if (!out.empty()) out += " · "; out += p2; }
        if (out.empty()) { ctx.telephonyLine = std::unexpected(Error{"all fields empty"}); return; }
        ctx.telephonyLine = std::move(out);
    } catch (...) {
        ctx.telephonyLine = std::unexpected(Error{"telephony parse failed"});
    }
}

void detectWifiAndroid(FFContext& ctx) {
    const char* const argv[] = { "termux-wifi-connectioninfo", nullptr };
    auto raw = execCapture(argv, 8192, 10000);
    if (!raw) { ctx.wifiLine = std::unexpected(Error{"termux-api missing"}); return; }
    try {
        auto j = nlohmann::json::parse(*raw, nullptr, false);
        if (!j.is_object()) { ctx.wifiLine = std::unexpected(Error{"invalid JSON"}); return; }
        if (j.contains("API_ERROR")) {
            auto err = j["API_ERROR"];
            std::string e = err.is_string() ? err.get<std::string>() : err.dump();
            ctx.wifiLine = std::string("N/A (") + sanitizeForTerminal(e) + ")";
            return;
        }
        auto str = [&](const char* k) -> std::string {
            if (!j.contains(k)) return {};
            const auto& v = j[k];
            if (v.is_string()) return sanitizeForTerminal(v.get<std::string>());
            if (v.is_null()) return {};
            return sanitizeForTerminal(v.dump());
        };
        std::string ssid = str("ssid");
        std::vector<std::string> parts;
        if (!ssid.empty() && ssid != "<unknown ssid>") parts.push_back(ssid);
        if (!str("ip").empty()) parts.push_back("IP " + str("ip"));
        if (!str("link_speed_mbps").empty()) parts.push_back(str("link_speed_mbps") + " Mb/s");
        if (!str("rssi").empty()) parts.push_back("rssi " + str("rssi") + " dBm");
        std::string out;
        for (const auto& p2 : parts) { if (!out.empty()) out += " · "; out += p2; }
        if (out.empty()) out = "N/A";
        ctx.wifiLine = std::move(out);
    } catch (...) {
        ctx.wifiLine = std::unexpected(Error{"wifi parse failed"});
    }
}

void detectBrightnessAndroid(FFContext& ctx) {
    // termux-brightness is set-only; there is no unrooted read path.
    ctx.brightnessLine = std::unexpected(Error{"unavailable (termux-api brightness is write-only unrooted)"});
}


} // namespace plf
