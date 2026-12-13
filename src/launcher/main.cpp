// Vipern Launcher - RenderDragon shader injector
// Offline / singleplayer use only. No combat automation.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <aclapi.h>
#include <sddl.h>
#include <psapi.h>
#include <d3d11.h>
#include <dxgi.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <winhttp.h>
#include <wchar.h>
#include <stdio.h>
#include <stdint.h>
#include <cfloat>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <chrono>
#include <algorithm>
#include <cstring>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "winhttp.lib")

// Launcher version. Keep in sync with Vipern.iss and the release tag.
#define VIPERN_VERSION_W L"1.2.5"
static const char* kAppVersion = "1.2.5";

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
static HWND                      g_hwnd = nullptr;
static ID3D11Device*             g_device = nullptr;
static ID3D11DeviceContext*      g_context = nullptr;
static IDXGISwapChain*           g_swap = nullptr;
static ID3D11RenderTargetView*   g_rtv = nullptr;
static ID3D11ShaderResourceView* g_logoTex = nullptr;
static ID3D11ShaderResourceView* g_splashTex = nullptr;
static int                       g_logoW = 0, g_logoH = 0;
static int                       g_splashW = 0, g_splashH = 0;
static ImFont*                   g_fontBody = nullptr;
static ImFont*                   g_fontSmall = nullptr;
static ImFont*                   g_fontTiny = nullptr;
static ImFont*                   g_fontButton = nullptr;
static ImFont*                   g_fontGreeting = nullptr;
static ImFont*                   g_fontBig = nullptr;
static bool                      g_running = true;
static std::wstring              g_exeDir;
static bool                      g_startup = false;

// Launcher behaviour, persisted to %LOCALAPPDATA%\Vipern\settings.ini.
struct LauncherSettings {
    bool shader = true;
    bool animations = true;
    bool forceFancy = true;
    bool autoInject = true;
    bool closeAfterInject = false;
    bool checkUpdates = true;
    bool minimap = false;
    int settingsVersion = 0;
};
static LauncherSettings g_cfg;
static bool g_showSettings = false;
static bool g_focusSettings = false;
static std::chrono::steady_clock::time_point g_lastAutoInject{};

// ---------------------------------------------------------------------------
// Auto-updater state (GitHub Releases)
// ---------------------------------------------------------------------------
enum class UpdateState { Idle, Checking, Available, Downloading, Ready, Failed };
static std::atomic<UpdateState> g_updateState{ UpdateState::Idle };
static std::atomic<int>         g_updateProgress{ 0 };
static std::mutex               g_updateMutex;
static std::string              g_updateVersion;
static std::string              g_updateUrl;
static std::string              g_updateError;
static bool                     g_updateManual = false;

struct McStatus {
    bool running = false;
    DWORD pid = 0;
    bool shaderLoaded = false;
};
static McStatus g_status;
static std::chrono::steady_clock::time_point g_lastStatusPoll;

enum class LogLevel { Info, Ok, Warn, Err };
struct LogEntry {
    std::string time;
    LogLevel level;
    std::string text;
};
static std::vector<LogEntry> g_log;
static std::string g_lastMessage = "Ready.";
static std::mutex g_logMutex;
static std::atomic<bool> g_busy{ false };

// Original Vipern palette.
static const ImU32 COL_BG          = IM_COL32(36, 40, 43, 255);   // #24282B
static const ImU32 COL_BG_DEEP     = IM_COL32(28, 31, 34, 255);
static const ImU32 COL_TEXT        = IM_COL32(230, 237, 243, 255);
static const ImU32 COL_TEXT_DIM    = IM_COL32(190, 200, 208, 255);
static const ImU32 COL_MUTED       = IM_COL32(124, 134, 143, 255);
static const ImU32 COL_MUTED_DIM   = IM_COL32(95, 106, 115, 255);
static const ImU32 COL_ACCENT      = IM_COL32(70, 97, 126, 255);   // #46617E
static const ImU32 COL_ACCENT_HOV  = IM_COL32(82, 112, 144, 255);
static const ImU32 COL_ACCENT_ACT  = IM_COL32(59, 83, 108, 255);
static const ImU32 COL_ACTIVE      = IM_COL32(127, 178, 217, 255);
static const ImU32 COL_LINE        = IM_COL32(47, 53, 58, 255);
static const ImU32 COL_RED         = IM_COL32(214, 106, 116, 255);

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
static std::wstring GetExeDir() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf);
    size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}

static std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    wchar_t last = a.back();
    if (last == L'\\' || last == L'/') return a + b;
    return a + L"\\" + b;
}

static std::string ToUtf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), out.data(), n, nullptr, nullptr);
    return out;
}

static std::string NowTime() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    char b[32];
    snprintf(b, sizeof(b), "%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);
    return b;
}

static void Log(LogLevel lvl, const std::string& text) {
    LogEntry e{ NowTime(), lvl, text };
    {
        std::lock_guard<std::mutex> lock(g_logMutex);
        g_log.push_back(e);
        if (g_log.size() > 400) g_log.erase(g_log.begin(), g_log.begin() + 100);
        g_lastMessage = text;
    }
    static std::wstring logPath;
    if (logPath.empty()) {
        wchar_t appdata[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appdata))) {
            std::wstring dir = JoinPath(appdata, L"Vipern");
            CreateDirectoryW(dir.c_str(), nullptr);
            logPath = JoinPath(dir, L"launcher.log");
        }
    }
    if (!logPath.empty()) {
        FILE* f = nullptr;
        if (_wfopen_s(&f, logPath.c_str(), L"a") == 0 && f) {
            const char* tag = "INFO";
            switch (lvl) {
                case LogLevel::Ok: tag = "OK"; break;
                case LogLevel::Warn: tag = "WARN"; break;
                case LogLevel::Err: tag = "ERR"; break;
                default: break;
            }
            fprintf(f, "[%s] [%s] %s\n", e.time.c_str(), tag, text.c_str());
            fclose(f);
        }
    }
}

static bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void EnsureDir(const std::wstring& path) {
    std::wstring cur;
    for (wchar_t c : path) {
        cur += c;
        if (c == L'\\' || c == L'/') {
            if (cur.size() > 3) CreateDirectoryW(cur.c_str(), nullptr);
        }
    }
    CreateDirectoryW(path.c_str(), nullptr);
}

// ---------------------------------------------------------------------------
// Full shader setup
//
// Vipern's DLL is a MaterialBin loader: it loads whatever shader pack is
// active in Global Resources. For the forward (non-Vibrant-Visuals) shader we
// therefore make sure the pack is installed, listed in
// global_resource_packs.json, and that graphics mode is Fancy (1).
//
// Bundled pack: one merged pack containing Newb Classic v16.57 and Actions &
// Stuff 1.1.39 (Vanilla Experience). Keeping them in a single pack means the
// material-bin loader always finds the shader materials and Actions & Stuff
// can no longer override them as a second resource pack.
// ---------------------------------------------------------------------------
static const wchar_t* kShaderPackFolder  = L"Vipern";
static const char*    kShaderPackName    = "Vipern Shader + Actions & Stuff";
static const char*    kShaderPackUuid    = "7c1f5a2e-9b3d-4e6f-8a10-2d4c6b8e0f31";
static const char*    kShaderPackVersion = "[ 1, 2, 2 ]";

// Optional third-party minimap. It is a completely separate resource pack with
// its own UUID, so it can be switched on and off from Vipern without touching
// the shader/animation pack, and it can never override Vipern's materials.
static const wchar_t* kMinimapPackFolder  = L"Minimap3D";
static const char*    kMinimapPackName    = "Minimap 3D & Compass";
static const char*    kMinimapPackUuid    = "0b46c024-47d0-4cdf-bf26-1312c3f6e2ea";
static const char*    kMinimapPackVersion = "[ 0, 8, 10 ]";

// Old separately-installed packs. They are removed from Global Resources and
// from resource_packs so they cannot fight the merged pack.
static const char*    kOldShaderPackUuid = "95f774cf-4afa-73e7-a21a-72146307b1d2";
static const char*    kOldAnimPackUuid   = "2cf066eb-1254-4b7d-affb-80fe3216b18c";
static const wchar_t* kOldShaderPackFolder = L"NewbClassic";
static const wchar_t* kOldAnimPackFolder   = L"ActionsAndStuff";

// Old bundled pack that must not stay active once the new pack is installed.
static const char*    kLegacyPackUuid    = "cf9898eb-b953-46f7-9dc6-f149582f7f47";

static bool PathIsDir(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::wstring KnownFolder(int id) {
    wchar_t buf[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, id, nullptr, 0, buf))) return buf;
    return L"";
}

static void AddRootIfDir(std::vector<std::wstring>& roots, const std::wstring& p) {
    if (!PathIsDir(p)) return;
    for (const auto& e : roots)
        if (_wcsicmp(e.c_str(), p.c_str()) == 0) return;
    roots.push_back(p);
}

// All known com.mojang roots (new "Minecraft Bedrock" layout + GDK package).
static std::vector<std::wstring> FindComMojangRoots() {
    std::vector<std::wstring> roots;
    std::wstring roaming = KnownFolder(CSIDL_APPDATA);
    if (!roaming.empty()) {
        std::wstring users = JoinPath(roaming, L"Minecraft Bedrock\\Users");
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW((users + L"\\*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                AddRootIfDir(roots, JoinPath(JoinPath(users, fd.cFileName), L"games\\com.mojang"));
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        AddRootIfDir(roots, JoinPath(roaming, L"Minecraft Bedrock\\games\\com.mojang"));
    }
    std::wstring local = KnownFolder(CSIDL_LOCAL_APPDATA);
    if (!local.empty()) {
        AddRootIfDir(roots, JoinPath(local,
            L"Packages\\Microsoft.MinecraftUWP_8wekyb3d8bbwe\\LocalState\\games\\com.mojang"));
    }
    return roots;
}

static bool ReadTextFile(const std::wstring& path, std::string& out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long n = ftell(f);
    if (n < 0) { fclose(f); return false; }
    fseek(f, 0, SEEK_SET);
    out.resize((size_t)n);
    size_t got = n ? fread(out.data(), 1, (size_t)n, f) : 0;
    out.resize(got);
    fclose(f);
    return true;
}

static bool WriteTextFile(const std::wstring& path, const std::string& data) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return false;
    bool ok = data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size();
    fclose(f);
    return ok;
}

static void BackupOnce(const std::wstring& path) {
    if (!FileExists(path)) return;
    std::wstring bak = path + L".vipern.bak";
    if (!FileExists(bak)) CopyFileW(path.c_str(), bak.c_str(), FALSE);
}

// ---------------------------------------------------------------------------
// Auto-updater (GitHub Releases)
// ---------------------------------------------------------------------------
static const wchar_t* kReleaseApiUrl =
    L"https://api.github.com/repos/shelby1ex/"
    L"Vipern---minecraft-bedrock-shader-and-animation-injector/releases/latest";
static const char* kUpdateAssetName = "VipernSetup.exe";

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n);
    return out;
}

