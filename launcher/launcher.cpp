// RoomSketch.exe (single file): unpacks the app (Qt DLLs, fonts, OpenVR) embedded as RCDATA 100 into
// %LOCALAPPDATA%\RoomSketch\app once per version, then starts app\RoomSketch.exe with the same arguments.
// SteamVR autostart registers the unpacked exe (the app writes its manifest next to itself).
#include <windows.h>
#include <compressapi.h>
#include <shlobj.h>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
namespace fs = std::filesystem;

static void fail(const wchar_t* msg) { MessageBoxW(nullptr, msg, L"RoomSketch", MB_ICONERROR); }

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(100), RT_RCDATA);
    HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
    const uint8_t* p = g ? (const uint8_t*)LockResource(g) : nullptr;
    DWORD size = r ? SizeofResource(nullptr, r) : 0;
    if (!p || size < 12 || memcmp(p, "RSPK", 4) != 0) { fail(L"Damaged file: the package inside is missing."); return 1; }
    uint32_t id, count; memcpy(&id, p + 4, 4); memcpy(&count, p + 8, 4);

    wchar_t* la = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &la))) { fail(L"No LocalAppData folder."); return 1; }
    fs::path dir = fs::path(la) / L"RoomSketch" / L"app";
    CoTaskMemFree(la);
    fs::path exe = dir / L"RoomSketch.exe", stamp = dir / L"package.id";
    std::error_code ec;

    std::string want = std::to_string(id), have;
    { std::ifstream f(stamp); std::getline(f, have); }
    // a running copy locks its files: then just start it again (it brings its window to front)
    HANDLE running = OpenMutexW(SYNCHRONIZE, FALSE, L"RoomSketchSingleInstance");
    if (running) CloseHandle(running);
    if ((have != want || !fs::exists(exe, ec)) && !running) {
        DECOMPRESSOR_HANDLE d = nullptr;
        if (!CreateDecompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &d)) { fail(L"Windows decompressor is not available."); return 1; }
        fs::create_directories(dir, ec);
        size_t o = 12;
        for (uint32_t i = 0; i < count; i++) {
            uint16_t nl; uint64_t rs, ps;
            if (o + 2 > size) break;
            memcpy(&nl, p + o, 2); o += 2;
            std::string name((const char*)p + o, nl); o += nl;
            memcpy(&rs, p + o, 8); memcpy(&ps, p + o + 8, 8); o += 16;
            if (o + ps > size) { fail(L"Damaged package."); return 1; }
            std::string raw(rs, '\0');
            SIZE_T got = 0;
            if (!Decompress(d, p + o, ps, raw.data(), raw.size(), &got) || got != rs) { fail(L"Could not unpack the program."); return 1; }
            o += ps;
            fs::path out = dir / fs::u8path(name);
            fs::create_directories(out.parent_path(), ec);
            std::ofstream f(out, std::ios::binary | std::ios::trunc);
            if (!f.write(raw.data(), raw.size())) { fail((L"Could not write " + out.wstring()).c_str()); return 1; }
        }
        CloseDecompressor(d);
        std::ofstream(stamp) << want;
    }
    if (!fs::exists(exe, ec)) { fail(L"The program could not be unpacked."); return 1; }

    // same arguments (e.g. --shots <dir>)
    std::wstring cmd = L"\"" + exe.wstring() + L"\"";
    int argc = 0; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; i++) cmd += L" \"" + std::wstring(argv[i]) + L"\"";
    if (argv) LocalFree(argv);
    STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
    AllowSetForegroundWindow(ASFW_ANY);
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) { fail(L"Could not start the program."); return 1; }
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return 0;
}
