#include "plugins.h"
#include "settings.h"
#include "theme.h"
#include "util.h"

Plugins g_plugins;
static OperationProgress* s_prog = nullptr;
static HWND s_promptOwner = nullptr;
static std::map<std::wstring, std::wstring> s_passwords;

static std::string WideToAnsi(const std::wstring& s)
{
    int n = WideCharToMultiByte(CP_ACP, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    if (n) WideCharToMultiByte(CP_ACP, 0, s.c_str(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}
static std::wstring AnsiToWide(const std::string& s)
{
    int n = MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring out(n, L'\0');
    if (n) MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), out.data(), n);
    return out;
}
static std::wstring DosToWideName(const char* p, size_t maxLen)
{
    size_t len = 0;
    while (len < maxLen && p[len]) ++len;
    return AnsiToWide(std::string(p, len));
}

static std::wstring ResolvePluginPath(const std::wstring& regPath)
{
    if (GetFileAttributesW(regPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        // prefer 64-bit variant file.ext64 when only file.ext is registered
        size_t dot = regPath.find_last_of(L'.');
        if (dot != std::wstring::npos) {
            std::wstring cand = regPath + L"64";
            if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES)
                return cand;
        }
        return regPath;
    }
    std::wstring base = regPath;
    size_t slash = base.find_last_of(L"\\/");
    if (slash != std::wstring::npos) base = base.substr(slash + 1);
    std::wstring found = FindTcFile(base.c_str());
    if (!found.empty()) {
        std::wstring cand = found + L"64";
        if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES)
            return cand;
        return found;
    }
    return regPath;
}

template <typename T>
static T Proc(HMODULE m, const char* name)
{
    return reinterpret_cast<T>(GetProcAddress(m, name));
}

// ------------------------------------------------------------------ WCX callbacks
static int __stdcall WcxProcDataW(WCHAR* FileName, int)
{
    if (s_prog) {
        s_prog->Pump();
        if (FileName) s_prog->SetText(FileName);
        if (s_prog->Cancelled()) return 0;
    }
    return 1;
}
static int __stdcall WcxProcDataA(char* FileName, int)
{
    if (s_prog) {
        s_prog->Pump();
        if (FileName) s_prog->SetText(AnsiToWide(FileName));
        if (s_prog->Cancelled()) return 0;
    }
    return 1;
}
static int __stdcall WcxChangeVolW(WCHAR* ArcName, int Mode)
{
    if (Mode == 0) {  // PK_VOL_ASK
        std::wstring cur = ArcName ? ArcName : L"";
        if (TcInput(s_promptOwner, L"Next Volume", L"Please insert next volume / enter its path:", cur)) {
            wcscpy_s(ArcName, 1024, cur.c_str());
            return 1;
        }
        return 0;
    }
    return 1;
}
static int __stdcall WcxChangeVolA(char* ArcName, int Mode)
{
    if (Mode == 0) {
        std::wstring cur = AnsiToWide(ArcName ? ArcName : "");
        if (TcInput(s_promptOwner, L"Next Volume", L"Please insert next volume / enter its path:", cur)) {
            std::string a = WideToAnsi(cur);
            strcpy_s(ArcName, 1024, a.c_str());
            return 1;
        }
        return 0;
    }
    return 1;
}

static FILETIME DosIntToFileTime(int v)
{
    uint16_t date = (uint16_t)((v >> 16) & 0xFFFF);
    uint16_t time = (uint16_t)(v & 0xFFFF);
    SYSTEMTIME st{};
    st.wYear = ((date >> 9) & 0x7F) + 1980;
    st.wMonth = (date >> 5) & 0x0F;
    st.wDay = date & 0x1F;
    st.wHour = (time >> 11) & 0x1F;
    st.wMinute = (time >> 5) & 0x3F;
    st.wSecond = (time & 0x1F) * 2;
    FILETIME ft{};
    SystemTimeToFileTime(&st, &ft);
    return ft;
}

WcxPlugin* Plugins::FindWcx(const std::wstring& archivePath)
{
    std::wstring ext;
    size_t dot = archivePath.find_last_of(L'.');
    if (dot != std::wstring::npos) ext = Lower(archivePath.substr(dot + 1));
    for (auto& p : wcx_) {
        for (const auto& e : p.exts)
            if (e == ext) return &p;
    }
    for (auto& p : wcx_) {
        if (p.CanYouHandleThisFileW || p.CanYouHandleThisFileA) {
            bool yes = false;
            if (p.unicode && p.CanYouHandleThisFileW)
                yes = p.CanYouHandleThisFileW(const_cast<wchar_t*>(archivePath.c_str())) != FALSE;
            else if (p.CanYouHandleThisFileA) {
                std::string a = WideToAnsi(archivePath);
                yes = p.CanYouHandleThisFileA(a.data()) != FALSE;
            }
            if (yes) return &p;
        }
    }
    return nullptr;
}

bool Plugins::WcxList(WcxPlugin* p, const std::wstring& archive, std::vector<ZipEntry>& out)
{
    out.clear();
    if (!p) return false;
    if (p->unicode && p->OpenArchiveW && p->ReadHeaderExW) {
        tOpenArchiveDataW data{};
        data.ArcName = const_cast<wchar_t*>(archive.c_str());
        data.OpenMode = PK_OM_LIST;
        HANDLE h = p->OpenArchiveW(&data);
        if (!h || data.OpenResult != 0) return false;
        if (p->SetProcessDataProcW) p->SetProcessDataProcW(h, WcxProcDataW);
        if (p->SetChangeVolProcW) p->SetChangeVolProcW(h, WcxChangeVolW);
        while (true) {
            tHeaderDataExW hdr{};
            int r = p->ReadHeaderExW(h, &hdr);
            if (r != 0) break;
            ZipEntry e;
            e.name.assign(hdr.FileName);
            e.dir = (!e.name.empty() && (e.name.back() == L'\\' || e.name.back() == L'/')) || (hdr.FileAttr & 0x10);
            e.size = ((uint64_t)hdr.UnpSizeHigh << 32) | hdr.UnpSize;
            e.compSize = ((uint64_t)hdr.PackSizeHigh << 32) | hdr.PackSize;
            e.crc = (uint32_t)hdr.FileCRC;
            e.ft = DosIntToFileTime(hdr.FileTime);
            e.attrs = (DWORD)hdr.FileAttr;
            for (auto& c : e.name) if (c == L'/') c = L'\\';
            out.push_back(e);
            if (p->ProcessFileW) p->ProcessFileW(h, PK_SKIP, nullptr, nullptr);
        }
        if (p->CloseArchive) p->CloseArchive(h);
        return true;
    }
    if (p->OpenArchiveA && p->ReadHeaderExA) {
        std::string arcA = WideToAnsi(archive);
        tOpenArchiveData data{};
        data.ArcName = arcA.data();
        data.OpenMode = PK_OM_LIST;
        HANDLE h = p->OpenArchiveA(&data);
        if (!h || data.OpenResult != 0) return false;
        if (p->SetProcessDataProcA) p->SetProcessDataProcA(h, WcxProcDataA);
        if (p->SetChangeVolProcA) p->SetChangeVolProcA(h, WcxChangeVolA);
        while (true) {
            tHeaderDataEx hdr{};
            int r = p->ReadHeaderExA(h, &hdr);
            if (r != 0) break;
            ZipEntry e;
            e.name = DosToWideName(hdr.FileName, 1024);
            e.dir = (!e.name.empty() && (e.name.back() == L'\\' || e.name.back() == L'/')) || (hdr.FileAttr & 0x10);
            e.size = ((uint64_t)hdr.UnpSizeHigh << 32) | hdr.UnpSize;
            e.compSize = ((uint64_t)hdr.PackSizeHigh << 32) | hdr.PackSize;
            e.crc = (uint32_t)hdr.FileCRC;
            e.ft = DosIntToFileTime(hdr.FileTime);
            e.attrs = (DWORD)hdr.FileAttr;
            for (auto& c : e.name) if (c == L'/') c = L'\\';
            out.push_back(e);
            if (p->ProcessFileA) p->ProcessFileA(h, PK_SKIP, nullptr, nullptr);
        }
        if (p->CloseArchive) p->CloseArchive(h);
        return true;
    }
    return false;
}