struct WinHttpHandle {
    HINTERNET h = nullptr;
    ~WinHttpHandle() { if (h) WinHttpCloseHandle(h); }
    operator HINTERNET() const { return h; }
    HINTERNET* operator&() { return &h; }
};

// Minimal WinHTTP GET. Writes the body to `body` and/or `outFile`.
static bool HttpGet(const std::wstring& url, std::string* body,
    const std::wstring& outFile, std::atomic<int>* progress, std::wstring& err) {
    if (body) body->clear();
    if (progress) progress->store(-1);

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[4096]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = (DWORD)(sizeof(host) / sizeof(host[0]));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = (DWORD)(sizeof(path) / sizeof(path[0]));
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) {
        err = L"Invalid update URL";
        return false;
    }

    WinHttpHandle session, conn, req;
    session.h = WinHttpOpen(L"Vipern/" VIPERN_VERSION_W,
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) { err = L"WinHTTP could not start"; return false; }

    WinHttpSetTimeouts(session.h, 8000, 8000, 10000, 20000);
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(session.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));

    bool https = uc.nScheme == INTERNET_SCHEME_HTTPS;
    conn.h = WinHttpConnect(session.h, host, uc.nPort, 0);
    if (!conn.h) { err = L"Could not connect to GitHub"; return false; }

    req.h = WinHttpOpenRequest(conn.h, L"GET", path, nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0);
    if (!req.h) { err = L"Could not create the update request"; return false; }

    WinHttpAddRequestHeaders(req.h,
        L"User-Agent: Vipern-Updater\r\nAccept: application/vnd.github+json\r\n",
        (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

    if (!WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        err = L"Could not send the update request";
        return false;
    }
    if (!WinHttpReceiveResponse(req.h, nullptr)) {
        err = L"No response from GitHub";
        return false;
    }

    DWORD status = 0, statusLen = sizeof(status);
    if (!WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusLen, WINHTTP_NO_HEADER_INDEX)) {
        err = L"Could not read the update response";
        return false;
    }
    if (status < 200 || status >= 300) {
        err = L"GitHub returned HTTP " + std::to_wstring(status);
        return false;
    }

    DWORD total = 0, totalLen = sizeof(total);
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &total, &totalLen, WINHTTP_NO_HEADER_INDEX);

    FILE* f = nullptr;
    if (!outFile.empty()) {
        if (_wfopen_s(&f, outFile.c_str(), L"wb") != 0 || !f) {
            err = L"Could not create the update file";
            return false;
        }
    }

    std::vector<char> buf(65536);
    unsigned long long received = 0;
    bool ok = true;
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail)) { ok = false; err = L"Download was interrupted"; break; }
        if (avail == 0) break;
        DWORD chunk = (DWORD)std::min<size_t>(avail, buf.size());
        DWORD got = 0;
        if (!WinHttpReadData(req.h, buf.data(), chunk, &got)) { ok = false; err = L"Could not read the download"; break; }
        if (got == 0) break;
        if (body) body->append(buf.data(), got);
        if (f && fwrite(buf.data(), 1, got, f) != got) { ok = false; err = L"Could not write the update file"; break; }
        received += got;
        if (progress && total > 0)
            progress->store((int)std::min<unsigned long long>(100, received * 100 / total));
    }
    if (f) fclose(f);
    if (!ok && !outFile.empty()) DeleteFileW(outFile.c_str());
    return ok;
}

// Finds `"key"` at/after `from`, reads a JSON string value and unescapes the
// common escapes GitHub uses. Returns false when the key is missing.
static bool JsonString(const std::string& s, size_t from, const char* key,
    std::string& out, size_t* after = nullptr) {
    std::string k = "\"";
    k += key;
    k += "\"";
    size_t p = s.find(k, from);
    if (p == std::string::npos) return false;
    p = s.find(':', p + k.size());
    if (p == std::string::npos) return false;
    p++;
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r' || s[p] == '\n')) p++;
    if (p >= s.size() || s[p] != '"') return false;
    p++;
    out.clear();
    while (p < s.size() && s[p] != '"') {
        if (s[p] == '\\' && p + 1 < s.size()) {
            char c = s[p + 1];
            if (c == '/') out += '/';
            else if (c == 'n') out += '\n';
            else if (c == 'r') out += '\r';
            else if (c == 't') out += '\t';
            else if (c == 'u') { p += 6; continue; }
            else out += c;
            p += 2;
            continue;
        }
        out += s[p++];
    }
    if (p < s.size()) p++;
    if (after) *after = p;
    return true;
}

struct SemVer { int major = 0, minor = 0, patch = 0; };

static bool ParseVersion(const std::string& text, SemVer& v) {
    std::string s = text;
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(0, 1);
    size_t cut = s.find_first_of("-+ ");
    if (cut != std::string::npos) s = s.substr(0, cut);
    v = SemVer{};
    int got = sscanf_s(s.c_str(), "%d.%d.%d", &v.major, &v.minor, &v.patch);
    return got >= 1;
}

static int CompareVersion(const SemVer& a, const SemVer& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    return 0;
}

static void UpdateFailed(const std::wstring& why) {
    {
        std::lock_guard<std::mutex> lock(g_updateMutex);
        g_updateError = ToUtf8(why);
    }
    bool manual = g_updateManual;
    g_updateState = manual ? UpdateState::Failed : UpdateState::Idle;
    Log(LogLevel::Warn, "Update check failed: " + ToUtf8(why));
}

// Fetch the latest release tag and the VipernSetup.exe download URL.
static bool FetchLatestRelease(std::string& tag, std::string& url, std::wstring& err) {
    std::string json;
    if (!HttpGet(kReleaseApiUrl, &json, L"", nullptr, err)) return false;
    if (!JsonString(json, 0, "tag_name", tag)) {
        err = L"The latest release has no tag";
        return false;
    }

    url.clear();
    size_t pos = 0;
    for (;;) {
        std::string name;
        size_t afterName = 0;
        if (!JsonString(json, pos, "name", name, &afterName)) break;
        if (name == kUpdateAssetName &&
            JsonString(json, afterName, "browser_download_url", url))
            break;
        pos = afterName;
    }
    if (url.empty()) {
        err = L"VipernSetup.exe is missing from the latest release";
        return false;
    }
    return true;
}

static bool DownloadUpdate(const std::string& url, std::wstring& file,
    std::atomic<int>* progress, std::wstring& err) {
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    file = JoinPath(tmp, L"VipernSetup.exe");
    DeleteFileW(file.c_str());
    if (progress) progress->store(0);
    if (!HttpGet(Utf8ToWide(url), nullptr, file, progress, err)) {
        DeleteFileW(file.c_str());
        return false;
    }
    if (progress) progress->store(100);
    return true;
}

static bool RunUpdateInstaller(const std::wstring& file, std::wstring& err) {
    std::wstring args =
        L"/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /RESTARTAPPLICATIONS";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpVerb = L"open";
    sei.lpFile = file.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        err = L"Could not start the downloaded installer";
        return false;
    }
    if (sei.hProcess) CloseHandle(sei.hProcess);
    return true;
}

static void StartUpdateCheck(bool manual) {
    UpdateState st = g_updateState.load();
    if (st == UpdateState::Checking || st == UpdateState::Downloading ||
        st == UpdateState::Ready || st == UpdateState::Available)
        return;
    g_updateManual = manual;
    g_updateState = UpdateState::Checking;
    {
        std::lock_guard<std::mutex> lock(g_updateMutex);
        g_updateError.clear();
    }
    Log(LogLevel::Info, manual ? "Checking for updates..." :
        "Checking for updates in the background...");

    std::thread([] {
        std::string tag, url;
        std::wstring err;
        if (!FetchLatestRelease(tag, url, err)) {
            UpdateFailed(err);
            return;
        }

        SemVer remote{}, local{};
        ParseVersion(tag, remote);
        ParseVersion(kAppVersion, local);
        if (CompareVersion(remote, local) <= 0) {
            Log(LogLevel::Ok,
                std::string("Vipern is up to date (v") + kAppVersion + ").");
            g_updateState = UpdateState::Idle;
            return;
        }

        {
            std::lock_guard<std::mutex> lock(g_updateMutex);
            g_updateVersion = tag;
            g_updateUrl = url;
        }
        g_updateState = UpdateState::Available;
        Log(LogLevel::Ok, "Update available: " + tag + ".");
    }).detach();
}

static void StartUpdateDownload() {
    if (g_updateState.load() != UpdateState::Available) return;

    std::string url;
    {
        std::lock_guard<std::mutex> lock(g_updateMutex);
        url = g_updateUrl;
    }
    if (url.empty()) return;

    g_updateState = UpdateState::Downloading;
    g_updateProgress = 0;
    Log(LogLevel::Info, "Downloading the Vipern update...");

    std::thread([url] {
        std::wstring file, err;
        if (!DownloadUpdate(url, file, &g_updateProgress, err)) {
            UpdateFailed(err.empty() ? L"The update download failed" : err);
            return;
        }

        g_updateState = UpdateState::Ready;
        Log(LogLevel::Ok, "Update downloaded. Starting the installer...");
        if (!RunUpdateInstaller(file, err)) {
            UpdateFailed(err);
            return;
        }
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }).detach();
}

// ---------------------------------------------------------------------------
// Launcher settings (plain key=value file)
// ---------------------------------------------------------------------------
static std::wstring SettingsPath() {
    wchar_t appdata[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appdata))) return L"";
    std::wstring dir = JoinPath(appdata, L"Vipern");
    CreateDirectoryW(dir.c_str(), nullptr);
    return JoinPath(dir, L"settings.ini");
}

