#include "log.h"
#include "model.h"
#include <cstdio>
#include <cstdarg>
#include <mutex>
#include <filesystem>
#include <windows.h>

static std::mutex gM;
static FILE* gF;
static std::string gPath;
namespace fs = std::filesystem;

std::string logPath() { return gPath; }
void logInit() {
    fs::path d = fs::u8path(appDir()) / "logs";
    std::error_code ec; fs::create_directories(d, ec);
    gPath = (d / "roomsketch.log").u8string();
    if (fs::exists(fs::u8path(gPath), ec) && fs::file_size(fs::u8path(gPath), ec) > 5 * 1024 * 1024)
        fs::rename(fs::u8path(gPath), fs::u8path(gPath + ".1"), ec);
    gF = _wfopen(fs::u8path(gPath).c_str(), L"ab");
    logf("==================== RoomSketch start, pid %lu ====================", GetCurrentProcessId());
}
void logf(const char* fmt, ...) {
    char buf[2048];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    SYSTEMTIME t; GetLocalTime(&t);
    std::lock_guard<std::mutex> l(gM);
    if (!gF) return;
    fprintf(gF, "%04d-%02d-%02d %02d:%02d:%02d.%03d  %s\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, buf);
    fflush(gF);
}