bool Plugins::WcxExtract(WcxPlugin* p, const std::wstring& archive, const std::wstring& destDir,
                         const std::vector<std::wstring>& wantedLower, OperationProgress* prog)
{
    if (!p) return false;
    s_prog = prog;
    s_promptOwner = prog ? nullptr : nullptr;
    std::wstring dest = destDir;
    if (!dest.empty() && dest.back() != L'\\') dest += L'\\';
    bool ok = true;
    bool any = false;
    auto want = [&](const std::wstring& name) {
        if (wantedLower.empty()) return true;
        std::wstring n = Lower(name);
        for (const auto& w : wantedLower) if (w == n) return true;
        return false;
    };
    if (p->unicode && p->OpenArchiveW && p->ReadHeaderExW && p->ProcessFileW) {
        tOpenArchiveDataW data{};
        data.ArcName = const_cast<wchar_t*>(archive.c_str());
        data.OpenMode = PK_OM_EXTRACT;
        HANDLE h = p->OpenArchiveW(&data);
        if (!h || data.OpenResult != 0) { s_prog = nullptr; return false; }
        if (p->SetProcessDataProcW) p->SetProcessDataProcW(h, WcxProcDataW);
        if (p->SetChangeVolProcW) p->SetChangeVolProcW(h, WcxChangeVolW);
        while (true) {
            tHeaderDataExW hdr{};
            int r = p->ReadHeaderExW(h, &hdr);
            if (r != 0) break;
            std::wstring name = hdr.FileName;
            if (want(name)) {
                wchar_t* destPtr = dest.empty() ? nullptr : dest.data();
                int pr = p->ProcessFileW(h, PK_EXTRACT, destPtr, nullptr);
                if (pr != 0) { ok = false; }
                else any = true;
            } else {
                p->ProcessFileW(h, PK_SKIP, nullptr, nullptr);
            }
            if (prog) { prog->Pump(); if (prog->Cancelled()) { ok = false; break; } }
        }
        if (p->CloseArchive) p->CloseArchive(h);
        s_prog = nullptr;
        return ok && any;
    }
    if (p->OpenArchiveA && p->ReadHeaderExA && p->ProcessFileA) {
        std::string arcA = WideToAnsi(archive);
        std::string destA = WideToAnsi(dest);
        tOpenArchiveData data{};
        data.ArcName = arcA.data();
        data.OpenMode = PK_OM_EXTRACT;
        HANDLE h = p->OpenArchiveA(&data);
        if (!h || data.OpenResult != 0) { s_prog = nullptr; return false; }
        if (p->SetProcessDataProcA) p->SetProcessDataProcA(h, WcxProcDataA);
        if (p->SetChangeVolProcA) p->SetChangeVolProcA(h, WcxChangeVolA);
        while (true) {
            tHeaderDataEx hdr{};
            int r = p->ReadHeaderExA(h, &hdr);
            if (r != 0) break;
            std::wstring name = DosToWideName(hdr.FileName, 1024);
            if (want(name)) {
                int pr = p->ProcessFileA(h, PK_EXTRACT, destA.data(), nullptr);
                if (pr != 0) ok = false; else any = true;
            } else {
                p->ProcessFileA(h, PK_SKIP, nullptr, nullptr);
            }
            if (prog) { prog->Pump(); if (prog->Cancelled()) { ok = false; break; } }
        }
        if (p->CloseArchive) p->CloseArchive(h);
        s_prog = nullptr;
        return ok && any;
    }
    s_prog = nullptr;
    return false;
}

bool Plugins::WcxTest(WcxPlugin* p, const std::wstring& archive, std::wstring& report)
{
    if (!p) { report = L"No packer plugin"; return false; }
    int bad = 0, total = 0;
    auto run = [&](auto openFn, auto readFn, auto procFn, auto setProc, auto setChange) -> bool {
        (void)setProc; (void)setChange;
        return false;
    };
    (void)run;
    if (p->unicode && p->OpenArchiveW && p->ReadHeaderExW && p->ProcessFileW) {
        tOpenArchiveDataW data{};
        data.ArcName = const_cast<wchar_t*>(archive.c_str());
        data.OpenMode = PK_OM_EXTRACT;
        HANDLE h = p->OpenArchiveW(&data);
        if (!h || data.OpenResult != 0) { report = L"Cannot open archive"; return false; }
        if (p->SetProcessDataProcW) p->SetProcessDataProcW(h, WcxProcDataW);
        while (true) {
            tHeaderDataExW hdr{};
            if (p->ReadHeaderExW(h, &hdr) != 0) break;
            ++total;
            int r = p->ProcessFileW(h, PK_TEST, nullptr, nullptr);
            if (r != 0) ++bad;
        }
        if (p->CloseArchive) p->CloseArchive(h);
    } else if (p->OpenArchiveA && p->ReadHeaderExA && p->ProcessFileA) {
        std::string arcA = WideToAnsi(archive);
        tOpenArchiveData data{};
        data.ArcName = arcA.data();
        data.OpenMode = PK_OM_EXTRACT;
        HANDLE h = p->OpenArchiveA(&data);
        if (!h || data.OpenResult != 0) { report = L"Cannot open archive"; return false; }
        while (true) {
            tHeaderDataEx hdr{};
            if (p->ReadHeaderExA(h, &hdr) != 0) break;
            ++total;
            int r = p->ProcessFileA(h, PK_TEST, nullptr, nullptr);
            if (r != 0) ++bad;
        }
        if (p->CloseArchive) p->CloseArchive(h);
    } else { report = L"Plugin does not support testing"; return false; }
    report = (bad == 0) ? (L"Archive OK (" + std::to_wstring(total) + L" entries)")
                        : (L"Archive test failed for " + std::to_wstring(bad) + L" file(s)");
    return bad == 0;
}