static int SettingsValue(const std::string& text, const char* key, int def) {    size_t p = 0;
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(p, e - p);
        size_t eq = line.find('=');
        if (eq != std::string::npos) {
            std::string k = line.substr(0, eq);
            while (!k.empty() && (k.back() == '\r' || k.back() == ' ' || k.back() == '\t'))
                k.pop_back();
            if (k == key) return atoi(line.c_str() + eq + 1);
        }
        p = e + 1;
    }
    return def;
}

static void SaveSettings();

static void LoadSettings() {
    std::wstring path = SettingsPath();
    std::string text;
    if (path.empty() || !ReadTextFile(path, text)) return;
    g_cfg.shader = SettingsValue(text, "shader", 1) != 0;
    g_cfg.animations = g_cfg.shader;  // shader and animations share one pack
    g_cfg.forceFancy = SettingsValue(text, "force_fancy", 1) != 0;
    g_cfg.autoInject = SettingsValue(text, "auto_inject", 1) != 0;
    g_cfg.closeAfterInject = SettingsValue(text, "close_after_inject", 0) != 0;
    g_cfg.checkUpdates = SettingsValue(text, "check_updates", 1) != 0;
    g_cfg.minimap = SettingsValue(text, "minimap", 0) != 0;
    g_cfg.settingsVersion = SettingsValue(text, "settings_version", 0);

    // One-time migration. Older builds defaulted auto-inject to off, so any
    // Minecraft launch outside the big "Inject Shader" button (the small
    // "Launch" link, the Start menu, the Xbox app) loaded the resource pack -
    // animations - but never injected the shader. That is the "animations work
    // but the shader is gone" flip-flop. Turn auto-inject on once here.
    if (SettingsValue(text, "settings_version", 0) < 1) {
        g_cfg.autoInject = true;
        g_cfg.settingsVersion = 1;
        SaveSettings();
    }
}

static void SaveSettings() {
    std::wstring path = SettingsPath();
    if (path.empty()) return;
    char buf[256];
    snprintf(buf, sizeof(buf),
        "shader=%d\nanimations=%d\nforce_fancy=%d\n"
        "auto_inject=%d\nclose_after_inject=%d\ncheck_updates=%d\n"
        "minimap=%d\nsettings_version=%d\n",
        g_cfg.shader ? 1 : 0, g_cfg.animations ? 1 : 0,
        g_cfg.forceFancy ? 1 : 0, g_cfg.autoInject ? 1 : 0,
        g_cfg.closeAfterInject ? 1 : 0, g_cfg.checkUpdates ? 1 : 0,
        g_cfg.minimap ? 1 : 0, g_cfg.settingsVersion);
    WriteTextFile(path, buf);
}

