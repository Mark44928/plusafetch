// Registry: A–Z module table with NULL-terminated arrays (fastfetch-style,
// lookup toupper(name[0]) - 'A'), the default renderers, the stateless
// option lifecycle shared by every module, and the --format template engine.
#include "core/module_registry.hpp"
#include "detection/platform.hpp"
#include <cctype>
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace plf {

// ---- Shared stateless option lifecycle ------------------------------------
void initOptionsDefault(void*) noexcept {}
void destroyOptionsDefault(void*) noexcept {}

// Display width of a key in terminal cells: UTF-8 code points, not bytes.
// shortcut: CJK/emoji double-width keys are counted as one cell; upgrade if
// wide-glyph renames become common.
static int keyDisplayWidth(std::string_view s) {
    int width = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++width;
    return width;
}

std::string moduleKey(const FFContext& ctx, const FFModuleBaseInfo& module) {
    std::string key;
    if (module.name && std::strcmp(module.name, "command") == 0 && !ctx.configCommandKey.empty()) {
        key = ctx.configCommandKey;
    } else if (module.displayName && *module.displayName) {
        key = module.displayName;
    } else if (module.name) {
        key = module.name;
        if (!key.empty()) key[0] = (char)std::toupper((unsigned char)key[0]);
    }
    auto rename = ctx.keyRenames.find(module.name ? module.name : "");
    if (rename != ctx.keyRenames.end() && !rename->second.empty()) key = rename->second;
    return key;
}

// In this registry, `options` IS the module's own FFModuleBaseInfo* (set by main).
// Shared key/value line renderer: honors hideKeys, key renames, keyColor,
// boldKeys, key alignment, dims N/A, and strips control bytes from keys/values
// (they could forge escapes).
void printKeyLine(FFContext& ctx, const std::string& rawKey, const std::string& value) noexcept {
    std::string key = sanitizeForTerminal(rawKey);
    const bool isNA = value == "N/A";
    auto appendValue = [&] {
        if (ctx.color && isNA) ffStrbufAppendS(ctx.frame.b, "\033[2m");
        ffStrbufAppendS(ctx.frame.b, sanitizeForTerminal(value).c_str());
        if (ctx.color && isNA) ffStrbufAppendS(ctx.frame.b, "\033[0m");
    };
    if (ctx.hideKeys) {
        appendValue();
        ffStrbufAppendC(ctx.frame.b, '\n');
        return;
    }
    char esc[48];
    const char* keyCol = "";
    const char* reset  = "";
    if (ctx.color) {
        reset = "\033[0m";
        // Theme colour needs truecolor; a 16-colour terminal falls back to
        // ANSI cyan rather than emitting unsupported 24-bit SGR codes.
        if (ctx.truecolor) {
            std::snprintf(esc, sizeof esc, "\033[%s38;2;%u;%u;%um",
                          ctx.boldKeys ? "1;" : "",
                          (unsigned)ctx.keyColorR, (unsigned)ctx.keyColorG, (unsigned)ctx.keyColorB);
        } else {
            std::snprintf(esc, sizeof esc, "\033[%sm", ctx.boldKeys ? "1;36" : "36");
        }
        keyCol = esc;
    }
    ffStrbufAppendS(ctx.frame.b, keyCol);
    ffStrbufAppendS(ctx.frame.b, key.c_str());
    ffStrbufAppendS(ctx.frame.b, reset);
    if (ctx.alignKeys && ctx.keyWidth > 0) {
        const int w = keyDisplayWidth(key);
        for (int i = w; i < ctx.keyWidth; ++i) ffStrbufAppendC(ctx.frame.b, ' ');
    }
    ffStrbufAppendS(ctx.frame.b, ": ");
    appendValue();
    ffStrbufAppendC(ctx.frame.b, '\n');
}

void printModuleDefault(void* options) noexcept {
    const auto* self = static_cast<const FFModuleBaseInfo*>(options);
    FFContext& ctx = *g_ctx;
    if (!self || !self->moduleValue) {
        ffStrbufAppendS(ctx.frame.b, "Unknown: ?\n");
        return;
    }
    auto v = self->moduleValue(ctx);
    std::string value = v ? std::move(*v) : "N/A";
    printKeyLine(ctx, moduleKey(ctx, *self), value);
}

// Widest key among the key: value rows in this layout (title, separator and
// colors print custom lines and do not participate).
int computeKeyWidth(const FFContext& ctx, const std::vector<const FFModuleBaseInfo*>& mods) {
    if (!ctx.alignKeys || ctx.hideKeys) return 0;
    int width = 0;
    for (const auto* m : mods) {
        if (!m || !m->printModule || !m->name) continue;
        if (m->printModule != &printModuleDefault && std::strcmp(m->name, "command") != 0) continue;
        width = std::max(width, keyDisplayWidth(sanitizeForTerminal(moduleKey(ctx, *m))));
    }
    return width;
}

bool jsonResultDefault(void* options, nlohmann::json& out) noexcept {
    const auto* self = static_cast<const FFModuleBaseInfo*>(options);
    if (!self || !self->moduleValue) return false;
    auto v = self->moduleValue(*g_ctx);
    if (!v) return false; // Unsupported: main keeps `out` as null
    out = std::move(*v);
    return true;
}

void jsonConfigDefault(void*, nlohmann::json& out) noexcept {
    out = nlohmann::json::object();
}

} // namespace plf