bool Plugins::WcxPack(WcxPlugin* p, const std::wstring& archive, const std::wstring& srcDir,
                      const std::vector<std::wstring>& names, bool savePaths, bool moveFiles, OperationProgress* prog)
{
    if (!p) return false;
    s_prog = prog;
    int flags = (savePaths ? PK_PACK_SAVE_PATHS : 0) | (moveFiles ? PK_PACK_MOVE_FILES : 0);
    std::wstring src = srcDir;
    bool ok = false;
    if (p->unicode && p->PackFilesW) {
        std::vector<wchar_t> list;
        for (const auto& n : names) {
            list.insert(list.end(), n.begin(), n.end());
            list.push_back(L'\0');
        }
        list.push_back(L'\0');
        ok = p->PackFilesW(const_cast<wchar_t*>(archive.c_str()), nullptr,
                           const_cast<wchar_t*>(src.c_str()), list.data(), flags) == 0;
    } else if (p->PackFilesA) {
        std::string arcA = WideToAnsi(archive);
        std::string srcA = WideToAnsi(src);
        std::string list;
        for (const auto& n : names) {
            std::string a = WideToAnsi(n);
            list += a;
            list.push_back('\0');
        }
        list.push_back('\0');
        ok = p->PackFilesA(arcA.data(), nullptr, srcA.data(), list.data(), flags) == 0;
    }
    s_prog = nullptr;
    return ok;
}

bool Plugins::WcxDelete(WcxPlugin* p, const std::wstring& archive, const std::vector<std::wstring>& names)
{
    if (!p) return false;
    if (p->unicode && p->DeleteFilesW) {
        std::vector<wchar_t> list;
        for (const auto& n : names) { list.insert(list.end(), n.begin(), n.end()); list.push_back(L'\0'); }
        list.push_back(L'\0');
        return p->DeleteFilesW(const_cast<wchar_t*>(archive.c_str()), list.data()) == 0;
    }
    if (p->DeleteFilesA) {
        std::string arcA = WideToAnsi(archive);
        std::string list;
        for (const auto& n : names) { list += WideToAnsi(n); list.push_back('\0'); }
        list.push_back('\0');
        return p->DeleteFilesA(arcA.data(), list.data()) == 0;
    }
    return false;
}

// ------------------------------------------------------------------ WLX detect evaluator
namespace {
struct DetectValue {
    bool isNum = true;
    int64_t num = 0;
    std::wstring str;
};
struct DetectParser {
    std::wstring s;
    size_t pos = 0;
    std::wstring extU;
    uint64_t size = 0;
    bool force = false;
    std::string head;  // first 8192 bytes

    void Skip() { while (pos < s.size() && iswspace(s[pos])) ++pos; }
    bool Eat(const wchar_t* t)
    {
        Skip();
        size_t n = wcslen(t);
        if (s.compare(pos, n, t) == 0) { pos += n; return true; }
        return false;
    }
    std::wstring Word()
    {
        Skip();
        size_t start = pos;
        while (pos < s.size() && (iswalnum(s[pos]) || s[pos] == L'_')) ++pos;
        return s.substr(start, pos - start);
    }
    DetectValue Num(int64_t v) { DetectValue d; d.isNum = true; d.num = v; return d; }
    DetectValue Str(const std::wstring& v) { DetectValue d; d.isNum = false; d.str = v; return d; }