static bool CopyDirRecursive(const std::wstring& src, const std::wstring& dst) {
    if (!PathIsDir(src)) return false;
    EnsureDir(dst);
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((src + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring s = JoinPath(src, fd.cFileName);
        std::wstring d = JoinPath(dst, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!CopyDirRecursive(s, d)) ok = false;
        } else if (!CopyFileW(s.c_str(), d.c_str(), FALSE)) {
            ok = false;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

static std::wstring PackSourceDir(const wchar_t* folder) {
    std::wstring p = JoinPath(JoinPath(g_exeDir, L"assets\\packs"), folder);
    if (PathIsDir(p)) return p;
    p = JoinPath(JoinPath(g_exeDir, L"..\\assets\\packs"), folder);
    return PathIsDir(p) ? p : L"";
}

static void RemoveDirRecursive(const std::wstring& path) {
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((path + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring p = JoinPath(path, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                RemoveDirRecursive(p);
            } else {
                SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(p.c_str());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(path.c_str());
}

// Reads the first pack version from a manifest. Supports both
// "version": [x, y, z] and the format_version 3 form "version": "x.y.z".
static bool ReadPackVersion(const std::wstring& manifest, int v[3]) {
    std::string text;
    if (!ReadTextFile(manifest, text)) return false;
    size_t p = text.find("\"version\"");
    if (p == std::string::npos) return false;
    p = text.find(':', p);
    if (p == std::string::npos) return false;
    p++;
    while (p < text.size() && (text[p] == ' ' || text[p] == '\t' ||
                               text[p] == '\r' || text[p] == '\n'))
        p++;
    if (p >= text.size()) return false;

    if (text[p] == '[') {
        size_t e = text.find(']', p);
        if (e == std::string::npos) return false;
        std::string arr = text.substr(p, e - p + 1);
        return sscanf_s(arr.c_str(), "[%d,%d,%d]", &v[0], &v[1], &v[2]) == 3;
    }
    if (text[p] == '"') {
        size_t e = text.find('"', p + 1);
        if (e == std::string::npos) return false;
        std::string ver = text.substr(p + 1, e - p - 1);
        return sscanf_s(ver.c_str(), "%d.%d.%d", &v[0], &v[1], &v[2]) == 3;
    }
    return false;
}

// Installs or refreshes a bundled pack. `updated` is set when files were
// copied because the installed copy was missing or a different version.
static bool InstallPack(const std::wstring& comjRoot, const wchar_t* folder,
    bool* updated = nullptr) {
    if (updated) *updated = false;
    std::wstring dest = JoinPath(JoinPath(comjRoot, L"resource_packs"), folder);
    std::wstring src = PackSourceDir(folder);
    if (src.empty()) return FileExists(JoinPath(dest, L"manifest.json"));

    int sv[3]{}, dv[3]{};
    bool haveSrc = ReadPackVersion(JoinPath(src, L"manifest.json"), sv);
    bool haveDst = ReadPackVersion(JoinPath(dest, L"manifest.json"), dv);
    if (haveDst) {
        if (!haveSrc) return true;  // keep whatever the user already has
        if (sv[0] == dv[0] && sv[1] == dv[1] && sv[2] == dv[2]) return true;
    }

    if (PathIsDir(dest)) RemoveDirRecursive(dest);
    bool ok = CopyDirRecursive(src, dest);
    if (ok && updated) *updated = true;
    return ok;
}

// Remove every JSON object that references `uuid` from an array text.
static bool RemovePackEntry(std::string& text, const char* uuid) {
    bool changed = false;
    while (true) {
        size_t id = text.find(uuid);
        if (id == std::string::npos) break;
        size_t ob = text.rfind('{', id);
        if (ob == std::string::npos) break;
        size_t cb = text.find('}', id);
        if (cb == std::string::npos) break;
        size_t end = cb + 1;

        // Swallow the separating comma and surrounding whitespace too.
        size_t scan = end;
        while (scan < text.size() && (text[scan] == ' ' || text[scan] == '\t' ||
                                      text[scan] == '\r' || text[scan] == '\n'))
            scan++;
        if (scan < text.size() && text[scan] == ',') {
            end = scan + 1;
        } else {
            size_t back = ob;
            while (back > 0 && (text[back - 1] == ' ' || text[back - 1] == '\t' ||
                                text[back - 1] == '\r' || text[back - 1] == '\n'))
                back--;
            if (back > 0 && text[back - 1] == ',') ob = back - 1;
        }
        text.erase(ob, end - ob);
        changed = true;
    }
    return changed;
}

static std::string PackEntryJson(const char* uuid, const char* version, const char* subpack) {
    std::string e = "\t{\n\t\t\"pack_id\" : \"";
    e += uuid;
    e += "\",\n";
    if (subpack && *subpack) {
        e += "\t\t\"subpack\" : \"";
        e += subpack;
        e += "\",\n";
    }
    e += "\t\t\"version\" : ";
    e += version;
    e += "\n\t}";
    return e;
}

// Rewrites global_resource_packs.json so it contains exactly the Vipern packs
// that are currently enabled, preserving any unrelated user entries.
static bool SyncPackInGlobal(const std::wstring& comjRoot) {
    std::wstring mp = JoinPath(comjRoot, L"minecraftpe");
    if (!PathIsDir(mp)) return false;
    std::wstring path = JoinPath(mp, L"global_resource_packs.json");
    std::string text;
    if (!ReadTextFile(path, text)) text = "[]";

    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF &&
        (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
        text.erase(0, 3);

    // Drop Vipern-managed entries, the old split packs and the retired
    // SoftEye pack.
    RemovePackEntry(text, kLegacyPackUuid);
    RemovePackEntry(text, kOldShaderPackUuid);
    RemovePackEntry(text, kOldAnimPackUuid);
    RemovePackEntry(text, kShaderPackUuid);
    RemovePackEntry(text, kMinimapPackUuid);

    size_t lb = text.find('[');
    size_t rb = text.find_last_of(']');
    std::string body = (lb != std::string::npos && rb != std::string::npos && rb > lb)
        ? text.substr(lb + 1, rb - lb - 1) : std::string();
    auto trim = [](std::string& s) {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n' ||
                              s.back() == '\t' || s.back() == ' '))
            s.pop_back();
        size_t b = 0;
        while (b < s.size() && (s[b] == '\r' || s[b] == '\n' ||
                                s[b] == '\t' || s[b] == ' '))
            b++;
        if (b) s.erase(0, b);
    };
    trim(body);

    std::vector<std::string> entries;
    if (g_cfg.shader || g_cfg.animations)
        entries.push_back(PackEntryJson(kShaderPackUuid, kShaderPackVersion, nullptr));
    if (g_cfg.minimap)
        entries.push_back(PackEntryJson(kMinimapPackUuid, kMinimapPackVersion, nullptr));

    std::string out = "[\n";
    if (!body.empty()) out += body;
    for (size_t i = 0; i < entries.size(); i++) {
        if (!body.empty() || i > 0) out += ",";
        out += "\n" + entries[i];
    }
    if (!body.empty() || !entries.empty()) out += "\n";
    out += "]\n";

    BackupOnce(path);
    return WriteTextFile(path, out);
}

// Vibrant Visuals (2) and Ray Tracing (3) replace the forward shader.
// Fancy (1) is the mode the forward RenderDragon shader needs.
static bool SetFancyGraphics(const std::wstring& comjRoot, bool& changed) {
    changed = false;
    std::wstring path = JoinPath(JoinPath(comjRoot, L"minecraftpe"), L"options.txt");
    std::string text;
    if (!ReadTextFile(path, text)) return false;

    std::string out = text;
    bool modified = false;
    const char* modes[] = { "graphics_mode:2", "graphics_mode:3" };
    for (const char* pat : modes) {
        size_t len = strlen(pat);
        size_t pos = 0;
        while ((pos = out.find(pat, pos)) != std::string::npos) {
            size_t after = pos + len;
            if (after == out.size() || out[after] == '\r' || out[after] == '\n') {
                out.replace(pos, len, "graphics_mode:1");
                modified = true;
            }
            pos += strlen("graphics_mode:1");
        }
    }
    if (!modified) return true;

    BackupOnce(path);
    changed = true;
    return WriteTextFile(path, out);
}

// Some old worlds still list the retired split shader/anim packs (SoftEye and
// the old separate Vipern packs) at the world level. A world-level pack
// overrides the global one, so such a world renders that pack's materials
// instead of Vipern - the shader looks "gone" only in those worlds. Strip the
// stale entries from every world_resource_packs.json.
static void RemoveStaleWorldPacks(const std::wstring& comjRoot) {
    std::wstring worlds = JoinPath(comjRoot, L"minecraftWorlds");
    if (!PathIsDir(worlds)) return;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((worlds + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    int cleaned = 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring path =
            JoinPath(JoinPath(worlds, fd.cFileName), L"world_resource_packs.json");
        std::string text;
        if (!ReadTextFile(path, text)) continue;
        bool changed = false;
        for (const char* uuid : { kLegacyPackUuid, kOldShaderPackUuid, kOldAnimPackUuid }) {
            if (RemovePackEntry(text, uuid)) changed = true;
        }
        if (changed) {
            BackupOnce(path);
            if (WriteTextFile(path, text)) cleaned++;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (cleaned > 0)
        Log(LogLevel::Info,
            "Removed old shader packs from " + std::to_string(cleaned) + " world(s).");
}

static void EnsurePackSetup(bool gameRunning) {
    std::vector<std::wstring> roots = FindComMojangRoots();
    if (roots.empty()) {
        Log(LogLevel::Warn,
            "Minecraft data folder not found. Enable the packs in Global Resources manually.");
        return;
    }

    const bool wantPack = g_cfg.shader || g_cfg.animations;
    bool packOk = !wantPack;
    bool synced = false, fancyChanged = false;

    for (const auto& root : roots) {
        std::wstring rp = JoinPath(root, L"resource_packs");
        if (PathIsDir(rp)) {
            // The old split packs must not stay installed: they would override
            // the merged pack's materials as a second resource pack.
            bool removedOld = false;
            for (const wchar_t* old : { kOldShaderPackFolder, kOldAnimPackFolder }) {
                std::wstring stale = JoinPath(rp, old);
                if (PathIsDir(stale)) {
                    RemoveDirRecursive(stale);
                    removedOld = true;
                }
            }
            if (removedOld)
                Log(LogLevel::Info, "Removed the old split shader/animation packs.");

            if (wantPack) {
                bool updated = false;
                if (InstallPack(root, kShaderPackFolder, &updated)) {
                    packOk = true;
                    if (updated)
                        Log(LogLevel::Ok,
                            std::string("Installed the ") + kShaderPackName + " pack.");
                }
            }

            // The minimap is its own pack. It is installed only while it is
            // switched on, so turning it off leaves no pack behind for the game
            // to load, and turning it back on never reinstalls the big pack.
            if (g_cfg.minimap) {
                bool updated = false;
                if (InstallPack(root, kMinimapPackFolder, &updated)) {
                    if (updated)
                        Log(LogLevel::Ok,
                            std::string("Installed the ") + kMinimapPackName + " pack.");
                } else {
                    Log(LogLevel::Warn,
                        std::string(kMinimapPackName) +
                        " pack is not bundled; copy it into resource_packs.");
                }
            } else {
                std::wstring stale = JoinPath(rp, kMinimapPackFolder);
                if (PathIsDir(stale)) {
                    RemoveDirRecursive(stale);
                    Log(LogLevel::Info, "Removed the optional minimap pack.");
                }
            }
        }
        if (PathIsDir(JoinPath(root, L"minecraftpe"))) {
            if (SyncPackInGlobal(root)) synced = true;
            if (g_cfg.forceFancy) {
                bool changed = false;
                if (SetFancyGraphics(root, changed) && changed) fancyChanged = true;
            }
        }
        RemoveStaleWorldPacks(root);
    }

    if (wantPack && !packOk)
        Log(LogLevel::Warn,
            std::string(kShaderPackName) +
            " pack missing and could not be installed. Copy it into resource_packs.");

    if (synced) {
        if (!wantPack) {
            Log(LogLevel::Ok, "Vipern pack disabled in Global Resources.");
        } else {
            Log(LogLevel::Ok,
                std::string("Active in Global Resources: ") + kShaderPackName + ".");
        }
        if (g_cfg.minimap)
            Log(LogLevel::Ok,
                std::string("Also active: ") + kMinimapPackName + " (separate pack).");
    } else {
        Log(LogLevel::Warn,
            "Could not update global_resource_packs.json. Enable the Vipern pack manually.");
    }

    if (fancyChanged) {
        Log(LogLevel::Info, gameRunning
            ? "Graphics mode set to Fancy for the next launch (Vibrant Visuals off)."
            : "Graphics mode set to Fancy (Vibrant Visuals off).");
    }
    if (gameRunning && (synced || fancyChanged))
        Log(LogLevel::Warn,
            "Restart Minecraft once so pack and graphics changes take effect.");
}

static void StartApplySettings() {
    if (g_busy.exchange(true)) return;
    std::thread([]() {
        EnsurePackSetup(false);
        g_busy = false;
    }).detach();
}

static void OpenResourcePacksFolder() {
    for (const auto& root : FindComMojangRoots()) {
        std::wstring p = JoinPath(root, L"resource_packs");
        if (PathIsDir(p)) {
            ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
    }
    Log(LogLevel::Warn, "Resource packs folder not found.");
}

static bool EnableDebugPrivilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
        return false;
    LUID luid{};
    bool ok = false;
    if (LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        ok = AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr) != FALSE;
    }
    CloseHandle(token);
    return ok;
}

static bool IsAdmin() {
    BOOL admin = FALSE;
    PSID sid = nullptr;
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
        0, 0, 0, 0, 0, 0, &sid)) {
        CheckTokenMembership(nullptr, sid, &admin);
        FreeSid(sid);
    }
    return admin != FALSE;
}

// Grant read/execute to UWP app containers so LoadLibrary works inside Minecraft.
static void GrantAppContainerAccess(const std::wstring& path, bool isDir) {
    PSID sidAll = nullptr, sidRestricted = nullptr;
    ConvertStringSidToSidW(L"S-1-15-2-1", &sidAll);
    ConvertStringSidToSidW(L"S-1-15-2-2", &sidRestricted);

    EXPLICIT_ACCESS_W ea[2]{};
    int n = 0;
    auto add = [&](PSID sid) {
        if (!sid) return;
        ea[n].grfAccessPermissions = GENERIC_READ | GENERIC_EXECUTE;
        ea[n].grfAccessMode = SET_ACCESS;
        ea[n].grfInheritance = isDir ? (SUB_CONTAINERS_AND_OBJECTS_INHERIT) : NO_INHERITANCE;
        ea[n].Trustee.TrusteeForm = TRUSTEE_IS_SID;
        ea[n].Trustee.TrusteeType = TRUSTEE_IS_GROUP;
        ea[n].Trustee.ptstrName = (LPWSTR)sid;
        n++;
    };
    add(sidAll);
    add(sidRestricted);
    if (n == 0) return;

    PACL oldAcl = nullptr, newAcl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION, nullptr, nullptr, &oldAcl, nullptr, &sd) == ERROR_SUCCESS) {
        if (SetEntriesInAclW(n, ea, oldAcl, &newAcl) == ERROR_SUCCESS) {
            SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT,
                DACL_SECURITY_INFORMATION, nullptr, nullptr, newAcl, nullptr);
        }
    }
    if (newAcl) LocalFree(newAcl);
    if (sd) LocalFree(sd);
    if (sidAll) LocalFree(sidAll);
    if (sidRestricted) LocalFree(sidRestricted);
}

static McStatus QueryMcStatus() {
    McStatus s;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return s;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"Minecraft.Windows.exe") == 0) {
                s.running = true;
                s.pid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    if (!s.running) return s;

    auto loaded = [&](const wchar_t* name) -> bool {
        HANDLE ms = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, s.pid);
        if (ms == INVALID_HANDLE_VALUE) return false;
        MODULEENTRY32W me{};
        me.dwSize = sizeof(me);
        bool found = false;
        if (Module32FirstW(ms, &me)) {
            do {
                if (_wcsicmp(me.szModule, name) == 0) { found = true; break; }
            } while (Module32NextW(ms, &me));
        }
        CloseHandle(ms);
        return found;
    };
    s.shaderLoaded = loaded(L"vipern.dll");
    return s;
}

static std::wstring StageDll(const std::wstring& sourceName, const wchar_t* targetName) {
    std::wstring src = JoinPath(g_exeDir, sourceName);
    if (!FileExists(src)) return L"";
    wchar_t programData[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"ProgramData", programData, MAX_PATH)) return src;
    std::wstring stageDir = JoinPath(programData, L"Vipern\\inject");
    EnsureDir(stageDir);
    GrantAppContainerAccess(stageDir, true);
    std::wstring dst = JoinPath(stageDir, targetName);
    if (!CopyFileW(src.c_str(), dst.c_str(), FALSE)) {
        if (!FileExists(dst)) return src;
    }
    GrantAppContainerAccess(dst, false);
    return dst;
}

static bool WaitForMc(DWORD timeoutMs, McStatus& out) {
    auto start = std::chrono::steady_clock::now();
    while (std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start).count() < (long long)timeoutMs) {
        out = QueryMcStatus();
        if (out.running) return true;
        Sleep(500);
    }
    out = QueryMcStatus();
    return out.running;
}

static bool LaunchMinecraft() {
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IApplicationActivationManager* mgr = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER,
        IID_PPV_ARGS(&mgr));
    bool launched = false;
    if (SUCCEEDED(hr) && mgr) {
        DWORD pid = 0;
        hr = mgr->ActivateApplication(L"Microsoft.MinecraftUWP_8wekyb3d8bbwe!Game", nullptr,
            AO_NONE, &pid);
        launched = SUCCEEDED(hr);
        if (!launched) {
            char b[128];
            snprintf(b, sizeof(b), "ActivateApplication failed (0x%08X).", (unsigned)hr);
            Log(LogLevel::Warn, b);
        }
        mgr->Release();
    }
    if (!launched) {
        HINSTANCE r = ShellExecuteW(nullptr, L"open",
            L"shell:AppsFolder\\Microsoft.MinecraftUWP_8wekyb3d8bbwe!Game", nullptr, nullptr, SW_SHOWNORMAL);
        launched = (INT_PTR)r > 32;
        if (!launched) {
            char b[128];
            snprintf(b, sizeof(b), "ShellExecute failed (%lld).", (long long)(INT_PTR)r);
            Log(LogLevel::Warn, b);
        }
    }
    if (SUCCEEDED(hrInit)) CoUninitialize();
    return launched;
}

