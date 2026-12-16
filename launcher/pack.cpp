// pack.exe <stage dir> <out file>: all files of the stage dir -> one LZMS-compressed blob for the launcher
// format: "RSPK" u32 id, u32 count, then per file: u16 nameLen, name (utf-8, '/' separators), u64 raw, u64 packed, data
#include <windows.h>
#include <compressapi.h>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
namespace fs = std::filesystem;

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) { fprintf(stderr, "usage: pack <dir> <out>\n"); return 1; }
    fs::path root = argv[1];
    std::vector<fs::path> files;
    for (auto& e : fs::recursive_directory_iterator(root)) if (e.is_regular_file()) files.push_back(e.path());
    COMPRESSOR_HANDLE c = nullptr;
    if (!CreateCompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &c)) { fprintf(stderr, "CreateCompressor failed\n"); return 1; }
    std::string out = "RSPK";
    auto put = [&](const void* p, size_t n) { out.append((const char*)p, n); };
    uint32_t id = 2166136261u, count = (uint32_t)files.size();
    put(&id, 4); put(&count, 4);
    uint64_t rawTotal = 0;
    for (auto& f : files) {
        std::ifstream in(f, std::ios::binary);
        std::string raw((std::istreambuf_iterator<char>(in)), {});
        std::string name = fs::relative(f, root).generic_u8string();
        for (char ch : name + raw) id = (id ^ (uint8_t)ch) * 16777619u;
        SIZE_T need = 0;
        Compress(c, raw.data(), raw.size(), nullptr, 0, &need);
        std::string pk(need, '\0');
        if (!Compress(c, raw.data(), raw.size(), pk.data(), pk.size(), &need)) { fprintf(stderr, "compress failed: %s\n", name.c_str()); return 1; }
        pk.resize(need);
        uint16_t nl = (uint16_t)name.size(); uint64_t rs = raw.size(), ps = pk.size();
        put(&nl, 2); put(name.data(), nl); put(&rs, 8); put(&ps, 8); put(pk.data(), pk.size());
        rawTotal += rs;
    }
    memcpy(&out[4], &id, 4);
    CloseCompressor(c);
    std::ofstream(argv[2], std::ios::binary).write(out.data(), out.size());
    printf("packed %u files, %.1f MB -> %.1f MB\n", count, rawTotal / 1048576.0, out.size() / 1048576.0);
    return 0;
}