    DetectValue ParseOr()
    {
        DetectValue v = ParseAnd();
        while (true) {
            size_t save = pos;
            Skip();
            if (pos < s.size() && s[pos] == L'|') { ++pos; DetectValue r = ParseAnd(); v = Num((Truthy(v) || Truthy(r)) ? 1 : 0); }
            else { pos = save; break; }
        }
        return v;
    }
    DetectValue ParseAnd()
    {
        DetectValue v = ParseCompare();
        while (true) {
            size_t save = pos;
            Skip();
            if (pos < s.size() && s[pos] == L'&') { ++pos; DetectValue r = ParseCompare(); v = Num((Truthy(v) && Truthy(r)) ? 1 : 0); }
            else { pos = save; break; }
        }
        return v;
    }
    bool Truthy(const DetectValue& v) { return v.isNum ? v.num != 0 : !v.str.empty(); }
    int CompareVals(const DetectValue& a, const DetectValue& b, int& cmp)
    {
        cmp = 0;
        if (a.isNum && b.isNum) { cmp = a.num < b.num ? -1 : (a.num > b.num ? 1 : 0); return 1; }
        if (!a.isNum && !b.isNum) {
            int c = _wcsicmp(a.str.c_str(), b.str.c_str());
            cmp = c < 0 ? -1 : (c > 0 ? 1 : 0);
            return 1;
        }
        // single char vs number
        if (a.isNum && !b.isNum && b.str.size() == 1) { int64_t bv = (unsigned char)b.str[0]; cmp = a.num < bv ? -1 : (a.num > bv ? 1 : 0); return 1; }
        if (!a.isNum && a.str.size() == 1 && b.isNum) { int64_t av = (unsigned char)a.str[0]; cmp = av < b.num ? -1 : (av > b.num ? 1 : 0); return 1; }
        return 0;
    }
    DetectValue ParseCompare()
    {
        DetectValue v = ParseUnary();
        Skip();
        int op = 0;  // 1= 2!= 3< 4> 5<= 6>=
        if (Eat(L"!=")) op = 2;
        else if (Eat(L"<=")) op = 5;
        else if (Eat(L">=")) op = 6;
        else if (Eat(L"=")) op = 1;
        else if (Eat(L"<")) op = 3;
        else if (Eat(L">")) op = 4;
        if (!op) return v;
        DetectValue r = ParseUnary();
        int cmp = 0;
        if (!CompareVals(v, r, cmp)) return Num(0);
        bool res = false;
        switch (op) {
        case 1: res = cmp == 0; break;
        case 2: res = cmp != 0; break;
        case 3: res = cmp < 0; break;
        case 4: res = cmp > 0; break;
        case 5: res = cmp <= 0; break;
        case 6: res = cmp >= 0; break;
        }
        return Num(res ? 1 : 0);
    }
    DetectValue ParseUnary()
    {
        Skip();
        if (pos < s.size() && s[pos] == L'!') {
            // !(...) form, but != already handled at compare level when after operand.
            size_t save = pos;
            ++pos;
            Skip();
            if (pos < s.size() && s[pos] == L'(') {
                ++pos;
                DetectValue v = ParseOr();
                Skip();
                if (pos < s.size() && s[pos] == L')') ++pos;
                return Num(Truthy(v) ? 0 : 1);
            }
            pos = save;
        }
        return ParsePrimary();
    }
    DetectValue ParsePrimary()
    {
        Skip();
        if (pos >= s.size()) return Num(0);
        wchar_t c = s[pos];
        if (c == L'(') {
            ++pos;
            DetectValue v = ParseOr();
            Skip();
            if (pos < s.size() && s[pos] == L')') ++pos;
            return v;
        }
        if (c == L'"') {
            ++pos;
            std::wstring out;
            while (pos < s.size() && s[pos] != L'"') out.push_back(s[pos++]);
            if (pos < s.size()) ++pos;
            return Str(out);
        }
        if (c == L'[') {
            ++pos;
            int idx = 0;
            while (pos < s.size() && iswdigit(s[pos])) idx = idx * 10 + (s[pos++] - L'0');
            if (pos < s.size() && s[pos] == L']') ++pos;
            if (idx >= 0 && idx < (int)head.size()) {
                wchar_t ch = (wchar_t)(unsigned char)head[idx];
                return Str(std::wstring(1, ch));
            }
            return Str(L"");
        }
        if (iswdigit(c) || (c == L'-' && pos + 1 < s.size() && iswdigit(s[pos + 1]))) {
            bool neg = false;
            if (c == L'-') { neg = true; ++pos; }
            int64_t v = 0;
            while (pos < s.size() && iswdigit(s[pos])) v = v * 10 + (s[pos++] - L'0');
            return Num(neg ? -v : v);
        }
        std::wstring w = Word();
        std::wstring up = w;
        for (auto& ch : up) ch = (wchar_t)towupper(ch);
        if (up == L"EXT") return Str(extU);
        if (up == L"SIZE") return Num((int64_t)size);
        if (up == L"FORCE") return Num(force ? 1 : 0);
        if (up == L"MULTIMEDIA") return Num(1);
        if (up == L"FIND" || up == L"FINDI") {
            bool ci = up == L"FINDI";
            Skip();
            std::wstring needle;
            if (pos < s.size() && s[pos] == L'(') {
                ++pos;
                Skip();
                if (pos < s.size() && s[pos] == L'"') {
                    ++pos;
                    while (pos < s.size() && s[pos] != L'"') needle.push_back(s[pos++]);
                    if (pos < s.size()) ++pos;
                }
                Skip();
                if (pos < s.size() && s[pos] == L')') ++pos;
            }
            std::string n = WideToAnsi(needle);
            std::string h = head;
            if (ci) {
                for (auto& ch : n) ch = (char)tolower((unsigned char)ch);
                for (auto& ch : h) ch = (char)tolower((unsigned char)ch);
            }
            return Num(h.find(n) != std::string::npos ? 1 : 0);
        }
        // unknown identifier: consume parenthesised arg if any, false
        Skip();
        if (pos < s.size() && s[pos] == L'(') {
            int depth = 0;
            while (pos < s.size()) {
                if (s[pos] == L'(') ++depth;
                else if (s[pos] == L')') { --depth; ++pos; if (!depth) break; continue; }
                ++pos;
            }
        }
        return Num(0);
    }
};
}  // namespace

bool Plugins::WlxDetect(const WlxPlugin& p, const std::wstring& filePath, bool force)
{
    if (p.detect.empty()) return true;
    DetectParser ps;
    ps.s = p.detect;
    size_t dot = filePath.find_last_of(L'.');
    ps.extU = dot == std::wstring::npos ? L"" : filePath.substr(dot + 1);
    for (auto& c : ps.extU) c = (wchar_t)towupper(c);
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    ps.size = 0;
    if (GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad))
        ps.size = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    ps.force = force;
    HANDLE h = CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        std::vector<char> buf(8192);
        DWORD got = 0;
        if (ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr))
            ps.head.assign(buf.data(), got);
        CloseHandle(h);
    }
    DetectValue v = ps.ParseOr();
    return ps.Truthy(v);
}

// ------------------------------------------------------------------ WLX window
namespace {
struct ListerWin {
    HWND hwnd = nullptr;
    HWND child = nullptr;
    WlxPlugin* plugin = nullptr;

    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
    {
        ListerWin* self = reinterpret_cast<ListerWin*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<ListerWin*>(cs->lpCreateParams);
            self->hwnd = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
        }
        if (!self) return DefWindowProcW(h, msg, wp, lp);
        switch (msg) {
        case WM_SIZE: {
            if (self->child && IsWindow(self->child)) {
                RECT rc{ 0, 0, LOWORD(lp), HIWORD(lp) };
                MoveWindow(self->child, rc.left, rc.top, rc.right, rc.bottom, TRUE);
            }
            return 0;
        }
        case WM_SETFOCUS:
            if (self->child) SetFocus(self->child);
            return 0;
        case WM_CLOSE: {
            if (self->child && IsWindow(self->child)) {
                if (self->plugin && self->plugin->ListCloseWindow)
                    self->plugin->ListCloseWindow(self->child);
                else
                    DestroyWindow(self->child);
            }
            DestroyWindow(h);
            return 0;
        }
        case WM_DESTROY:
            delete self;
            return 0;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }
};
}

HWND Plugins::ShowLister(HWND owner, const std::wstring& filePath)
{
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = ListerWin::Proc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(tc::kFace);
        wc.lpszClassName = L"TCCloneLister";
        RegisterClassExW(&wc);
        registered = true;
    }
    for (auto& p : wlx_) {
        if (!WlxDetect(p, filePath, false)) continue;
        auto* self = new ListerWin();
        self->plugin = &p;
        HWND hwnd = CreateWindowExW(0, L"TCCloneLister", filePath.c_str(),
                                    WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, S(820), S(620),
                                    owner, nullptr, g_hInst, self);
        if (!hwnd) { delete self; continue; }
        HWND child = nullptr;
        if (p.ListLoadW) {
            child = p.ListLoadW(hwnd, const_cast<wchar_t*>(filePath.c_str()), 0);
        }
        if (!child && p.ListLoadA) {
            std::string a = WideToAnsi(filePath);
            child = p.ListLoadA(hwnd, a.data(), 0);
        }
        if (!child) {
            DestroyWindow(hwnd);
            continue;  // ListerWin deleted in WM_DESTROY
        }
        self->child = child;
        RECT rc{};
        GetClientRect(hwnd, &rc);
        MoveWindow(child, 0, 0, rc.right, rc.bottom, TRUE);
        ShowWindow(hwnd, SW_SHOW);
        SetFocus(child);
        return hwnd;
    }
    return nullptr;
}