static bool IsDllLoadedInPid(DWORD pid, const wchar_t* name) {
    HANDLE ms = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (ms == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    bool found = false;
    if (Module32FirstW(ms, &me)) {
        do {
            if (_wcsicmp(me.szModule, name) == 0) { found = true; break; }
        } while (Module32NextW(ms, &me));
    }
    CloseHandle(ms);
    return found;
}

static bool InjectDll(DWORD pid, const std::wstring& dllPath, const wchar_t* moduleName,
    std::string& error) {
    if (dllPath.empty() || !FileExists(dllPath)) {
        error = "DLL file not found.";
        return false;
    }
    if (IsDllLoadedInPid(pid, moduleName)) {
        error = "Already loaded.";
        return true;
    }

    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
        PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
    if (!proc) {
        char b[160];
        snprintf(b, sizeof(b), "OpenProcess failed (%lu). Run Vipern as administrator.", GetLastError());
        error = b;
        return false;
    }

    SIZE_T bytes = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        error = "VirtualAllocEx failed.";
        CloseHandle(proc);
        return false;
    }
    bool ok = WriteProcessMemory(proc, remote, dllPath.c_str(), bytes, nullptr) != FALSE;
    if (!ok) error = "WriteProcessMemory failed.";

    HANDLE thread = nullptr;
    if (ok) {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        auto loadLib = (LPTHREAD_START_ROUTINE)GetProcAddress(k32, "LoadLibraryW");
        thread = CreateRemoteThread(proc, nullptr, 0, loadLib, remote, 0, nullptr);
        if (!thread) {
            char b[160];
            snprintf(b, sizeof(b), "CreateRemoteThread failed (%lu).", GetLastError());
            error = b;
            ok = false;
        }
    }

    if (thread) {
        WaitForSingleObject(thread, 10000);
        DWORD exitCode = 0;
        GetExitCodeThread(thread, &exitCode);
        CloseHandle(thread);
        if (exitCode == 0) {
            error = "LoadLibrary returned 0. The DLL may not be accessible to the app container.";
            ok = false;
        }
    }

    VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
    CloseHandle(proc);

    if (ok) {
        for (int i = 0; i < 20; i++) {
            if (IsDllLoadedInPid(pid, moduleName)) return true;
            Sleep(150);
        }
        error = "Injection thread completed but the module was not found.";
        return false;
    }
    return false;
}

static bool InjectOne(DWORD pid, const wchar_t* sourceName, const wchar_t* targetName,
    bool doInject, const char* label) {
    if (!doInject) return true;
    std::wstring stage = StageDll(sourceName, targetName);
    if (stage.empty()) {
        Log(LogLevel::Err, std::string(label) + " DLL is missing next to Vipern.exe (" +
            ToUtf8(sourceName) + ").");
        return false;
    }
    Log(LogLevel::Info, std::string("Injecting ") + label + ": " + ToUtf8(stage));
    std::string err;
    if (InjectDll(pid, stage, targetName, err)) {
        Log(LogLevel::Ok, std::string(label) + " injected" +
            (err == "Already loaded." ? " (already loaded)." : "."));
        return true;
    }
    Log(LogLevel::Err, std::string(label) + " injection failed: " + err);
    return false;
}

// Returns true when the shader injection succeeded.
static bool RunInjection(bool launchIfNeeded) {
    Log(LogLevel::Info, "--- injection requested ---");
    McStatus st = QueryMcStatus();
    // Install + activate the configured packs and make sure Vibrant Visuals
    // is not overriding the forward shader.
    EnsurePackSetup(st.running);
    if (!g_cfg.shader) {
        Log(LogLevel::Warn, "Shader injection skipped: the shader pack is disabled in Settings.");
        return false;
    }
    if (!st.running) {
        if (!launchIfNeeded) {
            Log(LogLevel::Err, "Minecraft is not running. Start it, then inject.");
            return false;
        }
        Log(LogLevel::Info, "Minecraft is not running. Launching it...");
        if (!LaunchMinecraft()) {
            Log(LogLevel::Err, "Could not launch Minecraft. Start it manually, then inject.");
            return false;
        }
        if (!WaitForMc(90000, st)) {
            Log(LogLevel::Err, "Timed out waiting for Minecraft.Windows.exe.");
            return false;
        }
        Log(LogLevel::Ok, "Minecraft started (pid " + std::to_string(st.pid) + ").");
        Sleep(4000);
    }

    bool ok = InjectOne(st.pid, L"vipern.dll", L"vipern.dll", true, "Shader");

    g_status = QueryMcStatus();
    Log(LogLevel::Info, "--- done ---");
    if (ok && g_cfg.closeAfterInject && g_hwnd) {
        Log(LogLevel::Info, "Closing launcher after successful injection.");
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }
    return ok;
}

static void StartInjection(bool launchIfNeeded = true) {
    if (g_busy.exchange(true)) return;
    std::thread([launchIfNeeded]() {
        RunInjection(launchIfNeeded);
        g_busy = false;
    }).detach();
}

// ---------------------------------------------------------------------------
// Startup shortcut
// ---------------------------------------------------------------------------
static std::wstring StartupShortcutPath() {
    wchar_t startup[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_STARTUP, nullptr, 0, startup))) return L"";
    return JoinPath(startup, L"Vipern.lnk");
}

static bool IsStartupEnabled() {
    std::wstring p = StartupShortcutPath();
    return !p.empty() && FileExists(p);
}

static bool SetStartupEnabled(bool enable) {
    std::wstring path = StartupShortcutPath();
    if (path.empty()) return false;
    if (!enable) return DeleteFileW(path.c_str()) != FALSE || GetLastError() == ERROR_FILE_NOT_FOUND;

    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&link)))) return false;
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    link->SetPath(exe);
    link->SetWorkingDirectory(g_exeDir.c_str());
    link->SetDescription(L"Vipern Launcher");
    bool ok = false;
    IPersistFile* pf = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&pf)))) {
        ok = SUCCEEDED(pf->Save(path.c_str(), TRUE));
        pf->Release();
    }
    link->Release();
    return ok;
}

// ---------------------------------------------------------------------------
// System stats
// ---------------------------------------------------------------------------
static float SampleCpuPercent() {
    static ULONGLONG prevIdle = 0, prevKernel = 0, prevUser = 0;
    FILETIME fi{}, fk{}, fu{};
    if (!GetSystemTimes(&fi, &fk, &fu)) return 0.0f;
    auto to64 = [](const FILETIME& ft) -> ULONGLONG {
        return ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    };
    ULONGLONG idle = to64(fi), kernel = to64(fk), user = to64(fu);
    if (prevKernel == 0) {
        prevIdle = idle; prevKernel = kernel; prevUser = user;
        return 0.0f;
    }
    ULONGLONG idleD = idle - prevIdle;
    ULONGLONG totalD = (kernel - prevKernel) + (user - prevUser);
    prevIdle = idle; prevKernel = kernel; prevUser = user;
    if (totalD == 0) return 0.0f;
    float cpu = (float)(totalD - idleD) * 100.0f / (float)totalD;
    return std::max(0.0f, std::min(cpu, 100.0f));
}

static float ProcessMemoryMB() {
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        return (float)pmc.WorkingSetSize / (1024.0f * 1024.0f);
    return 0.0f;
}

// ---------------------------------------------------------------------------
// Texture loading (WIC -> D3D11)
// ---------------------------------------------------------------------------
static bool LoadTextureFromFile(const wchar_t* filename, ID3D11Device* dev,
    ID3D11ShaderResourceView** outSrv, int* outW, int* outH) {
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    bool ok = false;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factory)))) return false;
    if (SUCCEEDED(factory->CreateDecoderFromFilename(filename, nullptr, GENERIC_READ,
        WICDecodeMetadataCacheOnLoad, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) &&
        SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
        SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        UINT w = 0, h = 0;
        converter->GetSize(&w, &h);
        const UINT stride = w * 4;
        std::vector<BYTE> pixels(stride * h);
        if (SUCCEEDED(converter->CopyPixels(nullptr, stride, (UINT)pixels.size(), pixels.data()))) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = w;
            desc.Height = h;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA sub{};
            sub.pSysMem = pixels.data();
            sub.SysMemPitch = stride;
            ID3D11Texture2D* tex = nullptr;
            if (SUCCEEDED(dev->CreateTexture2D(&desc, &sub, &tex)) && tex) {
                D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
                srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                srvDesc.Texture2D.MipLevels = 1;
                if (SUCCEEDED(dev->CreateShaderResourceView(tex, &srvDesc, outSrv))) {
                    *outW = (int)w;
                    *outH = (int)h;
                    ok = true;
                }
                tex->Release();
            }
        }
    }
    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    return ok;
}

// ---------------------------------------------------------------------------
// UI
// ---------------------------------------------------------------------------
static void SetupStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 0.0f;
    s.ChildRounding = 0.0f;
    s.FrameRounding = 3.0f;
    s.PopupRounding = 3.0f;
    s.ScrollbarRounding = 3.0f;
    s.GrabRounding = 3.0f;
    s.WindowBorderSize = 0.0f;
    s.ChildBorderSize = 0.0f;
    s.FrameBorderSize = 0.0f;
    s.ItemSpacing = ImVec2(0, 0);
    s.FramePadding = ImVec2(8, 5);
    s.ScrollbarSize = 8.0f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = ImVec4(0.902f, 0.929f, 0.953f, 1.00f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.486f, 0.525f, 0.561f, 1.00f);
    c[ImGuiCol_WindowBg] = ImVec4(0.141f, 0.157f, 0.169f, 1.00f);
    c[ImGuiCol_ChildBg] = ImVec4(0.141f, 0.157f, 0.169f, 1.00f);
    c[ImGuiCol_PopupBg] = ImVec4(0.141f, 0.157f, 0.169f, 1.00f);
    c[ImGuiCol_Border] = ImVec4(0.184f, 0.208f, 0.227f, 1.00f);
    c[ImGuiCol_FrameBg] = ImVec4(0.184f, 0.208f, 0.227f, 1.00f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.235f, 0.263f, 0.286f, 1.00f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.275f, 0.310f, 0.337f, 1.00f);
    c[ImGuiCol_Button] = ImVec4(0.275f, 0.380f, 0.494f, 1.00f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.322f, 0.439f, 0.565f, 1.00f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.231f, 0.325f, 0.424f, 1.00f);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0.110f, 0.122f, 0.133f, 1.00f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.235f, 0.263f, 0.286f, 1.00f);
}

