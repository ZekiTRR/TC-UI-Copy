#include "util.h"
#include "settings.h"
#include "theme.h"

HINSTANCE g_hInst = nullptr;
int g_dpi = 96;
HFONT g_fontUI = nullptr;
HFONT g_fontUIBold = nullptr;
HBRUSH g_brFace = nullptr;
HBRUSH g_brWhite = nullptr;
IconLib g_icons;

static std::map<COLORREF, HBRUSH> g_brushCache;

std::wstring ExeDir()
{
    wchar_t buf[MAX_PATH * 2]{};
    GetModuleFileNameW(g_hInst, buf, (DWORD)std::size(buf));
    std::wstring p(buf);
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? p : p.substr(0, pos);
}

std::wstring Lower(std::wstring s)
{
    if (!s.empty()) CharLowerBuffW(s.data(), (DWORD)s.size());
    return s;
}

std::wstring FindTcFile(const wchar_t* name)
{
    std::wstring dir = ExeDir();
    for (int i = 0; i < 6; ++i) {
        std::wstring p = JoinPath(dir, name);
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
        size_t pos = dir.find_last_of(L"\\/");
        if (pos == std::wstring::npos) break;
        dir = dir.substr(0, pos);
    }
    wchar_t cwd[MAX_PATH * 2]{};
    GetCurrentDirectoryW((DWORD)std::size(cwd), cwd);
    std::wstring p = JoinPath(cwd, name);
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES ? p : std::wstring{};
}

std::wstring JoinPath(const std::wstring& dir, const std::wstring& name)
{
    if (dir.empty()) return name;
    wchar_t last = dir.back();
    if (last == L'\\' || last == L'/') return dir + name;
    return dir + L"\\" + name;
}