// ------------------------------------------------------------------ WDX
bool Plugins::WdxGetValueText(WdxPlugin* p, const std::wstring& file, int fieldIndex, int unitIndex, std::wstring& out)
{
    out.clear();
    if (!p) return false;
    std::vector<unsigned char> buf(8192, 0);
    int r = 0;
    if (p->ContentGetValueW) {
        r = p->ContentGetValueW(const_cast<wchar_t*>(file.c_str()), fieldIndex, unitIndex, buf.data(), (int)buf.size(), 0);
    } else if (p->ContentGetValueA) {
        std::string a = WideToAnsi(file);
        r = p->ContentGetValueA(a.data(), fieldIndex, unitIndex, buf.data(), (int)buf.size(), 0);
    } else return false;
    if (r <= 0) return false;  // errors/delayed
    switch (r) {
    case FT_NUMERIC_32: {
        int32_t v = 0;
        memcpy(&v, buf.data(), 4);
        out = std::to_wstring(v);
        return true;
    }
    case FT_NUMERIC_64: {
        int64_t v = 0;
        memcpy(&v, buf.data(), 8);
        out = std::to_wstring(v);
        return true;
    }
    case FT_NUMERIC_FLOATING: {
        double v = 0;
        memcpy(&v, buf.data(), 8);
        const char*extra = (const char*)buf.data() + 8;
        if (extra[0]) { out = AnsiToWide(extra); return true; }
        wchar_t tmp[64];
        swprintf_s(tmp, L"%g", v);
        out = tmp;
        return true;
    }
    case FT_DATE: {
        WORD y = 0, m = 0, d = 0;
        memcpy(&y, buf.data(), 2); memcpy(&m, buf.data() + 2, 2); memcpy(&d, buf.data() + 4, 2);
        wchar_t tmp[32];
        swprintf_s(tmp, L"%02d.%02d.%04d", d, m, y);
        out = tmp;
        return true;
    }
    case FT_TIME: {
        WORD hh = 0, mm = 0, ss = 0;
        memcpy(&hh, buf.data(), 2); memcpy(&mm, buf.data() + 2, 2); memcpy(&ss, buf.data() + 4, 2);
        wchar_t tmp[32];
        swprintf_s(tmp, L"%02d:%02d:%02d", hh, mm, ss);
        out = tmp;
        return true;
    }
    case FT_BOOLEAN: {
        int32_t v = 0;
        memcpy(&v, buf.data(), 4);
        out = v ? L"True" : L"False";
        return true;
    }
    case FT_DATETIME: {
        FILETIME ft{};
        memcpy(&ft, buf.data(), 8);
        SYSTEMTIME st{}; FILETIME loc{};
        FileTimeToLocalFileTime(&ft, &loc);
        FileTimeToSystemTime(&loc, &st);
        wchar_t tmp[64];
        swprintf_s(tmp, L"%02d.%02d.%04d %02d:%02d:%02d", st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute, st.wSecond);
        out = tmp;
        return true;
    }
    case FT_STRINGW:
    case FT_FULLTEXTW: {
        out.assign((const wchar_t*)buf.data());
        return true;
    }
    default:  // string, multiplechoice, fulltext
        out = AnsiToWide((const char*)buf.data());
        return true;
    }
}

// ------------------------------------------------------------------ WFX callbacks
static int __stdcall WfxProgressW(int, WCHAR* SourceName, WCHAR* TargetName, int PercentDone)
{
    if (s_prog) {
        s_prog->Pump();
        std::wstring t;
        if (SourceName) t += SourceName;
        if (TargetName) t += L" -> ";
        if (TargetName) t += TargetName;
        if (!t.empty()) s_prog->SetText(t);
        if (PercentDone >= 0) s_prog->SetProgress((uint64_t)PercentDone, 100);
        if (s_prog->Cancelled()) return 0;
    }
    return 1;
}
static int __stdcall WfxProgressA(int, char* SourceName, char* TargetName, int PercentDone)
{
    if (s_prog) {
        s_prog->Pump();
        std::wstring t;
        if (SourceName) t += AnsiToWide(SourceName);
        if (TargetName) t += L" -> ";
        if (TargetName) t += AnsiToWide(TargetName);
        if (!t.empty()) s_prog->SetText(t);
        if (PercentDone >= 0) s_prog->SetProgress((uint64_t)PercentDone, 100);
        if (s_prog->Cancelled()) return 0;
    }
    return 1;
}
static void __stdcall WfxLogW(int, int, WCHAR*) {}
static void __stdcall WfxLogA(int, int, char*) {}