static void LoadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    const char* arial = "C:\\Windows\\Fonts\\arial.ttf";
    const char* arialBold = "C:\\Windows\\Fonts\\arialbd.ttf";
    if (FileExists(L"C:\\Windows\\Fonts\\arial.ttf")) {
        g_fontBody = io.Fonts->AddFontFromFileTTF(arial, 12.0f);
        g_fontSmall = io.Fonts->AddFontFromFileTTF(arial, 10.5f);
        g_fontTiny = io.Fonts->AddFontFromFileTTF(arial, 10.0f);
        g_fontGreeting = io.Fonts->AddFontFromFileTTF(arial, 18.0f);
        g_fontButton = io.Fonts->AddFontFromFileTTF(arial, 13.0f);
        g_fontBig = io.Fonts->AddFontFromFileTTF(arial, 30.0f);
    }
    if (FileExists(L"C:\\Windows\\Fonts\\arialbd.ttf")) {
        g_fontButton = io.Fonts->AddFontFromFileTTF(arialBold, 13.0f);
        g_fontBig = io.Fonts->AddFontFromFileTTF(arialBold, 30.0f);
    }
    if (!g_fontBody) g_fontBody = io.Fonts->AddFontDefault();
    if (!g_fontSmall) g_fontSmall = g_fontBody;
    if (!g_fontTiny) g_fontTiny = g_fontBody;
    if (!g_fontButton) g_fontButton = g_fontBody;
    if (!g_fontGreeting) g_fontGreeting = g_fontBody;
    if (!g_fontBig) g_fontBig = g_fontGreeting;
    io.FontDefault = g_fontBody;
}

static void AddText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col,
    const char* text, float wrap = 0.0f) {
    dl->AddText(font, size, pos, col, text, nullptr, wrap);
}

static void AddTextCentered(ImDrawList* dl, ImFont* font, float size, ImVec2 center, ImU32 col,
    const char* text) {
    ImVec2 t = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    dl->AddText(font, size, ImVec2(center.x - t.x * 0.5f, center.y - t.y * 0.5f), col, text);
}

// Custom flat button in the original Nuklear style.
static bool DrawButton(ImDrawList* dl, const char* id, ImVec2 p, ImVec2 s, const char* label,
    bool enabled, bool primary) {
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton(id, s);
    bool clicked = ImGui::IsItemClicked(0) && enabled;
    bool hovered = ImGui::IsItemHovered() && enabled;
    bool held = ImGui::IsItemActive() && enabled;

    ImU32 bg = primary ? COL_ACCENT : IM_COL32(52, 59, 65, 255);
    ImU32 hov = primary ? COL_ACCENT_HOV : IM_COL32(66, 75, 82, 255);
    ImU32 act = primary ? COL_ACCENT_ACT : IM_COL32(44, 50, 55, 255);
    if (!enabled) {
        bg = IM_COL32(50, 57, 63, 255);
        hov = bg;
        act = bg;
    }
    ImU32 col = held ? act : (hovered ? hov : bg);
    dl->AddRectFilled(p, ImVec2(p.x + s.x, p.y + s.y), col, 4.0f);
    ImU32 txt = enabled ? IM_COL32(243, 247, 250, 255) : IM_COL32(140, 150, 158, 255);
    AddTextCentered(dl, g_fontButton, 13.0f,
        ImVec2(p.x + s.x * 0.5f, p.y + s.y * 0.5f), txt, label);
    return clicked;
}

static bool DrawLinkButton(ImDrawList* dl, const char* id, ImVec2 p, ImVec2 s, const char* label,
    ImU32 normal, ImU32 hover) {
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton(id, s);
    bool clicked = ImGui::IsItemClicked(0);
    bool hovered = ImGui::IsItemHovered();
    AddTextCentered(dl, g_fontSmall, 10.5f, ImVec2(p.x + s.x * 0.5f, p.y + s.y * 0.5f),
        hovered ? hover : normal, label);
    return clicked;
}

static void DrawStatusRow(ImDrawList* dl, float x, float y, float w, const char* label,
    const char* value, bool active) {
    AddText(dl, g_fontTiny, 10.0f, ImVec2(x, y), COL_MUTED, label);
    AddText(dl, g_fontBody, 12.0f, ImVec2(x, y + 13.0f), active ? COL_TEXT : COL_MUTED_DIM, value);
    dl->AddCircleFilled(ImVec2(x + w - 4.0f, y + 10.0f), 3.0f,
        active ? COL_ACTIVE : IM_COL32(74, 85, 94, 255), 10);
    dl->AddLine(ImVec2(x, y + 32.0f), ImVec2(x + w, y + 32.0f), COL_LINE, 1.0f);
}

static void DrawTextField(ImDrawList* dl, float x, float y, float w, const char* section,
    const char* text) {
    AddText(dl, g_fontTiny, 10.0f, ImVec2(x, y), COL_MUTED, section);
    AddText(dl, g_fontSmall, 10.5f, ImVec2(x, y + 14.0f), COL_TEXT_DIM, text, w);
}

// Footer update control: version, update state and the install/retry action.
static void DrawUpdateFooter(ImDrawList* dl, ImVec2 wp, float W) {
    UpdateState st = g_updateState.load();
    std::string version;
    {
        std::lock_guard<std::mutex> lock(g_updateMutex);
        version = g_updateVersion;
    }

    char label[160];
    ImU32 col = COL_MUTED;
    bool interactive = false;
    switch (st) {
        case UpdateState::Checking:
            snprintf(label, sizeof(label), "Checking for updates...");
            col = COL_MUTED_DIM;
            break;
        case UpdateState::Available:
            snprintf(label, sizeof(label), "Install update %s", version.c_str());
            col = COL_ACTIVE;
            interactive = true;
            break;
        case UpdateState::Downloading: {
            int p = g_updateProgress.load();
            if (p >= 0) snprintf(label, sizeof(label), "Downloading update... %d%%", p);
            else snprintf(label, sizeof(label), "Downloading update...");
            col = COL_ACTIVE;
            break;
        }
        case UpdateState::Ready:
            snprintf(label, sizeof(label), "Installing update...");
            col = COL_ACTIVE;
            break;
        case UpdateState::Failed:
            snprintf(label, sizeof(label), "Update check failed - retry");
            col = COL_RED;
            interactive = true;
            break;
        default:
            snprintf(label, sizeof(label), "Check for updates");
            interactive = true;
            break;
    }

    const float x = wp.x + W - 196.0f;
    const float y = wp.y + 446.0f;
    const float w = 172.0f, h = 20.0f;
    if (interactive) {
        if (DrawLinkButton(dl, "##update", ImVec2(x, y), ImVec2(w, h), label, col, COL_TEXT)) {
            if (st == UpdateState::Available) StartUpdateDownload();
            else StartUpdateCheck(true);
        }
    } else {
        AddTextCentered(dl, g_fontSmall, 10.5f, ImVec2(x + w * 0.5f, y + h * 0.5f), col, label);
    }
}

static const char* Greeting() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    if (st.wHour < 12) return "Good Morning";
    if (st.wHour < 18) return "Good Afternoon";
    return "Good Evening";
}

static void DrawSplash(ImDrawList* dl, ImVec2 wp, ImVec2 ws, float t) {
    // 1.25s hold, 0.45s fade out.
    float alpha = 1.0f;
    if (t > 1.25f) alpha = std::max(0.0f, 1.0f - (t - 1.25f) / 0.45f);
    if (alpha <= 0.0f) return;
    int a = (int)(alpha * 255.0f);

    dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), IM_COL32(20, 23, 26, a));
    if (g_splashTex && g_splashW > 0 && g_splashH > 0) {
        float scale = std::max(ws.x / (float)g_splashW, ws.y / (float)g_splashH);
        float dw = g_splashW * scale, dh = g_splashH * scale;
        dl->AddImage((ImTextureID)(intptr_t)g_splashTex,
            ImVec2(wp.x + (ws.x - dw) * 0.5f, wp.y + (ws.y - dh) * 0.5f),
            ImVec2(wp.x + (ws.x + dw) * 0.5f, wp.y + (ws.y + dh) * 0.5f),
            ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, a));
    }
    // Bottom gradient for legibility.
    dl->AddRectFilledMultiColor(ImVec2(wp.x, wp.y + ws.y - 150.0f),
        ImVec2(wp.x + ws.x, wp.y + ws.y),
        IM_COL32(10, 12, 14, 0), IM_COL32(10, 12, 14, 0),
        IM_COL32(10, 12, 14, (int)(205 * alpha)), IM_COL32(10, 12, 14, (int)(205 * alpha)));
    AddText(dl, g_fontBig, 30.0f, ImVec2(wp.x + 24.0f, wp.y + 356.0f),
        IM_COL32(236, 242, 246, a), "VIPERN");
    AddText(dl, g_fontSmall, 10.0f, ImVec2(wp.x + 26.0f, wp.y + 396.0f),
        IM_COL32(176, 188, 198, a), "RENDERDRAGON INJECTOR");
    // Loading bar.
    float barY = wp.y + ws.y - 10.0f;
    dl->AddRectFilled(ImVec2(wp.x, barY), ImVec2(wp.x + ws.x, barY + 2.0f),
        IM_COL32(46, 53, 59, a));
    float prog = std::min(1.0f, t / 1.25f);
    dl->AddRectFilled(ImVec2(wp.x, barY), ImVec2(wp.x + ws.x * prog, barY + 2.0f),
        IM_COL32(70, 97, 126, a));
}

// Settings overlay. Uses ImGui widgets so it stays readable and compact.
static ImVec2 g_settingsPos(-1.0f, -1.0f);
static ImVec2 g_settingsSize(424.0f, 552.0f);

