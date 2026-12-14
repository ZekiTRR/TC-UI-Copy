#include "zip.h"
#include <unordered_map>

// ------------------------------------------------------------------ CRC32
uint32_t Crc32(const void* data, size_t len, uint32_t crc)
{
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[n] = c;
        }
        init = true;
    }
    const unsigned char* p = (const unsigned char*)data;
    uint32_t c = crc ^ 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

// ------------------------------------------------------------------ helpers
static bool ReadAll(const std::wstring& path, std::vector<unsigned char>& out)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    out.resize((size_t)sz.QuadPart);
    DWORD got = 0;
    bool ok = out.empty() || ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr);
    CloseHandle(h);
    return ok && got == out.size();
}

static bool WriteAll(HANDLE h, const void* data, size_t len)
{
    const char* p = (const char*)data;
    while (len) {
        DWORD want = (DWORD)std::min<size_t>(len, 1 << 26);
        DWORD put = 0;
        if (!WriteFile(h, p, want, &put, nullptr) || !put) return false;
        p += put;
        len -= put;
    }
    return true;
}

static uint16_t Rd16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t Rd32(const unsigned char* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void Wr16(std::vector<unsigned char>& v, uint16_t x) { v.push_back(x & 0xFF); v.push_back((x >> 8) & 0xFF); }
static void Wr32(std::vector<unsigned char>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back((x >> (8 * i)) & 0xFF); }

static FILETIME DosToFileTime(uint16_t ddate, uint16_t dtime)
{
    SYSTEMTIME st{};
    st.wYear = ((ddate >> 9) & 0x7F) + 1980;
    st.wMonth = (ddate >> 5) & 0x0F;
    st.wDay = ddate & 0x1F;
    st.wHour = (dtime >> 11) & 0x1F;
    st.wMinute = (dtime >> 5) & 0x3F;
    st.wSecond = (dtime & 0x1F) * 2;
    FILETIME ft{};
    SystemTimeToFileTime(&st, &ft);
    return ft;
}
static void FileTimeToDos(const FILETIME& ft, uint16_t& ddate, uint16_t& dtime)
{
    SYSTEMTIME st{};
    FileTimeToSystemTime(&ft, &st);
    int year = st.wYear;
    if (year < 1980) year = 1980;
    if (year > 2107) year = 2107;
    ddate = (uint16_t)(((year - 1980) << 9) | (st.wMonth << 5) | st.wDay);
    dtime = (uint16_t)((st.wHour << 11) | (st.wMinute << 5) | (st.wSecond / 2));
}

static std::wstring DecodeName(const unsigned char* p, size_t len, bool utf8)
{
    UINT cp = utf8 ? CP_UTF8 : CP_ACP;
    int n = MultiByteToWideChar(cp, 0, (const char*)p, (int)len, nullptr, 0);
    std::wstring out(n, L'\0');
    if (n) MultiByteToWideChar(cp, 0, (const char*)p, (int)len, out.data(), n);
    for (auto& c : out) if (c == L'/') c = L'\\';
    return out;
}
static std::string EncodeName(const std::wstring& wide)
{
    std::wstring s = wide;
    for (auto& c : s) if (c == L'\\') c = L'/';
    int n = WideCharToMultiByte(CP_ACP, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    if (n) WideCharToMultiByte(CP_ACP, 0, s.c_str(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

bool ZipIsArchive(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    unsigned char sig[4]{};
    DWORD got = 0;
    bool ok = ReadFile(h, sig, 4, &got, nullptr) && got == 4 &&
              sig[0] == 'P' && sig[1] == 'K' && sig[2] == 3 && sig[3] == 4;
    CloseHandle(h);
    return ok;
}

bool ZipList(const std::wstring& archive, std::vector<ZipEntry>& out)
{
    out.clear();
    std::vector<unsigned char> data;
    if (!ReadAll(archive, data) || data.size() < 22) return false;
    size_t eocd = SIZE_MAX;
    size_t scan = data.size() > 66000 ? data.size() - 66000 : 0;
    for (size_t i = data.size() - 22 + 1; i-- > scan;) {
        if (Rd32(&data[i]) == 0x06054b50u) { eocd = i; break; }
        if (i == scan) break;
    }
    if (eocd == SIZE_MAX) return false;
    uint32_t cdSize = Rd32(&data[eocd + 12]);
    uint32_t cdOff = Rd32(&data[eocd + 16]);
    (void)cdSize;
    size_t pos = cdOff;
    while (pos + 46 <= data.size() && Rd32(&data[pos]) == 0x02014b50u) {
        ZipEntry e;
        uint16_t flags = Rd16(&data[pos + 8]);
        e.method = Rd16(&data[pos + 10]);
        uint16_t dt = Rd16(&data[pos + 12]), dd = Rd16(&data[pos + 14]);
        e.ft = DosToFileTime(dd, dt);
        e.crc = Rd32(&data[pos + 16]);
        e.compSize = Rd32(&data[pos + 20]);
        e.size = Rd32(&data[pos + 24]);
        uint16_t nlen = Rd16(&data[pos + 28]);
        uint16_t elen = Rd16(&data[pos + 30]);
        uint16_t clen = Rd16(&data[pos + 32]);
        uint32_t extAttr = Rd32(&data[pos + 38]);
        e.localOffset = Rd32(&data[pos + 42]);
        if (pos + 46 + nlen > data.size()) break;
        e.name = DecodeName(&data[pos + 46], nlen, (flags & 0x800) != 0);
        e.dir = !e.name.empty() && e.name.back() == L'\\';
        if ((extAttr >> 16) & 0x10) e.dir = true;
        out.push_back(std::move(e));
        pos += 46 + nlen + elen + clen;
    }
    return true;
}

// ------------------------------------------------------------------ inflate
struct BitReader {
    const unsigned char* p;
    size_t len;
    size_t bytePos = 0;
    uint32_t bitBuf = 0;
    int bitCnt = 0;
    bool Ok() const { return bytePos <= len; }
    int Bits(int n)
    {
        while (bitCnt < n) {
            if (bytePos >= len) return -1;
            bitBuf |= (uint32_t)p[bytePos++] << bitCnt;
            bitCnt += 8;
        }
        int v = (int)(bitBuf & ((n == 32) ? 0xFFFFFFFFu : ((1u << n) - 1)));
        bitBuf >>= n;
        bitCnt -= n;
        return v;
    }
    void AlignByte() { int drop = bitCnt % 8; bitBuf >>= drop; bitCnt -= drop; }
};

struct Huffman {
    int counts[16]{};
    int symbols[320]{};
    bool Build(const unsigned char* lengths, int n)
    {
        memset(counts, 0, sizeof(counts));
        for (int i = 0; i < n; ++i) counts[lengths[i]]++;
        if (counts[0] == n) return false;
        int offs[16]{};
        for (int i = 1; i < 16; ++i) offs[i] = offs[i - 1] + counts[i - 1];
        for (int i = 0; i < n; ++i)
            if (lengths[i]) symbols[offs[lengths[i]]++] = i;
        int left = 1;
        for (int i = 1; i < 16; ++i) {
            left <<= 1;
            left -= counts[i];
            if (left < 0) return false;
        }
        return true;
    }
    int Decode(BitReader& br) const
    {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; ++len) {
            int b = br.Bits(1);
            if (b < 0) return -1;
            code |= b;
            int count = counts[len];
            if (code - first < count) return symbols[index + (code - first)];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1;
    }
};

static const int kLenBase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const int kLenExtra[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const int kDistBase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const int kDistExtra[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

using SinkFn = std::function<bool(const char*, size_t)>;

static bool InflateBlock(BitReader& br, Huffman& lit, Huffman& dist, SinkFn& sink, std::vector<unsigned char>& window)
{
    while (true) {
        int sym = lit.Decode(br);
        if (sym < 0) return false;
        if (sym == 256) return true;
        if (sym < 256) {
            unsigned char c = (unsigned char)sym;
            window.push_back(c);
            if (!sink((const char*)&c, 1)) return false;
        } else {
            int idx = sym - 257;
            if (idx >= 29) return false;
            int len = kLenBase[idx] + br.Bits(kLenExtra[idx]);
            int dsym = dist.Decode(br);
            if (dsym < 0 || dsym >= 30) return false;
            int d = kDistBase[dsym] + br.Bits(kDistExtra[dsym]);
            if (d <= 0 || (size_t)d > window.size()) return false;
            for (int i = 0; i < len; ++i) {
                unsigned char c = window[window.size() - d];
                window.push_back(c);
                if (!sink((const char*)&c, 1)) return false;
            }
        }
    }
}

static bool InflateData(const unsigned char* data, size_t len, SinkFn& sink)
{
    BitReader br{ data, len };
    std::vector<unsigned char> window;
    window.reserve(1 << 20);
    while (true) {
        int bfinal = br.Bits(1);
        int btype = br.Bits(2);
        if (bfinal < 0 || btype < 0) return false;
        if (btype == 0) {
            br.AlignByte();
            // read LEN/NLEN from bit buffer bytes directly
            unsigned char hdr[4];
            for (int i = 0; i < 4; ++i) {
                int v = br.Bits(8);
                if (v < 0) return false;
                hdr[i] = (unsigned char)v;
            }
            int blen = Rd16(hdr);
            for (int i = 0; i < blen; ++i) {
                int v = br.Bits(8);
                if (v < 0) return false;
                unsigned char c = (unsigned char)v;
                window.push_back(c);
                if (!sink((const char*)&c, 1)) return false;
            }
        } else {
            Huffman lit, dist;
            if (btype == 1) {
                unsigned char ll[288], dd[32];
                for (int i = 0; i < 288; ++i) ll[i] = (unsigned char)(i < 144 ? 8 : (i < 256 ? 9 : (i < 280 ? 7 : 8)));
                for (int i = 0; i < 32; ++i) dd[i] = 5;
                if (!lit.Build(ll, 288) || !dist.Build(dd, 32)) return false;
            } else if (btype == 2) {
                int hlit = br.Bits(5) + 257;
                int hdist = br.Bits(5) + 1;
                int hclen = br.Bits(4) + 4;
                static const int order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
                unsigned char clen[19]{};
                for (int i = 0; i < hclen; ++i) {
                    int v = br.Bits(3);
                    if (v < 0) return false;
                    clen[order[i]] = (unsigned char)v;
                }
                Huffman ch;
                if (!ch.Build(clen, 19)) return false;
                unsigned char lengths[320]{};
                int total = hlit + hdist;
                for (int i = 0; i < total;) {
                    int sym = ch.Decode(br);
                    if (sym < 0) return false;
                    if (sym < 16) {
                        lengths[i++] = (unsigned char)sym;
                    } else if (sym == 16) {
                        if (i == 0) return false;
                        int prev = lengths[i - 1];
                        int rep = 3 + br.Bits(2);
                        for (int k = 0; k < rep; ++k) { if (i >= total) return false; lengths[i++] = (unsigned char)prev; }
                    } else if (sym == 17) {
                        int rep = 3 + br.Bits(3);
                        for (int k = 0; k < rep; ++k) { if (i >= total) return false; lengths[i++] = 0; }
                    } else if (sym == 18) {
                        int rep = 11 + br.Bits(7);
                        for (int k = 0; k < rep; ++k) { if (i >= total) return false; lengths[i++] = 0; }
                    } else return false;
                }
                if (!lit.Build(lengths, hlit) || !dist.Build(lengths + hlit, hdist)) return false;
            } else {
                return false;
            }
            if (!InflateBlock(br, lit, dist, sink, window)) return false;
        }
        if (bfinal) break;
    }
    return true;
}

// ------------------------------------------------------------------ deflate (fixed Huffman)
struct BitWriter {
    std::vector<unsigned char> out;
    uint32_t buf = 0;
    int cnt = 0;
    void Bits(uint32_t v, int n)
    {
        buf |= v << cnt;
        cnt += n;
        while (cnt >= 8) {
            out.push_back(buf & 0xFF);
            buf >>= 8;
            cnt -= 8;
        }
    }
    void Huff(uint32_t code, int len)
    {
        uint32_t rev = 0;
        for (int i = 0; i < len; ++i) {
            rev = (rev << 1) | (code & 1);
            code >>= 1;
        }
        Bits(rev, len);
    }
    void Finish()
    {
        if (cnt) out.push_back(buf & 0xFF);
        buf = 0; cnt = 0;
    }
};

static void FixedCodes(uint32_t litCode[288], int litLen[288], uint32_t distCode[32], int distLen[32])
{
    // canonical assignment
    int count[16]{};
    for (int i = 0; i < 288; ++i) litLen[i] = (i < 144 ? 8 : (i < 256 ? 9 : (i < 280 ? 7 : 8)));
    for (int i = 0; i < 32; ++i) distLen[i] = 5;
    for (int i = 0; i < 288; ++i) count[litLen[i]]++;
    uint32_t next[16]{};
    for (int i = 1; i < 16; ++i) next[i] = (next[i - 1] + (uint32_t)count[i - 1]) << 1;
    for (int i = 0; i < 288; ++i) litCode[i] = next[litLen[i]]++;
    memset(count, 0, sizeof(count));
    for (int i = 0; i < 32; ++i) count[distLen[i]]++;
    memset(next, 0, sizeof(next));
    for (int i = 1; i < 16; ++i) next[i] = (next[i - 1] + (uint32_t)count[i - 1]) << 1;
    for (int i = 0; i < 32; ++i) distCode[i] = next[distLen[i]]++;
}

static std::vector<unsigned char> DeflateFixed(const unsigned char* data, size_t len)
{
    uint32_t litCode[288], distCode[32];
    int litLen[288], distLen[32];
    FixedCodes(litCode, litLen, distCode, distLen);

    BitWriter bw;
    const size_t blockSize = 1 << 20;
    std::vector<int> head(1 << 15, -1);
    std::vector<int> prev(len > 0 ? len : 1, -1);

    auto hash3 = [&](size_t i) -> uint32_t {
        uint32_t v = (uint32_t)data[i] | ((uint32_t)data[i + 1] << 8) | ((uint32_t)data[i + 2] << 16);
        return (v * 2654435761u) >> 17;
    };

    size_t pos = 0;
    while (true) {
        size_t blockEnd = std::min(len, pos + blockSize);
        bool last = blockEnd >= len;
        bw.Bits(last ? 1 : 0, 1);   // BFINAL
        bw.Bits(1, 2);              // BTYPE fixed (bits written LSB-first: value 01)
        while (pos < blockEnd) {
            int bestLen = 0, bestDist = 0;
            if (pos + 3 <= blockEnd && pos + 2 < len) {
                uint32_t h = hash3(pos) & 0x7FFF;
                int cand = head[h];
                int tries = 0;
                while (cand >= 0 && tries < 64) {
                    size_t dist = pos - (size_t)cand;
                    if (dist > 32768) break;
                    size_t l = 0;
                    while (pos + l < blockEnd && l < 258 && data[cand + l] == data[pos + l]) ++l;
                    if ((int)l > bestLen) { bestLen = (int)l; bestDist = (int)dist; if (l >= 258) break; }
                    cand = prev[cand];
                    ++tries;
                }
            }
            if (bestLen >= 3) {
                int li = 0;
                if (bestLen == 258) li = 28;
                else {
                    for (int i = 0; i < 28; ++i)
                        if (bestLen >= kLenBase[i]) li = i;
                }
                int sym = 257 + li;
                bw.Huff(litCode[sym], litLen[sym]);
                int extraVal = bestLen - kLenBase[li];
                if (kLenExtra[li]) bw.Bits((uint32_t)extraVal, kLenExtra[li]);
                int dsym = 0;
                for (int i = 29; i >= 0; --i) if (bestDist >= kDistBase[i]) { dsym = i; break; }
                bw.Huff(distCode[dsym], distLen[dsym]);
                if (kDistExtra[dsym]) bw.Bits((uint32_t)(bestDist - kDistBase[dsym]), kDistExtra[dsym]);
                for (int k = 0; k < bestLen; ++k) {
                    if (pos + k + 2 < len) {
                        uint32_t hh = hash3(pos + k) & 0x7FFF;
                        prev[pos + k] = head[hh];
                        head[hh] = (int)(pos + k);
                    }
                }
                pos += (size_t)bestLen;
            } else {
                unsigned char c = data[pos];
                bw.Huff(litCode[c], litLen[c]);
                if (pos + 2 < len) {
                    uint32_t hh = hash3(pos) & 0x7FFF;
                    prev[pos] = head[hh];
                    head[hh] = (int)pos;
                }
                ++pos;
            }
        }
        bw.Huff(litCode[256], litLen[256]);
        if (last) break;
    }
    bw.Finish();
    return bw.out;
}

// ------------------------------------------------------------------ extract / pack

static bool ReadLocalData(const std::vector<unsigned char>& data, const ZipEntry& e,
                          size_t& dataOff, size_t& dataLen)
{
    size_t pos = e.localOffset;
    if (pos + 30 > data.size() || Rd32(&data[pos]) != 0x04034b50u) return false;
    uint16_t nlen = Rd16(&data[pos + 26]);
    uint16_t elen = Rd16(&data[pos + 28]);
    dataOff = pos + 30 + nlen + elen;
    dataLen = (size_t)e.compSize;
    return dataOff + dataLen <= data.size();
}

bool ZipExtractOne(const std::wstring& archive, const ZipEntry& entry, const std::wstring& destFile,
                   const std::function<bool()>& cancelled)
{
    std::vector<unsigned char> data;
    if (!ReadAll(archive, data)) return false;
    size_t off = 0, len = 0;
    if (!ReadLocalData(data, entry, off, len)) return false;
    HANDLE h = CreateFileW(destFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = false;
    uint32_t crc = 0;
    SinkFn sink = [&](const char* p, size_t n) {
        crc = Crc32(p, n, crc);
        if (cancelled && cancelled()) return false;
        return WriteAll(h, p, n);
    };
    if (entry.method == 0) {
        ok = sink((const char*)&data[off], len);
    } else if (entry.method == 8) {
        ok = InflateData(&data[off], len, sink);
    }
    CloseHandle(h);
    return ok;
}

bool ZipTest(const std::wstring& archive, std::wstring& report)
{
    std::vector<ZipEntry> entries;
    if (!ZipList(archive, entries)) { report = L"Cannot open archive (not a ZIP file?)"; return false; }
    std::vector<unsigned char> data;
    if (!ReadAll(archive, data)) { report = L"Cannot read archive"; return false; }
    int bad = 0;
    for (const auto& e : entries) {
        if (e.dir) continue;
        size_t off = 0, len = 0;
        if (!ReadLocalData(data, e, off, len)) { ++bad; continue; }
        uint32_t crc = 0;
        uint64_t produced = 0;
        SinkFn sink = [&](const char* p, size_t n) { crc = Crc32(p, n, crc); produced += n; return true; };
        bool ok = false;
        if (e.method == 0) { ok = sink((const char*)&data[off], len); }
        else if (e.method == 8) { ok = InflateData(&data[off], len, sink); }
        if (!ok || crc != e.crc || produced != e.size) ++bad;
    }
    if (bad == 0) report = L"Archive OK (" + std::to_wstring(entries.size()) + L" entries)";
    else report = L"Archive test failed for " + std::to_wstring(bad) + L" file(s)";
    return bad == 0;
}

static std::wstring BaseName(const std::wstring& p)
{
    size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? p : p.substr(s + 1);
}

bool ZipExtractAll(const std::wstring& archive, const std::wstring& destDir, bool keepPaths,
                   const std::function<void(uint64_t, uint64_t, const std::wstring&)>& progress,
                   const std::function<int(const std::wstring&)>& overwriteAsk,
                   const std::function<bool()>& cancelled)
{
    std::vector<ZipEntry> entries;
    if (!ZipList(archive, entries)) return false;
    uint64_t total = 0;
    for (const auto& e : entries) if (!e.dir) total += e.size;
    uint64_t done = 0;
    int overwriteAll = 0;
    for (const auto& e : entries) {
        if (cancelled && cancelled()) return false;
        std::wstring rel = keepPaths ? e.name : BaseName(e.name);
        if (rel.empty()) continue;
        std::wstring dest = JoinPath(destDir, rel);
        if (e.dir) {
            CreateDirectoryW(dest.c_str(), nullptr);
            continue;
        }
        size_t slash = dest.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            std::wstring parent = dest.substr(0, slash);
            std::wstring acc;
            for (auto& part : parent) {
                acc.push_back(part);
                if (part == L'\\' || part == L'/') CreateDirectoryW(acc.c_str(), nullptr);
            }
            CreateDirectoryW(parent.c_str(), nullptr);
        }
        if (GetFileAttributesW(dest.c_str()) != INVALID_FILE_ATTRIBUTES && !overwriteAll && overwriteAsk) {
            int r = overwriteAsk(dest);
            if (r == 1) { done += e.size; continue; }
            if (r == 2) overwriteAll = 1;
            if (r == 3) return false;
        }
        uint64_t before = done;
        bool ok = ZipExtractOne(archive, e, dest, [&]() {
            if (progress) progress(done, total, dest);
            return cancelled && cancelled();
        });
        (void)before;
        done += e.size;
        if (progress) progress(done, total, dest);
        if (!ok) return false;
    }
    return true;
}

bool ZipPack(const std::wstring& archive, const std::vector<ZipPackItem>& items,
             const std::function<void(uint64_t, uint64_t, const std::wstring&)>& progress,
             const std::function<bool()>& cancelled)
{
    HANDLE h = CreateFileW(archive.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    struct Central { ZipEntry e; std::string name; };
    std::vector<Central> centrals;
    uint64_t total = 0;
    for (const auto& it : items) if (!it.dir) { WIN32_FILE_ATTRIBUTE_DATA fad{}; if (GetFileAttributesExW(it.fullPath.c_str(), GetFileExInfoStandard, &fad)) total += ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow; }
    uint64_t done = 0;
    uint64_t offset = 0;
    bool ok = true;

    for (const auto& it : items) {
        if (cancelled && cancelled()) { ok = false; break; }
        std::string name = EncodeName(it.arcName);
        ZipEntry e;
        e.name = it.arcName;
        e.dir = it.dir;
        e.localOffset = (uint32_t)offset;
        uint16_t dosd = 0x21, dost = 0;
        std::vector<unsigned char> fileData, comp;
        uint16_t method = 0;
        if (!it.dir) {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (GetFileAttributesExW(it.fullPath.c_str(), GetFileExInfoStandard, &fad)) e.ft = fad.ftLastWriteTime;
            if (!ReadAll(it.fullPath, fileData)) { ok = false; break; }
            e.size = fileData.size();
            e.crc = Crc32(fileData.data(), fileData.size());
            if (e.size == 0) {
                method = 0;
                comp = fileData;
            } else {
                comp = DeflateFixed(fileData.data(), fileData.size());
                method = 8;
                if (comp.size() >= e.size) { method = 0; comp = fileData; }
            }
        }
        e.method = method;
        e.compSize = comp.size();
        FileTimeToDos(e.ft, dosd, dost);

        std::vector<unsigned char> lh;
        Wr32(lh, 0x04034b50u);
        Wr16(lh, 20);
        Wr16(lh, 0x800);
        Wr16(lh, method);
        Wr16(lh, dost);
        Wr16(lh, dosd);
        Wr32(lh, e.crc);
        Wr32(lh, (uint32_t)e.compSize);
        Wr32(lh, (uint32_t)e.size);
        Wr16(lh, (uint16_t)name.size());
        Wr16(lh, 0);
        lh.insert(lh.end(), name.begin(), name.end());
        if (!WriteAll(h, lh.data(), lh.size())) { ok = false; break; }
        offset += lh.size();
        if (!comp.empty() && !WriteAll(h, comp.data(), comp.size())) { ok = false; break; }
        offset += comp.size();
        centrals.push_back({ e, name });
        done += e.size;
        if (progress) progress(done, total, it.fullPath);
    }

    if (ok) {
        uint64_t cdStart = offset;
        for (const auto& c : centrals) {
            uint16_t dosd = 0x21, dost = 0;
            FileTimeToDos(c.e.ft, dosd, dost);
            std::vector<unsigned char> ch;
            Wr32(ch, 0x02014b50u);
            Wr16(ch, 20);
            Wr16(ch, 20);
            Wr16(ch, 0x800);
            Wr16(ch, c.e.method);
            Wr16(ch, dost);
            Wr16(ch, dosd);
            Wr32(ch, c.e.crc);
            Wr32(ch, (uint32_t)c.e.compSize);
            Wr32(ch, (uint32_t)c.e.size);
            Wr16(ch, (uint16_t)c.name.size());
            Wr16(ch, 0);
            Wr16(ch, 0);
            Wr16(ch, 0);
            Wr16(ch, 0);
            Wr32(ch, c.e.dir ? 0x10 : 0x20);
            Wr32(ch, c.e.localOffset);
            ch.insert(ch.end(), c.name.begin(), c.name.end());
            if (!WriteAll(h, ch.data(), ch.size())) { ok = false; break; }
            offset += ch.size();
        }
        uint64_t cdSize = offset - cdStart;
        std::vector<unsigned char> eo;
        Wr32(eo, 0x06054b50u);
        Wr16(eo, 0);
        Wr16(eo, 0);
        Wr16(eo, (uint16_t)centrals.size());
        Wr16(eo, (uint16_t)centrals.size());
        Wr32(eo, (uint32_t)cdSize);
        Wr32(eo, (uint32_t)cdStart);
        Wr16(eo, 0);
        if (!WriteAll(h, eo.data(), eo.size())) ok = false;
    }
    CloseHandle(h);
    if (!ok) DeleteFileW(archive.c_str());
    return ok;
}

bool ZipAppend(const std::wstring& archive, const std::vector<ZipPackItem>& items,
               const std::function<void(uint64_t, uint64_t, const std::wstring&)>& progress,
               const std::function<bool()>& cancelled)
{
    std::vector<unsigned char> data;
    if (!ReadAll(archive, data) || data.size() < 22) {
        // create new archive
        return ZipPack(archive, items, progress, cancelled);
    }
    size_t eocd = SIZE_MAX;
    size_t scan = data.size() > 66000 ? data.size() - 66000 : 0;
    for (size_t i = data.size() - 22 + 1; i-- > scan;) {
        if (Rd32(&data[i]) == 0x06054b50u) { eocd = i; break; }
        if (i == scan) break;
    }
    if (eocd == SIZE_MAX) return ZipPack(archive, items, progress, cancelled);
    uint16_t oldCount = Rd16(&data[eocd + 10]);
    uint32_t oldCdSize = Rd32(&data[eocd + 12]);
    uint32_t oldCdOff = Rd32(&data[eocd + 16]);
    if (oldCdOff > data.size() || oldCdOff + oldCdSize > data.size()) return false;
    std::vector<unsigned char> oldCd(data.begin() + oldCdOff, data.begin() + oldCdOff + oldCdSize);
    uint16_t commentLen = Rd16(&data[eocd + 20]);
    std::vector<unsigned char> comment;
    if (commentLen && eocd + 22 + commentLen <= data.size())
        comment.assign(data.begin() + eocd + 22, data.begin() + eocd + 22 + commentLen);

    std::wstring tmpPath = archive + L".tmpappend";
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = WriteAll(h, data.data(), oldCdOff);
    uint64_t offset = oldCdOff;

    struct Central { ZipEntry e; std::string name; };
    std::vector<Central> centrals;
    uint64_t total = 0;
    for (const auto& it : items) if (!it.dir) { WIN32_FILE_ATTRIBUTE_DATA fad{}; if (GetFileAttributesExW(it.fullPath.c_str(), GetFileExInfoStandard, &fad)) total += ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow; }
    uint64_t done = 0;
    for (const auto& it : items) {
        if (cancelled && cancelled()) { ok = false; break; }
        std::string name = EncodeName(it.arcName);
        ZipEntry e;
        e.name = it.arcName; e.dir = it.dir; e.localOffset = (uint32_t)offset;
        std::vector<unsigned char> fileData, comp;
        uint16_t method = 0;
        if (!it.dir) {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (GetFileAttributesExW(it.fullPath.c_str(), GetFileExInfoStandard, &fad)) e.ft = fad.ftLastWriteTime;
            if (!ReadAll(it.fullPath, fileData)) { ok = false; break; }
            e.size = fileData.size();
            e.crc = Crc32(fileData.data(), fileData.size());
            if (e.size == 0) { method = 0; comp = fileData; }
            else {
                comp = DeflateFixed(fileData.data(), fileData.size());
                method = 8;
                if (comp.size() >= e.size) { method = 0; comp = fileData; }
            }
        }
        e.method = method; e.compSize = comp.size();
        uint16_t dosd = 0x21, dost = 0;
        FileTimeToDos(e.ft, dosd, dost);
        std::vector<unsigned char> lh;
        Wr32(lh, 0x04034b50u); Wr16(lh, 20); Wr16(lh, 0x800); Wr16(lh, method); Wr16(lh, dost); Wr16(lh, dosd);
        Wr32(lh, e.crc); Wr32(lh, (uint32_t)e.compSize); Wr32(lh, (uint32_t)e.size);
        Wr16(lh, (uint16_t)name.size()); Wr16(lh, 0);
        lh.insert(lh.end(), name.begin(), name.end());
        if (!WriteAll(h, lh.data(), lh.size())) { ok = false; break; }
        offset += lh.size();
        if (!comp.empty() && !WriteAll(h, comp.data(), comp.size())) { ok = false; break; }
        offset += comp.size();
        centrals.push_back({ e, name });
        done += e.size;
        if (progress) progress(done, total, it.fullPath);
    }
    uint64_t newCdStart = offset;
    if (ok && !oldCd.empty()) { if (!WriteAll(h, oldCd.data(), oldCd.size())) ok = false; offset += oldCd.size(); }
    if (ok) {
        for (const auto& c : centrals) {
            uint16_t dosd = 0x21, dost = 0;
            FileTimeToDos(c.e.ft, dosd, dost);
            std::vector<unsigned char> ch;
            Wr32(ch, 0x02014b50u); Wr16(ch, 20); Wr16(ch, 20); Wr16(ch, 0x800); Wr16(ch, c.e.method);
            Wr16(ch, dost); Wr16(ch, dosd); Wr32(ch, c.e.crc); Wr32(ch, (uint32_t)c.e.compSize); Wr32(ch, (uint32_t)c.e.size);
            Wr16(ch, (uint16_t)c.name.size()); Wr16(ch, 0); Wr16(ch, 0); Wr16(ch, 0); Wr16(ch, 0);
            Wr32(ch, c.e.dir ? 0x10 : 0x20); Wr32(ch, c.e.localOffset);
            ch.insert(ch.end(), c.name.begin(), c.name.end());
            if (!WriteAll(h, ch.data(), ch.size())) { ok = false; break; }
            offset += ch.size();
        }
    }
    if (ok) {
        uint64_t cdStart = newCdStart;
        uint64_t cdSize = offset - cdStart;
        std::vector<unsigned char> eo;
        Wr32(eo, 0x06054b50u); Wr16(eo, 0); Wr16(eo, 0);
        Wr16(eo, (uint16_t)(oldCount + centrals.size())); Wr16(eo, (uint16_t)(oldCount + centrals.size()));
        Wr32(eo, (uint32_t)cdSize); Wr32(eo, (uint32_t)cdStart); Wr16(eo, (uint16_t)comment.size());
        eo.insert(eo.end(), comment.begin(), comment.end());
        if (!WriteAll(h, eo.data(), eo.size())) ok = false;
    }
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmpPath.c_str()); return false; }
    if (!MoveFileExW(tmpPath.c_str(), archive.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}