static BOOL __stdcall WfxRequestW(int, int RequestType, WCHAR* CustomTitle, WCHAR* CustomText, WCHAR* ReturnedText, int maxlen)
{
    const wchar_t* title = CustomTitle && CustomTitle[0] ? CustomTitle : L"Plugin";
    const wchar_t* text = CustomText ? CustomText : L"";
    switch (RequestType) {
    case 8:  // RT_MsgOK
        TcMsg(s_promptOwner, text, title, { L"OK" });
        return TRUE;
    case 9:  // RT_MsgYesNo
        return TcMsg(s_promptOwner, text, title, { L"Yes", L"No" }) == 0 ? TRUE : FALSE;
    case 10:  // RT_MsgOKCancel
        return TcMsg(s_promptOwner, text, title, { L"OK", L"Cancel" }) == 0 ? TRUE : FALSE;
    default: {
        std::wstring val;
        std::wstring prompt = text[0] ? text : title;
        if (TcInput(s_promptOwner, title, prompt.c_str(), val)) {
            wcscpy_s(ReturnedText, maxlen, val.c_str());
            return TRUE;
        }
        return FALSE;
    }
    }
}
static BOOL __stdcall WfxRequestA(int, int RequestType, char* CustomTitle, char* CustomText, char* ReturnedText, int maxlen)
{
    const char* title = CustomTitle && CustomTitle[0] ? CustomTitle : "Plugin";
    const char* text = CustomText ? CustomText : "";
    switch (RequestType) {
    case 8:
        TcMsg(s_promptOwner, AnsiToWide(text), AnsiToWide(title).c_str(), { L"OK" });
        return TRUE;
    case 9:
        return TcMsg(s_promptOwner, AnsiToWide(text), AnsiToWide(title).c_str(), { L"Yes", L"No" }) == 0 ? TRUE : FALSE;
    case 10:
        return TcMsg(s_promptOwner, AnsiToWide(text), AnsiToWide(title).c_str(), { L"OK", L"Cancel" }) == 0 ? TRUE : FALSE;
    default: {
        std::wstring val;
        std::wstring prompt = text[0] ? AnsiToWide(text) : AnsiToWide(title);
        if (TcInput(s_promptOwner, AnsiToWide(title).c_str(), prompt.c_str(), val)) {
            std::string a = WideToAnsi(val);
            strcpy_s(ReturnedText, maxlen, a.c_str());
            return TRUE;
        }
        return FALSE;
    }
    }
}
static int __stdcall WfxCryptW(int, int, int Mode, WCHAR* ConnectionName, WCHAR* Password, int maxlen)
{
    std::wstring conn = ConnectionName ? ConnectionName : L"";
    std::wstring key = Lower(conn);
    switch (Mode) {
    case 1:  // SAVE
        if (Password) s_passwords[key] = Password;
        return 1;
    case 2:
    case 3:  // LOAD / LOAD_NO_UI
        {
            auto it = s_passwords.find(key);
            if (it != s_passwords.end() && Password) {
                wcscpy_s(Password, maxlen, it->second.c_str());
                return 1;
            }
            return 0;
        }
    case 6:  // DELETE
        s_passwords.erase(key);
        return 1;
    default:
        return 1;
    }
}
static int __stdcall WfxCryptA(int, int, int Mode, char* ConnectionName, char* Password, int maxlen)
{
    std::wstring wconn = AnsiToWide(ConnectionName ? ConnectionName : "");
    std::wstring wpw = WfxCryptW(0, 0, Mode, const_cast<wchar_t*>(wconn.c_str()), nullptr, 0) ? L"" : L"";
    // Route through wide storage manually:
    std::wstring key = Lower(wconn);
    switch (Mode) {
    case 1:
        if (Password) s_passwords[key] = AnsiToWide(Password);
        return 1;
    case 2:
    case 3: {
        auto it = s_passwords.find(key);
        if (it != s_passwords.end() && Password) {
            std::string a = WideToAnsi(it->second);
            strcpy_s(Password, maxlen, a.c_str());
            return 1;
        }
        return 0;
    }
    case 6:
        s_passwords.erase(key);
        return 1;
    default:
        return 1;
    }
    (void)wpw;
}

// ------------------------------------------------------------------ WFX session
static RemoteInfoStruct MakeInfo(const RemoteEntry& e)
{
    RemoteInfoStruct ri{};
    ri.SizeLow = (DWORD)(e.size & 0xFFFFFFFFu);
    ri.SizeHigh = (DWORD)(e.size >> 32);
    ri.LastWriteTime = e.ft;
    ri.Attr = (int)e.attrs;
    return ri;
}

bool WfxSession::List(const std::wstring& remoteDir, std::vector<RemoteEntry>& out)
{
    out.clear();
    if (!plugin) return false;
    std::wstring dir = remoteDir;
    if (dir.empty()) dir = L"\\";
    if (plugin->FsFindFirstW && plugin->FsFindNextW && plugin->FsFindClose) {
        WIN32_FIND_DATAW fd{};
        HANDLE h = plugin->FsFindFirstW(dir.data(), &fd);
        if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_NO_MORE_FILES;
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            RemoteEntry re;
            re.name = fd.cFileName;
            re.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            re.ft = fd.ftLastWriteTime;
            re.attrs = fd.dwFileAttributes;
            re.dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            out.push_back(re);
        } while (plugin->FsFindNextW(h, &fd));
        plugin->FsFindClose(h);
        return true;
    }
    if (plugin->FsFindFirstA && plugin->FsFindNextA && plugin->FsFindClose) {
        std::string dirA = WideToAnsi(dir);
        WIN32_FIND_DATAA fd{};
        HANDLE h = plugin->FsFindFirstA(dirA.data(), &fd);
        if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_NO_MORE_FILES;
        do {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
            RemoteEntry re;
            re.name = AnsiToWide(fd.cFileName);
            re.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            re.ft = fd.ftLastWriteTime;
            re.attrs = fd.dwFileAttributes;
            re.dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            out.push_back(re);
        } while (plugin->FsFindNextA(h, &fd));
        plugin->FsFindClose(h);
        return true;
    }
    return false;
}

bool WfxSession::Download(const RemoteEntry& entry, const std::wstring& remoteFull, const std::wstring& localFile)
{
    RemoteInfoStruct ri = MakeInfo(entry);
    if (plugin->FsGetFileW) {
        int r = plugin->FsGetFileW(const_cast<wchar_t*>(remoteFull.data()), const_cast<wchar_t*>(localFile.c_str()),
                                   FS_COPYFLAGS_OVERWRITE, &ri);
        return r == FS_FILE_OK;
    }
    if (plugin->FsGetFileA) {
        std::string a = WideToAnsi(remoteFull), b = WideToAnsi(localFile);
        int r = plugin->FsGetFileA(a.data(), b.data(), FS_COPYFLAGS_OVERWRITE, &ri);
        return r == FS_FILE_OK;
    }
    return false;
}

bool WfxSession::Upload(const std::wstring& localFile, const std::wstring& remoteFull)
{
    if (plugin->FsPutFileW) {
        int r = plugin->FsPutFileW(const_cast<wchar_t*>(localFile.c_str()), const_cast<wchar_t*>(remoteFull.data()), FS_COPYFLAGS_OVERWRITE);
        return r == FS_FILE_OK;
    }
    if (plugin->FsPutFileA) {
        std::string a = WideToAnsi(localFile), b = WideToAnsi(remoteFull);
        int r = plugin->FsPutFileA(a.data(), b.data(), FS_COPYFLAGS_OVERWRITE);
        return r == FS_FILE_OK;
    }
    return false;
}

bool WfxSession::Delete(const std::wstring& remoteFull, bool dir)
{
    if (dir) {
        if (plugin->FsRemoveDirW) return plugin->FsRemoveDirW(const_cast<wchar_t*>(remoteFull.data())) != FALSE;
        if (plugin->FsRemoveDirA) { std::string a = WideToAnsi(remoteFull); return plugin->FsRemoveDirA(a.data()) != FALSE; }
        return false;
    }
    if (plugin->FsDeleteFileW) return plugin->FsDeleteFileW(const_cast<wchar_t*>(remoteFull.data())) != FALSE;
    if (plugin->FsDeleteFileA) { std::string a = WideToAnsi(remoteFull); return plugin->FsDeleteFileA(a.data()) != FALSE; }
    return false;
}

bool WfxSession::MkDir(const std::wstring& remoteFull)
{
    if (plugin->FsMkDirW) return plugin->FsMkDirW(const_cast<wchar_t*>(remoteFull.data())) != FALSE;
    if (plugin->FsMkDirA) { std::string a = WideToAnsi(remoteFull); return plugin->FsMkDirA(a.data()) != FALSE; }
    return false;
}