static void DrawSettingsOverlay() {
    if (!g_showSettings) return;
    ImGuiIO& io = ImGui::GetIO();

    // First open (or after "Center window"): middle of the launcher, fully on
    // screen. After that the position is whatever the user dragged it to, and
    // it survives closing and reopening the window.
    if (g_settingsPos.x < 0.0f || g_settingsPos.y < 0.0f) {
        g_settingsPos = ImVec2(
            (io.DisplaySize.x - g_settingsSize.x) * 0.5f,
            (io.DisplaySize.y - g_settingsSize.y) * 0.5f);
    }
    // Keep a strip of the title bar reachable so it can never be lost off-screen.
    if (g_settingsPos.x < 60.0f - g_settingsSize.x) g_settingsPos.x = 60.0f - g_settingsSize.x;
    if (g_settingsPos.x > io.DisplaySize.x - 60.0f) g_settingsPos.x = io.DisplaySize.x - 60.0f;
    if (g_settingsPos.y < 0.0f) g_settingsPos.y = 0.0f;
    if (g_settingsPos.y > io.DisplaySize.y - 34.0f) g_settingsPos.y = io.DisplaySize.y - 34.0f;

    ImGui::SetNextWindowPos(g_settingsPos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(g_settingsSize, ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(388.0f, 320.0f), ImVec2(1400.0f, 1200.0f));
    if (g_focusSettings) {
        ImGui::SetNextWindowFocus();
        g_focusSettings = false;
    }

    const ImVec4 accent = ImGui::ColorConvertU32ToFloat4(COL_ACTIVE);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(28, 31, 34, 253));
    ImGui::PushStyleColor(ImGuiCol_TitleBg, IM_COL32(36, 40, 43, 255));
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, IM_COL32(45, 51, 57, 255));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(62, 70, 78, 255));
    ImGui::PushStyleColor(ImGuiCol_Text, COL_TEXT);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, COL_MUTED);
    ImGui::PushStyleColor(ImGuiCol_CheckMark, COL_ACTIVE);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(44, 50, 55, 255));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(55, 63, 70, 255));
    ImGui::PushStyleColor(ImGuiCol_Button, COL_ACCENT);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, COL_ACCENT_HOV);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, COL_ACCENT_ACT);
    ImGui::PushStyleColor(ImGuiCol_Header, COL_ACCENT);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, COL_ACCENT_HOV);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16, 14));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 6));

    bool open = true;
    ImGui::Begin("Vipern Settings", &open, ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoSavedSettings);

    // Remember where the user put it, and how big they made it.
    g_settingsPos = ImGui::GetWindowPos();
    g_settingsSize = ImGui::GetWindowSize();
    g_showSettings = open;

    bool changed = false;
    ImGui::TextColored(accent, "PACKS");
    ImGui::Separator();
    if (ImGui::Checkbox("Vipern shader + Actions & Stuff  (one merged pack)",
            &g_cfg.shader)) {
        g_cfg.animations = g_cfg.shader;
        changed = true;
    }

    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(COL_TEXT_DIM),
        "Newb Classic v16.57 shader and Actions & Stuff 1.1.39 in one pack.");
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(COL_MUTED),
        "Vanilla Experience - animations, mobs and held items only.");
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(COL_MUTED),
        "Block textures, menus and the main-menu panorama stay vanilla.");

    ImGui::Spacing();
    ImGui::TextColored(accent, "3D MINIMAP");
    ImGui::Separator();
    changed |= ImGui::Checkbox("Minimap 3D & Compass  (separate pack)",
        &g_cfg.minimap);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(COL_MUTED),
        "Its own resource pack, independent of the shader and animations.");
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(COL_MUTED),
        "Off removes it from Global Resources and deletes the installed copy.");
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(COL_MUTED),
        "PBR is stripped so it cannot switch Vibrant Visuals on.");

    ImGui::Spacing();
    ImGui::TextColored(accent, "GRAPHICS");
    ImGui::Separator();
    changed |= ImGui::Checkbox("Force Fancy graphics  (turns Vibrant Visuals off)",
        &g_cfg.forceFancy);

    ImGui::Spacing();
    ImGui::TextColored(accent, "BEHAVIOR");
    ImGui::Separator();
    changed |= ImGui::Checkbox("Auto-inject when Minecraft starts", &g_cfg.autoInject);
    changed |= ImGui::Checkbox("Close launcher after successful inject",
        &g_cfg.closeAfterInject);
    changed |= ImGui::Checkbox("Check for updates automatically", &g_cfg.checkUpdates);

    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, COL_MUTED);
    ImGui::TextWrapped("Pack changes take effect on the next inject or after Apply now. "
        "Fancy graphics needs a game restart.");
    ImGui::PopStyleColor();

    ImGui::Spacing();
    if (ImGui::Button("Apply now", ImVec2(120, 30))) {
        SaveSettings();
        Log(LogLevel::Info, "Applying pack settings...");
        StartApplySettings();
    }
    ImGui::SameLine();
    if (ImGui::Button("Open pack folder", ImVec2(150, 30))) {
        OpenResourcePacksFolder();
    }
    ImGui::SameLine();
    if (ImGui::Button("Center", ImVec2(80, 30))) {
        g_settingsPos = ImVec2(-1.0f, -1.0f);  // re-center on the next frame
    }
    if (changed) SaveSettings();

    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(14);
}

static void DrawUI() {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##root", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos();
    ImVec2 ws = io.DisplaySize;
    const float W = ws.x;
    const float H = ws.y;

    dl->AddRectFilled(wp, ImVec2(wp.x + W, wp.y + H), COL_BG);

    // Drag strip across the top (except the close button).
    ImGui::SetCursorScreenPos(wp);
    ImGui::InvisibleButton("##drag", ImVec2(W - 44.0f, 30.0f));
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0)) {
        ReleaseCapture();
        SendMessageW(g_hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    }

    // Close button.
    ImGui::SetCursorScreenPos(ImVec2(wp.x + W - 30.0f, wp.y + 7.0f));
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(255, 255, 255, 16));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(255, 255, 255, 28));
    if (ImGui::Button("x##close", ImVec2(22, 22))) {
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }
    ImGui::PopStyleColor(3);

    // Greeting.
    AddText(dl, g_fontGreeting, 18.0f, ImVec2(wp.x + 24.0f, wp.y + 47.0f), COL_TEXT, Greeting());

    // Intro paragraph, line positions matched to the original launcher.
    const float px = wp.x + 24.0f;
    const float py = wp.y + 92.0f;
    AddText(dl, g_fontBody, 12.0f, ImVec2(px, py),
        COL_TEXT_DIM, "One merged pack: Newb Classic v16.57 + Actions & Stuff 1.1.39.");
    AddText(dl, g_fontBody, 12.0f, ImVec2(px, py + 13.5f),
        COL_TEXT_DIM, "The shader and animations install and enable automatically.");
    AddText(dl, g_fontBody, 12.0f, ImVec2(px, py + 40.5f),
        COL_TEXT_DIM, "Vanilla Experience - animations, mobs and held items only.");
    AddText(dl, g_fontBody, 12.0f, ImVec2(px, py + 54.0f),
        COL_TEXT_DIM, "Blocks, menus and the main-menu panorama stay vanilla.");
    AddText(dl, g_fontBody, 12.0f, ImVec2(px, py + 67.5f),
        COL_TEXT_DIM, "Keep Graphics Mode on Fancy. Vipern injects the RenderDragon");
    AddText(dl, g_fontBody, 12.0f, ImVec2(px, py + 81.0f),
        COL_TEXT_DIM, "materials automatically. Windows PC only. Shader by shelby1ex.");

    // Right-hand status panel (uses the empty area of the original layout).
    {
        float sx = wp.x + 430.0f;
        float sy = wp.y + 47.0f;
        float sw = 186.0f;
        AddText(dl, g_fontTiny, 10.0f, ImVec2(sx, sy), COL_MUTED, "STATUS");

        char mcVal[64];
        if (g_status.running) snprintf(mcVal, sizeof(mcVal), "Running  (%lu)", g_status.pid);
        else snprintf(mcVal, sizeof(mcVal), "Not running");
        DrawStatusRow(dl, sx, sy + 22.0f, sw, "MINECRAFT", mcVal, g_status.running);
        DrawStatusRow(dl, sx, sy + 62.0f, sw, "SHADER",
            g_status.shaderLoaded ? "Injected" : "Not injected", g_status.shaderLoaded);
        char animVal[64];
        if (g_cfg.shader) snprintf(animVal, sizeof(animVal), "Merged");
        else snprintf(animVal, sizeof(animVal), "Disabled");
        DrawStatusRow(dl, sx, sy + 102.0f, sw, "ANIMATIONS", animVal, g_cfg.shader);

        std::string last;
        {
            std::lock_guard<std::mutex> lock(g_logMutex);
            last = g_lastMessage;
        }
        DrawTextField(dl, sx, sy + 148.0f, sw, "LAST EVENT", last.c_str());
    }

    // OPTIONS section.
    AddText(dl, g_fontTiny, 10.0f, ImVec2(wp.x + 24.0f, wp.y + 329.0f), COL_MUTED, "OPTIONS");

    // Launch on Start row (click anywhere on the row).
    {
        ImVec2 rp(wp.x + 24.0f, wp.y + 349.0f);
        ImGui::SetCursorScreenPos(rp);
        ImGui::InvisibleButton("##startup", ImVec2(180.0f, 20.0f));
        if (ImGui::IsItemClicked(0)) {
            bool next = !g_startup;
            if (SetStartupEnabled(next)) {
                g_startup = next;
                Log(LogLevel::Ok, next ? "Launch on Start enabled." : "Launch on Start disabled.");
            } else {
                Log(LogLevel::Err, "Could not update the startup shortcut.");
            }
        }
        bool hov = ImGui::IsItemHovered();
        dl->AddRectFilled(rp, ImVec2(rp.x + 14.0f, rp.y + 14.0f),
            g_startup ? COL_ACCENT : IM_COL32(0, 0, 0, 0), 2.0f);
        dl->AddRect(rp, ImVec2(rp.x + 14.0f, rp.y + 14.0f),
            g_startup ? COL_ACCENT_HOV : IM_COL32(86, 96, 104, 255), 2.0f);
        if (g_startup) {
            dl->AddLine(ImVec2(rp.x + 3.0f, rp.y + 7.0f), ImVec2(rp.x + 6.0f, rp.y + 10.5f),
                IM_COL32(240, 245, 248, 255), 1.6f);
            dl->AddLine(ImVec2(rp.x + 6.0f, rp.y + 10.5f), ImVec2(rp.x + 11.5f, rp.y + 3.5f),
                IM_COL32(240, 245, 248, 255), 1.6f);
        }
        AddText(dl, g_fontBody, 12.0f, ImVec2(rp.x + 24.0f, rp.y - 1.0f),
            hov ? COL_TEXT : COL_TEXT_DIM, "Launch on Start");
    }

    // CPU / MEM line.
    {
        static float cpu = 0.0f;
        static float mem = 0.0f;
        static auto lastSample = std::chrono::steady_clock::now();
        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastSample).count() > 800) {
            cpu = SampleCpuPercent();
            mem = ProcessMemoryMB();
            lastSample = now;
        }
        char stats[96];
        snprintf(stats, sizeof(stats), "CPU: %.1f%%  |  MEM: %.1f MB", cpu, mem);
        AddText(dl, g_fontSmall, 10.5f, ImVec2(wp.x + 24.0f, wp.y + 378.0f), COL_MUTED, stats);
    }

    // Bottom button: only the RenderDragon shader is injected.
    bool busy = g_busy.load();
    if (DrawButton(dl, "##inject_shader", ImVec2(wp.x + 22.0f, wp.y + 405.0f),
        ImVec2(386.0f, 46.0f), busy ? "Working..." : "Inject Shader", !busy, true)) {
        StartInjection();
    }

    // Secondary actions on the right, mirroring the original "Kill Vipern" row.
    if (DrawLinkButton(dl, "##settings", ImVec2(wp.x + 424.0f, wp.y + 408.0f),
        ImVec2(62.0f, 34.0f), "Settings", COL_MUTED, COL_TEXT)) {
        g_showSettings = true;
        g_focusSettings = true;
    }
    if (DrawLinkButton(dl, "##launch_mc", ImVec2(wp.x + 490.0f, wp.y + 408.0f),
        ImVec2(54.0f, 34.0f), "Play", COL_MUTED, COL_TEXT)) {
        // Launch AND inject. Starting the pack without the DLL is exactly the
        // "animations work but the shader is gone" state, so "Play" must never
        // take that path while the shader is enabled.
        if (g_cfg.shader) {
            StartInjection(true);
        } else {
            Log(LogLevel::Info, "Launching Minecraft...");
            if (LaunchMinecraft()) Log(LogLevel::Ok, "Launch request sent.");
            else Log(LogLevel::Err, "Launch failed. Open Minecraft manually.");
            g_lastStatusPoll = std::chrono::steady_clock::now() - std::chrono::seconds(10);
        }
    }
    if (DrawLinkButton(dl, "##kill", ImVec2(wp.x + 548.0f, wp.y + 408.0f),
        ImVec2(68.0f, 34.0f), "Kill Vipern", COL_MUTED, COL_RED)) {
        Log(LogLevel::Warn, "Kill Vipern requested. Closing launcher.");
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }

    // Footer.
    AddText(dl, g_fontTiny, 10.0f, ImVec2(wp.x + 24.0f, wp.y + 457.0f), COL_MUTED_DIM,
        ("Offline / singleplayer only  -  no combat automation  -  v" +
            std::string(kAppVersion)).c_str());
    DrawUpdateFooter(dl, wp, W);

    // Splash overlay on top.
    DrawSplash(dl, wp, ws, (float)ImGui::GetTime());

    ImGui::End();
    ImGui::PopStyleVar();

    DrawSettingsOverlay();
}