namespace plf {

extern const FFModuleBaseInfo kOsModuleInfo;
extern const FFModuleBaseInfo kKernelModuleInfo;
extern const FFModuleBaseInfo kCpuModuleInfo;
extern const FFModuleBaseInfo kCpuFreqModuleInfo;
extern const FFModuleBaseInfo kMemoryModuleInfo;
extern const FFModuleBaseInfo kSwapModuleInfo;
extern const FFModuleBaseInfo kLoadavgModuleInfo;
extern const FFModuleBaseInfo kDiskModuleInfo;
extern const FFModuleBaseInfo kUptimeModuleInfo;
extern const FFModuleBaseInfo kPackagesModuleInfo;
extern const FFModuleBaseInfo kProcessesModuleInfo;
extern const FFModuleBaseInfo kShellModuleInfo;
extern const FFModuleBaseInfo kTerminalModuleInfo;
extern const FFModuleBaseInfo kLocaleModuleInfo;
extern const FFModuleBaseInfo kLocalIpModuleInfo;
extern const FFModuleBaseInfo kDateTimeModuleInfo;
extern const FFModuleBaseInfo kHostModuleInfo;
extern const FFModuleBaseInfo kBatteryModuleInfo;
extern const FFModuleBaseInfo kBrightnessModuleInfo;
extern const FFModuleBaseInfo kSensorsModuleInfo;
extern const FFModuleBaseInfo kTelephonyModuleInfo;
extern const FFModuleBaseInfo kWifiModuleInfo;
extern const FFModuleBaseInfo kCommandModuleInfo;
extern const FFModuleBaseInfo kClipboardModuleInfo;
extern const FFModuleBaseInfo kTitleModuleInfo;
extern const FFModuleBaseInfo kSeparatorModuleInfo;
extern const FFModuleBaseInfo kColorsModuleInfo;
extern const FFModuleBaseInfo kGpuModuleInfo;
static const FFModuleBaseInfo* const A[] = { nullptr };
static const FFModuleBaseInfo* const B[] = { &kBatteryModuleInfo, &kBrightnessModuleInfo, nullptr };
static const FFModuleBaseInfo* const C[] = { &kClipboardModuleInfo, &kColorsModuleInfo, &kCommandModuleInfo, &kCpuModuleInfo, &kCpuFreqModuleInfo, nullptr };
static const FFModuleBaseInfo* const D[] = { &kDateTimeModuleInfo, &kDiskModuleInfo, nullptr };
static const FFModuleBaseInfo* const E[] = { nullptr };
static const FFModuleBaseInfo* const F[] = { nullptr };
static const FFModuleBaseInfo* const G[] = { &kGpuModuleInfo, nullptr };
static const FFModuleBaseInfo* const H[] = { &kHostModuleInfo, nullptr };
static const FFModuleBaseInfo* const I[] = { nullptr };
static const FFModuleBaseInfo* const J[] = { nullptr };
static const FFModuleBaseInfo* const K[] = { &kKernelModuleInfo, nullptr };
static const FFModuleBaseInfo* const L[] = { &kLoadavgModuleInfo, &kLocaleModuleInfo, &kLocalIpModuleInfo, nullptr };
static const FFModuleBaseInfo* const M[] = { &kMemoryModuleInfo, nullptr };
static const FFModuleBaseInfo* const N[] = { nullptr };
static const FFModuleBaseInfo* const O[] = { &kOsModuleInfo, nullptr };
static const FFModuleBaseInfo* const P[] = { &kPackagesModuleInfo, &kProcessesModuleInfo, nullptr };
static const FFModuleBaseInfo* const Q[] = { nullptr };
static const FFModuleBaseInfo* const R[] = { nullptr };
static const FFModuleBaseInfo* const S[] = { &kSensorsModuleInfo, &kSeparatorModuleInfo, &kShellModuleInfo, &kSwapModuleInfo, nullptr };
static const FFModuleBaseInfo* const T[] = { &kTelephonyModuleInfo, &kTerminalModuleInfo, &kTitleModuleInfo, nullptr };
static const FFModuleBaseInfo* const U[] = { &kUptimeModuleInfo, nullptr };
static const FFModuleBaseInfo* const V[] = { nullptr };
static const FFModuleBaseInfo* const W[] = { &kWifiModuleInfo, nullptr };
static const FFModuleBaseInfo* const X[] = { nullptr };
static const FFModuleBaseInfo* const Y[] = { nullptr };
static const FFModuleBaseInfo* const Z[] = { nullptr };

const FFModuleBaseInfo* const* ffModuleInfos[26] = {
    A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
};

const std::vector<const FFModuleBaseInfo*>& allModules() {
    static const std::vector<const FFModuleBaseInfo*> cached = [] {
        std::vector<const FFModuleBaseInfo*> out;
        for (int i = 0; i < 26; ++i)
            for (const FFModuleBaseInfo* const* it = ffModuleInfos[i]; *it != nullptr; ++it)
                out.push_back(*it);
        return out;
    }();
    return cached;
}

const FFModuleBaseInfo* findModule(std::string_view name) {
    if (name.empty()) return nullptr;
    unsigned char c = (unsigned char)std::toupper((unsigned char)name.front());
    if (c < 'A' || c > 'Z') return nullptr;
    for (const FFModuleBaseInfo* const* it = ffModuleInfos[c - 'A']; *it != nullptr; ++it) {
        const char* n = (*it)->name;
        if (std::strlen(n) == name.size()) {
            bool eq = true;
            for (std::size_t i = 0; i < name.size(); ++i) {
                if ((char)std::tolower((unsigned char)n[i]) != (char)std::tolower((unsigned char)name[i])) { eq = false; break; }
            }
            if (eq) return *it;
        }
    }
    return nullptr;
}

// Saturating parse for {name~a,b} slice bounds: no UB on overflow, clamps
// to [0, 2^20]. Negative-looking values parse as huge and clamp.
static int parseSliceBound(std::string_view s) {
    std::size_t i = 0;
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    bool neg = i < s.size() && s[i] == '-';
    if (neg) ++i;
    long long acc = 0;
    bool any = false;
    for (; i < s.size() && std::isdigit((unsigned char)s[i]); ++i) {
        any = true;
        acc = acc * 10 + (s[i] - '0');
        if (acc > (1LL << 20)) acc = 1LL << 20; // saturate; stop caring about exact value
    }
    if (!any) return 0;
    if (neg) return 0; // slices are clamped at the front; negative bounds mean 0
    return (int)acc;
}

// --format renderer: {module} and {module~start,len} placeholders.
// Unknown or failed placeholders vanish. `{cpu}` (exact name) resolves via findModule.
std::string renderFormatTemplate(FFContext& ctx, std::string_view tmpl) {
    (void)ctx;
    std::string out;
    out.reserve(tmpl.size() + 64);
    std::size_t i = 0;
    while (i < tmpl.size()) {
        const char c = tmpl[i];
        if (c != '{') { out.push_back(c); ++i; continue; }
        const std::size_t end = tmpl.find('}', i);
        if (end == std::string_view::npos) { out.push_back(c); ++i; continue; }
        const std::string_view spec{tmpl.data() + i + 1, end - (i + 1)};
        const std::size_t tilde = spec.find('~');
        std::string_view nm = spec;
        int begin = 0, len = -1;
        if (tilde != std::string_view::npos) {
            nm = spec.substr(0, tilde);
            std::string_view rest = spec.substr(tilde + 1);
            const std::size_t comma = rest.find(',');
            begin = parseSliceBound(rest.substr(0, comma));
            len = (comma == std::string_view::npos) ? -1 : parseSliceBound(rest.substr(comma + 1));
        }
        if (!nm.empty()) {
            if (const FFModuleBaseInfo* m = findModule(nm)) {
                if (m->moduleValue) {
                    if (auto v = m->moduleValue(*g_ctx)) {
                        std::string_view val{*v};
                        if (begin > 0) val = val.substr(std::min(static_cast<std::size_t>(begin), val.size()));
                        if (len >= 0 && static_cast<std::size_t>(len) < val.size()) val = val.substr(0, static_cast<std::size_t>(len));
                        out.append(sanitizeForTerminal(val));
                    }
                }
            }
        }
        i = end + 1;
    }
    return out;
}

} // namespace plf