bool WfxSession::Rename(const std::wstring& oldFull, const std::wstring& newFull, bool move, const RemoteEntry* info)
{
    RemoteEntry empty{};
    RemoteInfoStruct ri = MakeInfo(info ? *info : empty);
    if (plugin->FsRenMovFileW) {
        return plugin->FsRenMovFileW(const_cast<wchar_t*>(oldFull.data()), const_cast<wchar_t*>(newFull.data()), move ? TRUE : FALSE, TRUE, &ri) == FS_FILE_OK;
    }
    if (plugin->FsRenMovFileA) {
        std::string a = WideToAnsi(oldFull), b = WideToAnsi(newFull);
        return plugin->FsRenMovFileA(a.data(), b.data(), move ? TRUE : FALSE, TRUE, &ri) == FS_FILE_OK;
    }
    return false;
}

int WfxSession::Execute(const std::wstring& remoteFull, const std::wstring& verb)
{
    if (plugin->FsExecuteFileW)
        return plugin->FsExecuteFileW(s_promptOwner, const_cast<wchar_t*>(remoteFull.data()), const_cast<wchar_t*>(verb.c_str()));
    if (plugin->FsExecuteFileA) {
        std::string a = WideToAnsi(remoteFull), b = WideToAnsi(verb);
        return plugin->FsExecuteFileA(s_promptOwner, a.data(), b.data());
    }
    return FS_EXEC_ERROR;
}