// ---------------------------------------------------------------------------
// Window / D3D
// ---------------------------------------------------------------------------
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;
    switch (msg) {
        case WM_SIZE:
            if (g_device && wParam != SIZE_MINIMIZED) {
                if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
                g_swap->ResizeBuffers(0, (UINT)LOWORD(lParam), (UINT)HIWORD(lParam), DXGI_FORMAT_UNKNOWN, 0);
                ID3D11Texture2D* back = nullptr;
                if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back))) && back) {
                    g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
                    back->Release();
                }
            }
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        case WM_CLOSE:
            g_running = false;
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

static bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &featureLevel, &g_context);
    if (res == DXGI_ERROR_UNSUPPORTED)
        res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &featureLevel, &g_context);
    if (FAILED(res)) return false;

    ID3D11Texture2D* back = nullptr;
    if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back))) && back) {
        g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
        back->Release();
    }
    return true;
}

static bool HasArg(int argc, wchar_t** argv, const wchar_t* name) {
    for (int i = 1; i < argc; i++) {
        if (_wcsicmp(argv[i], name) == 0) return true;
    }
    return false;
}

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    SetProcessDPIAware();
    g_exeDir = GetExeDir();
    LoadSettings();

    // Headless / CLI mode for testing and shortcuts.
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool cliShader = HasArg(argc, argv, L"--inject-shader") || HasArg(argc, argv, L"--inject");
    bool cliLaunch = HasArg(argc, argv, L"--launch");
    bool cliSetup = HasArg(argc, argv, L"--setup-shader");
    bool cliSettings = HasArg(argc, argv, L"--settings");
    bool cliCheckUpdate = HasArg(argc, argv, L"--check-update");
    bool cliUpdateNow = HasArg(argc, argv, L"--update-now");
    if (argv) LocalFree(argv);

    if (cliSettings) g_showSettings = true;

    if (cliCheckUpdate || cliUpdateNow) {
        std::string tag, url;
        std::wstring err;
        if (!FetchLatestRelease(tag, url, err)) {
            Log(LogLevel::Err, "Update check failed: " + ToUtf8(err));
            return 2;
        }
        SemVer remote{}, local{};
        ParseVersion(tag, remote);
        ParseVersion(kAppVersion, local);
        if (CompareVersion(remote, local) <= 0) {
            Log(LogLevel::Ok,
                std::string("Vipern is up to date (v") + kAppVersion + ").");
            return 0;
        }
        Log(LogLevel::Ok, "Update available: " + tag + ".");
        if (cliCheckUpdate) return 10;

        std::wstring file;
        if (!DownloadUpdate(url, file, nullptr, err)) {
            Log(LogLevel::Err, "Update download failed: " + ToUtf8(err));
            return 2;
        }
        Log(LogLevel::Ok, "Update downloaded. Starting the installer...");
        if (!RunUpdateInstaller(file, err)) {
            Log(LogLevel::Err, "Installer failed: " + ToUtf8(err));
            return 2;
        }
        return 0;
    }

    if (cliSetup) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        EnsurePackSetup(false);
        CoUninitialize();
        return 0;
    }
    if (cliShader || cliLaunch) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        EnableDebugPrivilege();
        bool ok = true;
        if (cliLaunch && !cliShader) {
            ok = LaunchMinecraft();
            return ok ? 0 : 2;
        }
        ok = RunInjection(true);
        CoUninitialize();
        return ok ? 0 : 2;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    EnableDebugPrivilege();
    g_startup = IsStartupEnabled();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC | CS_DROPSHADOW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    // Same resource as the exe icon, so taskbar / Alt-Tab / titlebar all match.
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"VipernLauncherClass";
    RegisterClassExW(&wc);

    const int width = 640, height = 472;
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    int x = (screenW - width) / 2;
    int y = (screenH - height) / 2;

    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"Vipern",
        WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, x, y, width, height,
        nullptr, nullptr, hInstance, nullptr);
    if (!g_hwnd) return 1;

    if (!CreateDeviceD3D(g_hwnd)) {
        DestroyWindow(g_hwnd);
        UnregisterClassW(wc.lpszClassName, hInstance);
        MessageBoxW(nullptr, L"Failed to initialize Direct3D 11.", L"Vipern", MB_ICONERROR);
        return 1;
    }

    DWM_WINDOW_CORNER_PREFERENCE pref = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(g_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));

    ShowWindow(g_hwnd, SW_SHOWDEFAULT);
    UpdateWindow(g_hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;
    SetupStyle();
    LoadFonts();
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);

    std::wstring splashPath = JoinPath(g_exeDir, L"assets\\splash.png");
    if (!FileExists(splashPath)) splashPath = JoinPath(g_exeDir, L"..\\assets\\splash.png");
    LoadTextureFromFile(splashPath.c_str(), g_device, &g_splashTex, &g_splashW, &g_splashH);
    std::wstring logoPath = JoinPath(g_exeDir, L"assets\\vipern.png");
    if (!FileExists(logoPath)) logoPath = JoinPath(g_exeDir, L"..\\assets\\vipern.png");
    LoadTextureFromFile(logoPath.c_str(), g_device, &g_logoTex, &g_logoW, &g_logoH);

    Log(LogLevel::Info, "Vipern Launcher ready.");
    Log(LogLevel::Info, IsAdmin() ? "Running as administrator." :
        "Not elevated - use the admin shortcut if injection fails.");
    if (g_cfg.checkUpdates) StartUpdateCheck(false);
    g_status = QueryMcStatus();
    g_lastStatusPoll = std::chrono::steady_clock::now();
    if (g_status.running) Log(LogLevel::Ok, "Minecraft detected (pid " + std::to_string(g_status.pid) + ").");
    else Log(LogLevel::Info, "Minecraft is not running.");

    while (g_running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) g_running = false;
        }
        if (!g_running) break;

        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - g_lastStatusPoll).count() > 1400) {
            g_status = QueryMcStatus();
            g_lastStatusPoll = now;
        }

        // Optional auto-inject: only when the shader is enabled, the game is
        // running, the module is not loaded yet, and nothing else is busy.
        if (g_cfg.shader && g_cfg.autoInject && !g_busy.load() &&
            g_status.running && !g_status.shaderLoaded) {
            if (std::chrono::duration_cast<std::chrono::seconds>(now - g_lastAutoInject).count() >= 15) {
                g_lastAutoInject = now;
                Log(LogLevel::Info, "Auto-inject: Minecraft detected, injecting shader...");
                StartInjection(false);
            }
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        DrawUI();
        ImGui::Render();

        const float clear[4] = { 36.0f / 255.0f, 40.0f / 255.0f, 43.0f / 255.0f, 1.0f };
        g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_context->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    if (g_logoTex) g_logoTex->Release();
    if (g_splashTex) g_splashTex->Release();
    if (g_rtv) g_rtv->Release();
    if (g_swap) g_swap->Release();
    if (g_context) g_context->Release();
    if (g_device) g_device->Release();

    DestroyWindow(g_hwnd);
    UnregisterClassW(wc.lpszClassName, hInstance);
    CoUninitialize();
    return 0;
}
