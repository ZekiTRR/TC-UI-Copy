#pragma once
#include "framework.h"

struct ZipEntry {
    std::wstring name;        // path inside archive, '/' separators
    bool dir = false;
    uint64_t size = 0;
    uint64_t compSize = 0;
    uint32_t crc = 0;
    uint16_t method = 0;
    uint32_t localOffset = 0;
    DWORD attrs = 0;
    FILETIME ft{};
};

bool ZipList(const std::wstring& archive, std::vector<ZipEntry>& out);
bool ZipIsArchive(const std::wstring& path);
bool ZipTest(const std::wstring& archive, std::wstring& report);
bool ZipExtractOne(const std::wstring& archive, const ZipEntry& entry, const std::wstring& destFile,
                   const std::function<bool()>& cancelled = {});
bool ZipExtractAll(const std::wstring& archive, const std::wstring& destDir, bool keepPaths,
                   const std::function<void(uint64_t, uint64_t, const std::wstring&)>& progress,
                   const std::function<int(const std::wstring&)>& overwriteAsk,  // 0 overwrite 1 skip 2 all 3 cancel
                   const std::function<bool()>& cancelled = {});

struct ZipPackItem {
    std::wstring fullPath;
    std::wstring arcName;     // '/' separators, directories end with '/'
    bool dir = false;
};
bool ZipPack(const std::wstring& archive, const std::vector<ZipPackItem>& items,
             const std::function<void(uint64_t, uint64_t, const std::wstring&)>& progress,
             const std::function<bool()>& cancelled = {});
bool ZipAppend(const std::wstring& archive, const std::vector<ZipPackItem>& items,
               const std::function<void(uint64_t, uint64_t, const std::wstring&)>& progress,
               const std::function<bool()>& cancelled = {});

uint32_t Crc32(const void* data, size_t len, uint32_t crc = 0);
