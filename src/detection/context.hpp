#pragma once
// Detection context: one per invocation, filled in parallel by the jthread
// fan-out (each detector writes only its own disjoint fields), consumed by
// the render phase (single-threaded). Never throws.
#include <chrono>
#include <unordered_map>
#include "../core/ffstrbuf.hpp"
#include "../core/error.hpp"

namespace plf {

enum class Platform : unsigned char { AndroidTermux, Linux };

struct FFContext {
    Platform platform = Platform::Linux;

    // Render flags
    bool color     = true;
    bool truecolor = false;

    // Frame output (normal mode)
    FFStrBufGuard frame;

    // ---- Detection results (each written exactly once by one jthread) ----
    Result<std::string> osLine      {std::unexpected(Error{"unsupported"})};
    Result<std::string> kernelLine  {std::unexpected(Error{"unsupported"})};
    Result<std::string> hostLine    {std::unexpected(Error{"unsupported"})};
    Result<std::string> cpuLine     {std::unexpected(Error{"unsupported"})};
    Result<std::string> cpufreqLine {std::unexpected(Error{"unsupported"})};
    Result<std::string> memLine     {std::unexpected(Error{"unsupported"})};
    Result<std::string> swapLine    {std::unexpected(Error{"unsupported"})};
    Result<std::string> loadLine    {std::unexpected(Error{"unsupported"})};
    Result<std::string> diskLine    {std::unexpected(Error{"unsupported"})};
    Result<std::string> uptimeLine  {std::unexpected(Error{"unsupported"})};
    Result<std::string> pkgLine     {std::unexpected(Error{"unsupported"})};
    Result<std::string> shellLine   {std::unexpected(Error{"unsupported"})};
    Result<std::string> terminalLine{std::unexpected(Error{"unsupported"})};
    Result<std::string> localeLine  {std::unexpected(Error{"unsupported"})};
    Result<std::string> dateTimeLine{std::unexpected(Error{"unsupported"})};
    Result<std::string> batteryLine {std::unexpected(Error{"unsupported"})};
    Result<std::string> brightnessLine{std::unexpected(Error{"unsupported"})};
    Result<std::string> sensorLine  {std::unexpected(Error{"unsupported"})};
    Result<std::string> telephonyLine{std::unexpected(Error{"unsupported"})};
    Result<std::string> wifiLine    {std::unexpected(Error{"unsupported"})};
    Result<std::string> commandLine {std::unexpected(Error{"unsupported"})};
    Result<std::string> clipboardLine{std::unexpected(Error{"unsupported"})};
    Result<std::string> gpuLine      {std::unexpected(Error{"unsupported"})};
    Result<std::string> localIpLine  {std::unexpected(Error{"unsupported"})};
    Result<std::string> procLine     {std::unexpected(Error{"unsupported"})};

    // Config (from $HOME/.config/plusafetch/config.jsonc)
    std::string configCommand;    // "" => Command module shows N/A
    std::string configCommandKey{"Command"};

    // Customization (config "keyColor" / "boldKeys" / "hideKeys" / "separatorLength" / "alignKeys")
    // Defaults are the greenit palette (#7BD88F), matching --doctor.
    unsigned char keyColorR = 123, keyColorG = 216, keyColorB = 143;
    bool keyColorSet = false;
    bool boldKeys    = false;
    bool hideKeys    = false;
    bool alignKeys   = true;
    int  keyWidth    = 0;                          // widest key in the layout for column alignment
    int  separatorLength = 14;                     // '─' count for the Separator module
    std::unordered_map<std::string, std::string> keyRenames; // module name -> custom key

    // Host pieces (computed once from env, reused by the title renderer)
    std::string userName;
    std::string hostName;

    FFContext() {
        const char* u = std::getenv("LOGNAME");
        if (!u) u = std::getenv("USER");
        userName = u ? u : "user";
        const char* h = std::getenv("COMPUTERNAME"); // windows-free, but harmless fallback
        if (h && *h) hostName = h;
    }

    void resetDetection() {
        ffStrbufClear(frame.b);
        auto unset = [] { return Result<std::string>(std::unexpected(Error{"unsupported"})); };
        osLine = unset(); kernelLine = unset(); hostLine = unset(); cpuLine = unset();
        cpufreqLine = unset();
        memLine = unset(); swapLine = unset(); loadLine = unset(); diskLine = unset();
        uptimeLine = unset(); pkgLine = unset(); shellLine = unset(); terminalLine = unset();
        localeLine = unset(); dateTimeLine = unset(); batteryLine = unset(); brightnessLine = unset();
        sensorLine = unset(); telephonyLine = unset(); wifiLine = unset(); commandLine = unset();
        clipboardLine = unset(); gpuLine = unset();
        localIpLine = unset(); procLine = unset();
    }
};

// Non-owning global for the render phase (single-threaded); never null after main sets it.
inline FFContext* g_ctx = nullptr;

} // namespace plf