std::wstring FormatThousands(uint64_t v)
{
    std::wstring digits = std::to_wstring(v);
    std::wstring out;
    int count = 0;
    for (auto it = digits.rbegin(); it != digits.rend(); ++it) {
        if (count && count % 3 == 0) out.push_back(L'\xA0');
        out.push_back(*it);
        ++count;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

void InitFonts()
{
    if (g_fontUI) DeleteObject(g_fontUI);
    if (g_fontUIBold) DeleteObject(g_fontUIBold);
    if (g_brFace) DeleteObject(g_brFace);
    if (g_brWhite) DeleteObject(g_brWhite);
    int h = g_settings.fontHeight;
    if (h < 8 || h > 20) h = 12;
    LOGFONTW lf{};
    lf.lfHeight = -S(h);
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Segoe UI");
    g_fontUI = CreateFontIndirectW(&lf);
    lf.lfWeight = FW_BOLD;
    g_fontUIBold = CreateFontIndirectW(&lf);
    g_brFace = CreateSolidBrush(tc::kFace);
    g_brWhite = CreateSolidBrush(tc::kWhite);
}

void FillRectClr(HDC dc, const RECT& rc, COLORREF clr)
{
    auto it = g_brushCache.find(clr);
    HBRUSH br;
    if (it == g_brushCache.end()) {
        br = CreateSolidBrush(clr);
        g_brushCache[clr] = br;
    } else {
        br = it->second;
    }
    FillRect(dc, &rc, br);
}

void FrameRectClr(HDC dc, const RECT& rc, COLORREF clr)
{
    auto it = g_brushCache.find(clr);
    HBRUSH br;
    if (it == g_brushCache.end()) {
        br = CreateSolidBrush(clr);
        g_brushCache[clr] = br;
    } else {
        br = it->second;
    }
    FrameRect(dc, &rc, br);
}

void DrawTextClr(HDC dc, const std::wstring& s, RECT rc, HFONT font, COLORREF clr, UINT fmt)
{
    HFONT old = (HFONT)SelectObject(dc, font ? font : g_fontUI);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, clr);
    DrawTextW(dc, s.c_str(), (int)s.size(), &rc, fmt);
    SelectObject(dc, old);
}

SIZE MeasureText(HDC dc, const std::wstring& s, HFONT font)
{
    HFONT old = (HFONT)SelectObject(dc, font ? font : g_fontUI);
    SIZE sz{};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    SelectObject(dc, old);
    return sz;
}

static std::wstring FindIconLibraryEx(const wchar_t* dllName)
{
    std::vector<std::wstring> tries;
    std::wstring dir = ExeDir();
    for (int i = 0; i < 5; ++i) {
        tries.push_back(JoinPath(dir, dllName));
        size_t pos = dir.find_last_of(L"\\/");
        if (pos == std::wstring::npos) break;
        dir = dir.substr(0, pos);
    }
    wchar_t cwd[MAX_PATH * 2]{};
    GetCurrentDirectoryW((DWORD)std::size(cwd), cwd);
    tries.push_back(JoinPath(cwd, dllName));
    for (const auto& t : tries) {
        if (GetFileAttributesW(t.c_str()) != INVALID_FILE_ATTRIBUTES)
            return t;
    }
    return {};
}

bool IconLib::Load()
{
    return LoadDark(dark_);
}

void IconLib::SetDark(bool dark)
{
    if (dark_ == dark && Loaded()) return;
    for (auto& [k, icon] : cache_)
        if (icon) DestroyIcon(icon);
    cache_.clear();
    if (mod_) { FreeLibrary(mod_); mod_ = nullptr; }
    ids_.clear();
    assetDir_.clear();
    assetCount_ = 0;
    dark_ = dark;
    LoadDark(dark);
}

bool IconLib::LoadDark(bool dark)
{
    dark_ = dark;
    const wchar_t* dllName = dark ? L"WCMICON2.DLL" : L"WCMICONS.DLL";
    const wchar_t* assetSub = dark ? L"assets\\wcmicon2" : L"assets\\wcmicons";
    std::wstring path = FindIconLibraryEx(dllName);
    if (path.empty() && dark) path = FindIconLibraryEx(L"WCMICONS.DLL");
    if (!path.empty()) {
        mod_ = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        if (mod_) {
            struct Ctx { std::vector<int>* ids; } ctx{ &ids_ };
            EnumResourceNamesW(mod_, RT_GROUP_ICON,
                [](HMODULE, LPCWSTR, LPWSTR name, LONG_PTR param) -> BOOL {
                    auto* c = reinterpret_cast<Ctx*>(param);
                    if (IS_INTRESOURCE(name))
                        c->ids->push_back((int)(INT_PTR)name);
                    return TRUE;
                }, (LONG_PTR)&ctx);
            std::sort(ids_.begin(), ids_.end());
            ids_.erase(std::unique(ids_.begin(), ids_.end()), ids_.end());
            if (!ids_.empty()) return true;
        }
        if (mod_) { FreeLibrary(mod_); mod_ = nullptr; }
    }

    // Fallback: extracted asset tree (assets/wcmicons|wcmicon2/idxNNN_idRRR.ico).
    const wchar_t* subs[2] = { assetSub, dark ? L"assets\\wcmicons" : L"assets\\wcmicon2" };
    for (const wchar_t* sub : subs) {
        std::wstring dir = ExeDir();
        for (int i = 0; i < 7; ++i) {
            std::wstring cand = JoinPath(dir, sub);
            std::wstring probe = JoinPath(cand, L"idx000_id001.ico");
            if (GetFileAttributesW(probe.c_str()) != INVALID_FILE_ATTRIBUTES) {
                assetDir_ = cand;
                break;
            }
            size_t pos = dir.find_last_of(L"\\/");
            if (pos == std::wstring::npos) break;
            dir = dir.substr(0, pos);
        }
        if (!assetDir_.empty()) break;
    }
    if (!assetDir_.empty()) {
        WIN32_FIND_DATAW fd{};
        HANDLE f = FindFirstFileW(JoinPath(assetDir_, L"idx*.ico").c_str(), &fd);
        if (f != INVALID_HANDLE_VALUE) {
            do { ++assetCount_; } while (FindNextFileW(f, &fd));
            FindClose(f);
        }
        if (assetCount_ > 0) return true;
    }
    return false;
}

HICON IconLib::Get(int index, int size)
{
    if (!Loaded() || index < 0 || index >= Count()) return nullptr;
    auto key = std::make_pair(index, size);
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second;
    HICON icon = nullptr;
    if (mod_) {
        icon = (HICON)LoadImageW(mod_, MAKEINTRESOURCEW(ids_[index]), IMAGE_ICON,
                                 S(size), S(size), LR_DEFAULTCOLOR);
    } else {
        wchar_t name[64];
        swprintf_s(name, L"idx%03d_id%03d.ico", index, index + 1);
        std::wstring p = JoinPath(assetDir_, name);
        icon = (HICON)LoadImageW(nullptr, p.c_str(), IMAGE_ICON, S(size), S(size), LR_LOADFROMFILE);
    }
    cache_[key] = icon;
    return icon;
}

HICON LoadFileIcon(const std::wstring& path, int index, int size)
{
    HICON hLarge = nullptr, hSmall = nullptr;
    UINT n = ExtractIconExW(path.c_str(), index, &hLarge, &hSmall, 1);
    if (!n) return nullptr;
    HICON result = nullptr;
    if (size <= 16 && hSmall) { result = hSmall; if (hLarge) DestroyIcon(hLarge); }
    else if (hLarge) { result = hLarge; if (hSmall) DestroyIcon(hSmall); }
    else result = hSmall;
    return result;
}

HICON LoadAppIcon(int size)
{
    HICON h = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, S(size), S(size), 0);
    if (!h) h = (HICON)LoadImageW(nullptr, IDI_APPLICATION, IMAGE_ICON, S(size), S(size), 0);
    return h;
}