// ------------------------------------------------------------------ load all
void Plugins::LoadAll(HWND mainHwnd)
{
    mainHwnd_ = mainHwnd;
    s_promptOwner = mainHwnd;
    wcx_.clear(); wlx_.clear(); wdx_.clear(); wfx_.clear();

    auto splitExts = [](const std::wstring& s) {
        std::vector<std::wstring> out;
        size_t pos = 0;
        while (pos <= s.size()) {
            size_t sep = s.find_first_of(L";,", pos);
            std::wstring one = s.substr(pos, sep == std::wstring::npos ? std::wstring::npos : sep - pos);
            size_t a = one.find_first_not_of(L" \t");
            size_t b = one.find_last_not_of(L" \t");
            if (a != std::wstring::npos) {
                std::wstring e = Lower(one.substr(a, b - a + 1));
                if (!e.empty() && e[0] == L'.') e.erase(e.begin());
                out.push_back(e);
            }
            if (sep == std::wstring::npos) break;
            pos = sep + 1;
        }
        return out;
    };

    int wfxNr = 0;
    for (const auto& reg : g_settings.plugins) {
        std::wstring kind = reg.kind;
        for (auto& c : kind) c = (wchar_t)towupper(c);
        std::wstring path = ResolvePluginPath(reg.path);
        HMODULE mod = LoadLibraryW(path.c_str());
        if (!mod) continue;

        if (kind == L"WCX") {
            WcxPlugin p;
            p.mod = mod;
            p.path = path;
            p.exts = splitExts(reg.exts);
            p.OpenArchiveW = Proc<HANDLE(__stdcall*)(tOpenArchiveDataW*)>(mod, "OpenArchiveW");
            p.ReadHeaderExW = Proc<int(__stdcall*)(HANDLE, tHeaderDataExW*)>(mod, "ReadHeaderExW");
            p.ProcessFileW = Proc<int(__stdcall*)(HANDLE, int, WCHAR*, WCHAR*)>(mod, "ProcessFileW");
            p.PackFilesW = Proc<int(__stdcall*)(WCHAR*, WCHAR*, WCHAR*, WCHAR*, int)>(mod, "PackFilesW");
            p.DeleteFilesW = Proc<int(__stdcall*)(WCHAR*, WCHAR*)>(mod, "DeleteFilesW");
            p.CanYouHandleThisFileW = Proc<BOOL(__stdcall*)(WCHAR*)>(mod, "CanYouHandleThisFileW");
            p.SetProcessDataProcW = Proc<void(__stdcall*)(HANDLE, tProcessDataProcW)>(mod, "SetProcessDataProcW");
            p.SetChangeVolProcW = Proc<void(__stdcall*)(HANDLE, tChangeVolProcW)>(mod, "SetChangeVolProcW");
            p.OpenArchiveA = Proc<HANDLE(__stdcall*)(tOpenArchiveData*)>(mod, "OpenArchive");
            p.ReadHeaderExA = Proc<int(__stdcall*)(HANDLE, tHeaderDataEx*)>(mod, "ReadHeaderEx");
            p.ProcessFileA = Proc<int(__stdcall*)(HANDLE, int, char*, char*)>(mod, "ProcessFile");
            p.PackFilesA = Proc<int(__stdcall*)(char*, char*, char*, char*, int)>(mod, "PackFiles");
            p.DeleteFilesA = Proc<int(__stdcall*)(char*, char*)>(mod, "DeleteFiles");
            p.CanYouHandleThisFileA = Proc<BOOL(__stdcall*)(char*)>(mod, "CanYouHandleThisFile");
            p.SetProcessDataProcA = Proc<void(__stdcall*)(HANDLE, tProcessDataProcA)>(mod, "SetProcessDataProc");
            p.SetChangeVolProcA = Proc<void(__stdcall*)(HANDLE, tChangeVolProcA)>(mod, "SetChangeVolProc");
            p.CloseArchive = Proc<int(__stdcall*)(HANDLE)>(mod, "CloseArchive");
            p.GetPackerCaps = Proc<int(__stdcall*)()>(mod, "GetPackerCaps");
            p.ConfigurePacker = Proc<void(__stdcall*)(HWND)>(mod, "ConfigurePacker");
            p.unicode = (p.OpenArchiveW != nullptr);
            if (p.OpenArchiveW || p.OpenArchiveA)
                wcx_.push_back(p);
            else
                FreeLibrary(mod);
        } else if (kind == L"WLX") {
            WlxPlugin p;
            p.mod = mod;
            p.path = path;
            p.ListLoadW = Proc<HWND(__stdcall*)(HWND, WCHAR*, int)>(mod, "ListLoadW");
            p.ListLoadA = Proc<HWND(__stdcall*)(HWND, char*, int)>(mod, "ListLoad");
            p.ListCloseWindow = Proc<void(__stdcall*)(HWND)>(mod, "ListCloseWindow");
            p.ListGetDetectStringW = Proc<void(__stdcall*)(WCHAR*, int)>(mod, "ListGetDetectStringW");
            p.ListGetDetectStringA = Proc<void(__stdcall*)(char*, int)>(mod, "ListGetDetectString");
            if (p.ListGetDetectStringW) {
                wchar_t buf[2048]{};
                p.ListGetDetectStringW(buf, 2048);
                p.detect = buf;
            } else if (p.ListGetDetectStringA) {
                char buf[2048]{};
                p.ListGetDetectStringA(buf, 2048);
                p.detect = AnsiToWide(buf);
            }
            if (p.ListLoadW || p.ListLoadA)
                wlx_.push_back(p);
            else
                FreeLibrary(mod);
        } else if (kind == L"WDX") {
            WdxPlugin p;
            p.mod = mod;
            p.path = path;
            p.ContentGetValueW = Proc<int(__stdcall*)(WCHAR*, int, int, void*, int, int)>(mod, "ContentGetValueW");
            p.ContentGetValueA = Proc<int(__stdcall*)(char*, int, int, void*, int, int)>(mod, "ContentGetValue");
            auto getSupportedA = Proc<int(__stdcall*)(int, char*, char*, int)>(mod, "ContentGetSupportedField");
            auto getSupportedW = Proc<int(__stdcall*)(int, WCHAR*, WCHAR*, int)>(mod, "ContentGetSupportedFieldW");
            if (getSupportedW && (p.ContentGetValueW || p.ContentGetValueA)) {
                for (int i = 0; i < 500; ++i) {
                    wchar_t name[1024]{}, units[1024]{};
                    int t = getSupportedW(i, name, units, 1024);
                    if (t == FT_NOMOREFIELDS || t < 0) break;
                    WdxField f;
                    f.name = name; f.units = units; f.type = t;
                    p.fields.push_back(f);
                }
            } else if (getSupportedA) {
                for (int i = 0; i < 500; ++i) {
                    char name[1024]{}, units[1024]{};
                    int t = getSupportedA(i, name, units, 1024);
                    if (t == FT_NOMOREFIELDS || t < 0) break;
                    WdxField f;
                    f.name = AnsiToWide(name); f.units = AnsiToWide(units); f.type = t;
                    p.fields.push_back(f);
                }
            }
            if (p.ContentGetValueW || p.ContentGetValueA)
                wdx_.push_back(p);
            else
                FreeLibrary(mod);
        } else if (kind == L"WFX") {
            WfxPlugin p;
            p.mod = mod;
            p.path = path;
            p.nr = wfxNr;
            p.FsFindFirstW = Proc<HANDLE(__stdcall*)(WCHAR*, WIN32_FIND_DATAW*)>(mod, "FsFindFirstW");
            p.FsFindNextW = Proc<BOOL(__stdcall*)(HANDLE, WIN32_FIND_DATAW*)>(mod, "FsFindNextW");
            p.FsFindClose = Proc<int(__stdcall*)(HANDLE)>(mod, "FsFindClose");
            p.FsGetFileW = Proc<int(__stdcall*)(WCHAR*, WCHAR*, int, RemoteInfoStruct*)>(mod, "FsGetFileW");
            p.FsPutFileW = Proc<int(__stdcall*)(WCHAR*, WCHAR*, int)>(mod, "FsPutFileW");
            p.FsDeleteFileW = Proc<BOOL(__stdcall*)(WCHAR*)>(mod, "FsDeleteFileW");
            p.FsRemoveDirW = Proc<BOOL(__stdcall*)(WCHAR*)>(mod, "FsRemoveDirW");
            p.FsMkDirW = Proc<BOOL(__stdcall*)(WCHAR*)>(mod, "FsMkDirW");
            p.FsRenMovFileW = Proc<int(__stdcall*)(WCHAR*, WCHAR*, BOOL, BOOL, RemoteInfoStruct*)>(mod, "FsRenMovFileW");
            p.FsExecuteFileW = Proc<int(__stdcall*)(HWND, WCHAR*, WCHAR*)>(mod, "FsExecuteFileW");
            p.FsGetDefRootNameW = Proc<void(__stdcall*)(WCHAR*, int)>(mod, "FsGetDefRootNameW");
            p.FsFindFirstA = Proc<HANDLE(__stdcall*)(char*, WIN32_FIND_DATAA*)>(mod, "FsFindFirst");
            p.FsFindNextA = Proc<BOOL(__stdcall*)(HANDLE, WIN32_FIND_DATAA*)>(mod, "FsFindNext");
            p.FsGetFileA = Proc<int(__stdcall*)(char*, char*, int, RemoteInfoStruct*)>(mod, "FsGetFile");
            p.FsPutFileA = Proc<int(__stdcall*)(char*, char*, int)>(mod, "FsPutFile");
            p.FsDeleteFileA = Proc<BOOL(__stdcall*)(char*)>(mod, "FsDeleteFile");
            p.FsRemoveDirA = Proc<BOOL(__stdcall*)(char*)>(mod, "FsRemoveDir");
            p.FsMkDirA = Proc<BOOL(__stdcall*)(char*)>(mod, "FsMkDir");
            p.FsRenMovFileA = Proc<int(__stdcall*)(char*, char*, BOOL, BOOL, RemoteInfoStruct*)>(mod, "FsRenMovFile");
            p.FsExecuteFileA = Proc<int(__stdcall*)(HWND, char*, char*)>(mod, "FsExecuteFile");
            p.FsGetDefRootNameA = Proc<void(__stdcall*)(char*, int)>(mod, "FsGetDefRootName");

            auto fsInitW = Proc<int(__stdcall*)(int, tProgressProcW, tLogProcW, tRequestProcW)>(mod, "FsInitW");
            auto fsInitA = Proc<int(__stdcall*)(int, tProgressProcA, tLogProcA, tRequestProcA)>(mod, "FsInit");
            auto fsSetCryptW = Proc<void(__stdcall*)(tCryptProcW, int, int)>(mod, "FsSetCryptCallbackW");
            auto fsSetCryptA = Proc<void(__stdcall*)(tCryptProcA, int, int)>(mod, "FsSetCryptCallback");
            if (p.FsFindFirstW || p.FsFindFirstA) {
                if (fsInitW) fsInitW(wfxNr, WfxProgressW, WfxLogW, WfxRequestW);
                else if (fsInitA) fsInitA(wfxNr, WfxProgressA, WfxLogA, WfxRequestA);
                if (fsSetCryptW) fsSetCryptW(WfxCryptW, wfxNr, 0);
                else if (fsSetCryptA) fsSetCryptA(WfxCryptA, wfxNr, 0);
                if (p.FsGetDefRootNameW) {
                    wchar_t buf[1024]{};
                    p.FsGetDefRootNameW(buf, 1024);
                    p.defRoot = buf;
                } else if (p.FsGetDefRootNameA) {
                    char buf[1024]{};
                    p.FsGetDefRootNameA(buf, 1024);
                    p.defRoot = AnsiToWide(buf);
                }
                wfx_.push_back(p);
                ++wfxNr;
            } else {
                FreeLibrary(mod);
            }
        }
    }
}
