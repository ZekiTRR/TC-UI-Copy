#include "panel.h"
#include "dialogs.h"
#include "fileops.h"
#include "settings.h"
#include "theme.h"
#include "util.h"
#include "zip.h"
#include <gdiplus.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <cstdint>

static constexpr UINT WM_APP_PANEL_PATH = WM_APP + 10;
static constexpr UINT WM_APP_PANEL_ACTIVATE = WM_APP + 11;
static constexpr UINT WM_TIMER_QUICKSEARCH = 1;

static std::wstring StripTrailingSlash(std::wstring p)
{
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/'))
        p.pop_back();
    return p;
}
static std::wstring ParentPathNormal(const std::wstring& p)
{
    std::wstring s = StripTrailingSlash(p);
    size_t pos = s.find_last_of(L'\\');
    if (pos == std::wstring::npos) return s;
    if (pos < 2) return s.substr(0, 3);
    return s.substr(0, pos);
}
static std::wstring ParentOfPath(const std::wstring& p)
{
    std::wstring s = p;
    while (s.size() > 1 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    size_t pos = s.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L".";
    if (pos < 2 && s.size() >= 3) return s.substr(0, 3);
    return s.substr(0, pos);
}
static std::wstring DisplayPathMask(const std::wstring& path, const std::wstring& filter)
{
    std::wstring s = path;
    if (s.size() >= 2 && s[1] == L':')
        s[0] = (wchar_t)towlower(s[0]);
    if (s.empty()) return filter.empty() ? L"*.*" : filter;
    if (s.back() != L'\\') s += L'\\';
    return s + (filter.empty() ? L"*.*" : filter);
}
static std::wstring BaseNameOf(const std::wstring& p)
{
    std::wstring s = p;
    while (s.size() > 1 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    size_t pos = s.find_last_of(L"\\/");
    return pos == std::wstring::npos ? s : s.substr(pos + 1);
}
static std::wstring ExtOf(const std::wstring& name, bool isdir)
{
    if (isdir) return {};
    size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot == 0) return {};
    return name.substr(dot + 1);
}
static HICON EntryIcon(const std::wstring& name, DWORD attrs)
{
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(name.c_str(), attrs, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES))
        return sfi.hIcon;
    return nullptr;
}
static std::wstring AttrString(DWORD a)
{
    std::wstring s;
    s += (a & FILE_ATTRIBUTE_READONLY) ? L'r' : L'-';
    s += (a & FILE_ATTRIBUTE_HIDDEN) ? L'h' : L'-';
    s += (a & FILE_ATTRIBUTE_SYSTEM) ? L's' : L'-';
    s += (a & FILE_ATTRIBUTE_ARCHIVE) ? L'a' : L'-';
    return s;
}
static bool IsImageExt(const std::wstring& name)
{
    std::wstring e = Lower(ExtOf(name, false));
    return e == L"jpg" || e == L"jpeg" || e == L"png" || e == L"bmp" || e == L"gif" || e == L"tif" || e == L"tiff" || e == L"webp";
}
static std::wstring RemoteJoinFtp(const std::wstring& dir, const std::wstring& name)
{
    std::wstring d = dir.empty() ? L"/" : dir;
    if (d.back() != L'/') d += L'/';
    return d + name;
}
static std::wstring RemoteJoinWfx(const std::wstring& dir, const std::wstring& name)
{
    std::wstring d = dir.empty() ? L"\\" : dir;
    if (d.back() != L'\\') d += L'\\';
    return d + name;
}
static std::wstring ParentRemoteFtp(std::wstring p)
{
    if (p.size() > 1 && p.back() == L'/') p.pop_back();
    size_t pos = p.find_last_of(L'/');
    if (pos == std::wstring::npos || pos == 0) return L"/";
    return p.substr(0, pos);
}
static std::wstring ParentRemoteWfx(std::wstring p)
{
    if (p.size() > 1 && p.back() == L'\\') p.pop_back();
    size_t pos = p.find_last_of(L'\\');
    if (pos == std::wstring::npos || pos == 0) return L"\\";
    return p.substr(0, pos);
}

std::wstring FilePanel::Path() const
{
    if (mode_ == PanelMode::Archive) {
        if (archiveInner_.empty()) return archiveFile_;
        return archiveFile_ + L"\\" + archiveInner_;
    }
    if (mode_ == PanelMode::Ftp) {
        std::wstring host = ftp_ ? ftp_->Host() : L"";
        return L"ftp://" + host + ftpDir_;
    }
    if (mode_ == PanelMode::Wfx) {
        std::wstring root = wfxPlugin_ ? wfxPlugin_->defRoot : L"\\";
        if (root.empty()) root = L"\\";
        std::wstring dir = wfxDir_;
        if (dir == L"\\" || dir.empty()) return StripTrailingSlash(root + L"\\");
        if (!root.empty() && root.back() == L'\\' && !dir.empty() && dir[0] == L'\\')
            dir.erase(dir.begin());
        if (!root.empty() && root.back() != L'\\') root += L'\\';
        return root + dir;
    }
    if (mode_ == PanelMode::Virtual && !virtualBase_.empty())
        return virtualBase_;
    return path_;
}

bool FilePanel::Create(HWND parent, int index)
{
    index_ = index;
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = Proc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"TCCloneFilePanel";
        RegisterClassExW(&wc);
        registered = true;
    }
    hwnd_ = CreateWindowExW(0, L"TCCloneFilePanel", nullptr,
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, 0, 0, parent, nullptr, g_hInst, this);
    if (!hwnd_) return false;
    DragAcceptFiles(hwnd_, TRUE);
    showHidden_ = g_settings.showHidden;
    path_ = L"C:\\";
    Navigate(path_);
    return true;
}

void FilePanel::Layout(int x, int y, int w, int h)
{
    width_ = w; height_ = h;
    if (hwnd_) MoveWindow(hwnd_, x, y, w, h, TRUE);
    rcHeader_ = { 0, 0, w, S(26) };
    rcTabs_ = { 0, S(26), w, S(45) };
    rcCols_ = { 0, S(45), w, S(66) };
    int statusTop = h - S(22);
    rcList_ = { 2, S(66), w - 2, statusTop };
    rcStatus_ = { 0, statusTop, w, h - 2 };
    rcCombo_ = { 1, 1, 1 + S(50), 1 + S(23) };
    rcRoot_ = { w - S(40), 1, w - S(20), 1 + S(23) };
    rcParent_ = { w - S(20), 1, w, 1 + S(23) };
    rcTabStar_ = { w - S(40), S(27), w - S(20), S(44) };
    rcTabArrow_ = { w - S(20), S(27), w, S(44) };
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void FilePanel::UpdateVolume()
{
    volumeText_.clear();
    if (mode_ == PanelMode::Archive) {
        volumeText_ = L"[" + BaseNameOf(archiveFile_) + L"]";
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (mode_ == PanelMode::Ftp) {
        volumeText_ = L"[" + (ftp_ ? ftp_->Host() : std::wstring{}) + L"]  " + ftpDir_;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (mode_ == PanelMode::Wfx) {
        volumeText_ = wfxPlugin_ ? wfxPlugin_->defRoot : L"";
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (mode_ == PanelMode::Virtual) {
        volumeText_ = L"[" + virtualTitle_ + L"]";
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    std::wstring root = path_.substr(0, std::min<size_t>(3, path_.size()));
    if (root.size() >= 2 && root[1] == L':') {
        wchar_t label[256]{};
        DWORD serial = 0, maxComp = 0, flags = 0;
        wchar_t fs[64]{};
        GetVolumeInformationW(root.c_str(), label, 256, &serial, &maxComp, &flags, fs, 64);
        ULARGE_INTEGER freeBytes{}, totalBytes{}, totalFree{};
        if (GetDiskFreeSpaceExW(root.c_str(), &freeBytes, &totalBytes, &totalFree)) {
            uint64_t kbTotal = totalBytes.QuadPart / 1024;
            uint64_t kbFree = freeBytes.QuadPart / 1024;
            std::wstring lab = label;
            if (lab.empty()) lab = L"_none_";
            wchar_t buf[512];
            swprintf_s(buf, L"[%s]  %s k of %s k free", lab.c_str(),
                       FormatThousands(kbFree).c_str(), FormatThousands(kbTotal).c_str());
            volumeText_ = buf;
        }
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void FilePanel::Refresh()
{
    // preserve marks by full/arcName key
    std::vector<std::wstring> markedKeys;
    for (size_t i = 0; i < entries_.size() && i < marked_.size(); ++i)
        if (marked_[i]) markedKeys.push_back(Lower(entries_[i].full.empty() ? entries_[i].arcName : entries_[i].full));

    if (mode_ != PanelMode::Virtual) {
        for (auto& e : entries_)
            if (e.icon) DestroyIcon(e.icon);
    }
    entries_.clear();
    marked_.clear();
    comments_.clear();

    if (mode_ == PanelMode::Virtual) {
        if (branchOn_) {
            for (const auto& p : CollectRecursive(path_, true)) {
                std::wstring rel = p.substr(path_.size());
                while (!rel.empty() && (rel[0] == L'\\' || rel[0] == L'/')) rel.erase(rel.begin());
                FileEntry e;
                e.name = rel;
                e.full = p;
                e.arcName = rel;
                e.dir = GetFileAttributesW(p.c_str()) & FILE_ATTRIBUTE_DIRECTORY;
                e.ext = ExtOf(BaseNameOf(rel), e.dir);
                WIN32_FILE_ATTRIBUTE_DATA fad{};
                if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) {
                    e.size = e.dir ? 0 : (((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow);
                    e.ft = fad.ftLastWriteTime;
                    e.attrs = fad.dwFileAttributes;
                }
                e.icon = EntryIcon(BaseNameOf(rel), e.attrs);
                entries_.push_back(std::move(e));
            }
        } else if (treeOn_) {
            for (const auto& p : CollectRecursive(path_, true)) {
                if (!(GetFileAttributesW(p.c_str()) & FILE_ATTRIBUTE_DIRECTORY)) continue;
                std::wstring rel = p.substr(path_.size());
                while (!rel.empty() && (rel[0] == L'\\' || rel[0] == L'/')) rel.erase(rel.begin());
                FileEntry e;
                e.name = rel;
                e.full = p;
                e.arcName = rel;
                e.dir = true;
                WIN32_FILE_ATTRIBUTE_DATA fad{};
                if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) {
                    e.ft = fad.ftLastWriteTime;
                    e.attrs = fad.dwFileAttributes;
                }
                e.icon = EntryIcon(BaseNameOf(rel), FILE_ATTRIBUTE_DIRECTORY);
                entries_.push_back(std::move(e));
            }
        } else {
            entries_ = virtualEntries_;
        }
    } else if (mode_ == PanelMode::Archive) {
        archiveEntries_.clear();
        bool ok = false;
        if (archivePlugin_)
            ok = g_plugins.WcxList(archivePlugin_, archiveFile_, archiveEntries_);
        else
            ok = ZipList(archiveFile_, archiveEntries_);
        if (ok) {
            std::wstring prefix = archiveInner_.empty() ? L"" : archiveInner_ + L"\\";
            std::wstring prefixL = Lower(prefix);
            std::vector<std::wstring> seenDirs;
            for (const auto& z : archiveEntries_) {
                std::wstring name = z.name;
                while (!name.empty() && (name[0] == L'\\' || name[0] == L'/')) name.erase(name.begin());
                std::wstring nameL = Lower(name);
                if (!prefixL.empty() && nameL.rfind(prefixL, 0) != 0) continue;
                std::wstring rest = name.substr(prefix.size());
                if (rest.empty()) continue;
                if (z.dir) {
                    // register intermediate dirs from file entries too below
                }
                size_t slash = rest.find_first_of(L"\\/");
                if (slash != std::wstring::npos) {
                    std::wstring seg = rest.substr(0, slash);
                    std::wstring segL = Lower(seg);
                    bool exists = false;
                    for (const auto& d : seenDirs) if (d == segL) { exists = true; break; }
                    if (!exists) {
                        seenDirs.push_back(segL);
                        FileEntry e;
                        e.name = seg;
                        e.dir = true;
                        e.attrs = FILE_ATTRIBUTE_DIRECTORY;
                        e.ft = z.ft;
                        e.arcName = prefix + seg;
                        e.full = Path() + L"\\" + seg;
                        e.icon = EntryIcon(seg, FILE_ATTRIBUTE_DIRECTORY);
                        entries_.push_back(std::move(e));
                    }
                    continue;
                }
                if (z.dir) {
                    FileEntry e;
                    e.name = rest;
                    e.dir = true;
                    e.attrs = FILE_ATTRIBUTE_DIRECTORY;
                    e.ft = z.ft;
                    e.arcName = name;
                    e.full = Path() + L"\\" + rest;
                    e.icon = EntryIcon(rest, FILE_ATTRIBUTE_DIRECTORY);
                    entries_.push_back(std::move(e));
                } else {
                    FileEntry e;
                    e.name = rest;
                    e.ext = ExtOf(rest, false);
                    e.size = z.size;
                    e.ft = z.ft;
                    e.attrs = z.attrs ? z.attrs : FILE_ATTRIBUTE_ARCHIVE;
                    e.arcName = name;
                    e.full = Path() + L"\\" + rest;
                    e.icon = EntryIcon(rest, e.attrs);
                    entries_.push_back(std::move(e));
                }
            }
        }
    } else if (mode_ == PanelMode::Ftp) {
        if (ftp_) {
            std::vector<RemoteEntry> rem;
            std::wstring err;
            if (ftp_->List(ftpDir_, rem, err)) {
                for (const auto& r : rem) {
                    if (!showHidden_ && (r.attrs & FILE_ATTRIBUTE_HIDDEN)) continue;
                    FileEntry e;
                    e.name = r.name;
                    e.ext = ExtOf(r.name, r.dir);
                    e.size = r.dir ? 0 : r.size;
                    e.ft = r.ft;
                    e.attrs = r.attrs;
                    e.dir = r.dir;
                    e.arcName = RemoteJoinFtp(ftpDir_, r.name);
                    e.full = Path() + L"/" + r.name;
                    e.icon = EntryIcon(r.name, r.attrs);
                    entries_.push_back(std::move(e));
                }
            }
        }
    } else if (mode_ == PanelMode::Wfx) {
        std::vector<RemoteEntry> rem;
        if (wfxSession_.List(wfxDir_, rem)) {
            for (const auto& r : rem) {
                FileEntry e;
                e.name = r.name;
                e.ext = ExtOf(r.name, r.dir);
                e.size = r.dir ? 0 : r.size;
                e.ft = r.ft;
                e.attrs = r.attrs;
                e.dir = r.dir;
                e.arcName = RemoteJoinWfx(wfxDir_, r.name);
                e.full = Path() + L"\\" + r.name;
                e.icon = EntryIcon(r.name, r.attrs);
                entries_.push_back(std::move(e));
            }
        }
    } else {
        // Normal
        comments_ = LoadComments(path_);
        std::wstring search = path_;
        if (search.empty()) search = L"C:\\";
        if (search.back() != L'\\') search += L'\\';
        search += L"*";
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(search.c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
                    continue;
                if (!showHidden_ && (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
                    continue;
                bool isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                if (!isdir && !MaskMatches(fd.cFileName, filter_))
                    continue;
                FileEntry e;
                e.name = fd.cFileName;
                e.attrs = fd.dwFileAttributes;
                e.dir = isdir;
                e.size = isdir ? 0 : (((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow);
                e.ft = fd.ftLastWriteTime;
                e.full = JoinPath(path_, e.name);
                e.arcName = e.full;
                e.ext = ExtOf(e.name, e.dir);
                SHFILEINFOW sfi{};
                if (SHGetFileInfoW(e.full.c_str(), e.attrs, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON))
                    e.icon = sfi.hIcon;
                entries_.push_back(std::move(e));
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }

    SortEntries();
    marked_.assign(entries_.size(), 0);
    if (!markedKeys.empty()) {
        for (size_t i = 0; i < entries_.size(); ++i) {
            std::wstring key = Lower(entries_[i].full.empty() ? entries_[i].arcName : entries_[i].full);
            for (const auto& mk : markedKeys)
                if (mk == key) { marked_[i] = 1; break; }
        }
    }
    if (selected_ >= (int)entries_.size()) selected_ = -1;
    if (anchor_ >= (int)entries_.size()) anchor_ = -1;
    int visibleRows = std::max<int>(1, (rcList_.bottom - rcList_.top) / S(19));
    if (view_ == 2) {
        int cols = std::max<int>(1, ThumbCols());
        int vis = std::max<int>(1, ThumbVisibleCount());
        int maxTop = std::max<int>(0, (int)entries_.size() - vis);
        int aligned = (top_ / cols) * cols;
        if (aligned > maxTop) aligned = (maxTop / cols) * cols;
        if (aligned < 0) aligned = 0;
        top_ = aligned;
    } else if (top_ > (int)entries_.size() - visibleRows) {
        top_ = std::max<int>(0, (int)entries_.size() - visibleRows);
    }
    UpdateVolume();
    UpdateCurrentTab();
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}

void FilePanel::SortEntries()
{
    if (sortCol_ < 0) return;  // unsorted: keep enumeration order
    const bool asc = ascending_;
    auto cmp = [&](const FileEntry& a, const FileEntry& b) {
        if (a.dir != b.dir) return a.dir > b.dir;
        int r = 0;
        switch (sortCol_) {
        case 1:
            r = StrCmpLogicalW(a.ext.c_str(), b.ext.c_str());
            if (!r) r = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
            break;
        case 2:
            if (a.size < b.size) r = -1; else if (a.size > b.size) r = 1;
            if (!r) r = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
            break;
        case 3: {
            ULARGE_INTEGER ta, tb;
            ta.LowPart = a.ft.dwLowDateTime; ta.HighPart = a.ft.dwHighDateTime;
            tb.LowPart = b.ft.dwLowDateTime; tb.HighPart = b.ft.dwHighDateTime;
            if (ta.QuadPart < tb.QuadPart) r = -1; else if (ta.QuadPart > tb.QuadPart) r = 1;
            if (!r) r = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
            break;
        }
        case 4:
            r = (int)(a.attrs & 0xFF) - (int)(b.attrs & 0xFF);
            if (!r) r = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
            break;
        default:
            r = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
            break;
        }
        if (r == 0) return false;
        return asc ? (r < 0) : (r > 0);
    };
    std::stable_sort(entries_.begin(), entries_.end(), cmp);
    // re-sort loses mark positions by index; marks are parallel and move with entries via stable_sort of pairs would be needed.
    // Simpler: rebuild marks after sort is handled by callers preserving keys only in Refresh. For interactive sorts
    // we accept marks stay by position (TC keeps marks with files; acceptable cosmetic mismatch, refresh restores).
}

void FilePanel::NotifyParent(UINT msg)
{
    if (hwnd_) PostMessageW(GetParent(hwnd_), msg, (WPARAM)index_, 0);
}

void FilePanel::Navigate(const std::wstring& path)
{
    wchar_t full[MAX_PATH * 2]{};
    std::wstring in = path;
    if (in.size() == 2 && in[1] == L':') in += L'\\';
    if (!GetFullPathNameW(in.c_str(), (DWORD)std::size(full), full, nullptr))
        return;
    std::wstring norm = StripTrailingSlash(full);
    DWORD a = GetFileAttributesW(norm.c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY))
        return;
    mode_ = PanelMode::Normal;
    branchOn_ = treeOn_ = false;
    archiveFile_.clear();
    path_ = norm;
    if (history_.empty() || histPos_ < 0 || history_[histPos_] != path_) {
        if (histPos_ + 1 >= 0 && histPos_ + 1 < (int)history_.size())
            history_.erase(history_.begin() + histPos_ + 1, history_.end());
        history_.push_back(path_);
        histPos_ = (int)history_.size() - 1;
    }
    selected_ = -1;
    anchor_ = -1;
    top_ = 0;
    Refresh();
}

void FilePanel::GoUp()
{
    if (mode_ == PanelMode::Archive) {
        if (!archiveInner_.empty()) {
            size_t pos = archiveInner_.find_last_of(L'\\');
            archiveInner_ = (pos == std::wstring::npos) ? L"" : archiveInner_.substr(0, pos);
            selected_ = -1; top_ = 0;
            Refresh();
        } else {
            Navigate(ParentOfPath(archiveFile_));
        }
        return;
    }
    if (mode_ == PanelMode::Ftp) {
        ftpDir_ = ParentRemoteFtp(ftpDir_);
        selected_ = -1; top_ = 0;
        Refresh();
        return;
    }
    if (mode_ == PanelMode::Wfx) {
        wfxDir_ = ParentRemoteWfx(wfxDir_);
        selected_ = -1; top_ = 0;
        Refresh();
        return;
    }
    if (mode_ == PanelMode::Virtual) {
        ClearVirtual();
        return;
    }
    std::wstring p = ParentPathNormal(path_);
    if (p != path_) Navigate(p);
}

void FilePanel::HistoryBack()
{
    if (histPos_ > 0) {
        --histPos_;
        mode_ = PanelMode::Normal;
        path_ = history_[histPos_];
        Refresh();
    }
}

void FilePanel::HistoryForward()
{
    if (histPos_ + 1 < (int)history_.size()) {
        ++histPos_;
        mode_ = PanelMode::Normal;
        path_ = history_[histPos_];
        Refresh();
    }
}

void FilePanel::SetActive(bool active)
{
    if (active_ != active) {
        active_ = active;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void FilePanel::FocusPanel()
{
    if (hwnd_) SetFocus(hwnd_);
}

void FilePanel::SelectRow(int i, bool ensure)
{
    if (i < 0 || i >= (int)entries_.size()) return;
    selected_ = i;
    anchor_ = i;
    if (ensure) EnsureVisible();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void FilePanel::MoveCursor(int i, bool extend)
{
    if (entries_.empty()) return;
    i = std::max<int>(0, std::min<int>((int)entries_.size() - 1, i));
    if (extend) {
        if (anchor_ < 0) anchor_ = selected_ < 0 ? i : selected_;
        int lo = std::min(anchor_, i), hi = std::max(anchor_, i);
        if ((int)marked_.size() != (int)entries_.size()) marked_.assign(entries_.size(), 0);
        for (int k = lo; k <= hi; ++k) marked_[k] = 1;
    } else {
        anchor_ = i;
    }
    selected_ = i;
    EnsureVisible();
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}

void FilePanel::EnsureVisible()
{
    if (selected_ < 0) return;
    if (view_ == 2) {
        int cols = std::max<int>(1, ThumbCols());
        int visRows = std::max<int>(1, (rcList_.bottom - rcList_.top) / S(96));
        int selRow = selected_ / cols;
        int topRow = top_ / cols;
        if (selRow < topRow) top_ = selRow * cols;
        if (selRow >= topRow + visRows) top_ = (selRow - visRows + 1) * cols;
        if (top_ < 0) top_ = 0;
        return;
    }
    int visible = std::max<int>(1, (int)(rcList_.bottom - rcList_.top) / S(19));
    if (selected_ < top_) top_ = selected_;
    if (selected_ >= top_ + visible) top_ = selected_ - visible + 1;
    if (top_ < 0) top_ = 0;
}

int FilePanel::ThumbCols() const
{
    int cellW = S(124);
    int w = std::max<int>(1, width_ - 4);
    return std::max<int>(1, w / cellW);
}
int FilePanel::ThumbVisibleCount() const
{
    int rows = std::max<int>(1, (rcList_.bottom - rcList_.top) / S(96));
    return rows * ThumbCols();
}

int FilePanel::RowAt(int x, int y) const
{
    if (x < rcList_.left || x >= rcList_.right || y < rcList_.top || y >= rcList_.bottom)
        return -1;
    if (view_ == 2) {
        int cols = ThumbCols();
        int col = (x - rcList_.left) / S(124);
        int row = (y - rcList_.top) / S(96);
        int idx = top_ + row * cols + col;
        if (idx < 0 || idx >= (int)entries_.size()) return -1;
        return idx;
    }
    int row = top_ + (y - rcList_.top) / S(19);
    if (row < 0 || row >= (int)entries_.size()) return -1;
    return row;
}

std::wstring FilePanel::ExtractToTempForOpen(const FileEntry& e)
{
    wchar_t tmp[MAX_PATH * 2]{};
    GetTempPathW((DWORD)std::size(tmp), tmp);
    static int counter = 0;
    wchar_t sub[64];
    swprintf_s(sub, L"TCCloneOpen\\%lu_%d\\", (unsigned long)GetTickCount(), ++counter);
    std::wstring destDir = std::wstring(tmp) + sub;
    MakeDirs(destDir);
    if (mode_ == PanelMode::Archive) {
        if (archivePlugin_) {
            std::vector<std::wstring> wanted = { Lower(e.arcName) };
            if (!g_plugins.WcxExtract(archivePlugin_, archiveFile_, destDir, wanted, nullptr))
                return {};
            std::wstring dest = JoinPath(destDir, e.arcName);
            if (GetFileAttributesW(dest.c_str()) != INVALID_FILE_ATTRIBUTES) return dest;
            return JoinPath(destDir, e.name);
        }
        for (const auto& z : archiveEntries_) {
            if (_wcsicmp(z.name.c_str(), e.arcName.c_str()) == 0) {
                std::wstring dest = JoinPath(destDir, e.name);
                if (ZipExtractOne(archiveFile_, z, dest, {})) return dest;
                return {};
            }
        }
        return {};
    }
    if (mode_ == PanelMode::Ftp && ftp_) {
        std::wstring err;
        std::wstring dest = JoinPath(destDir, e.name);
        if (ftp_->Download(e.arcName, dest, err)) return dest;
        return {};
    }
    if (mode_ == PanelMode::Wfx) {
        RemoteEntry re;
        re.name = e.name; re.size = e.size; re.ft = e.ft; re.attrs = e.attrs; re.dir = e.dir;
        std::wstring dest = JoinPath(destDir, e.name);
        if (wfxSession_.Download(re, e.arcName, dest)) return dest;
        return {};
    }
    return {};
}

static bool OpenWithAssoc(HWND owner, const std::wstring& file, const std::wstring& workDir)
{
    // internal associations from own settings take precedence (like TC)
    std::wstring ext = Lower(ExtOf(file, false));
    auto it = g_settings.internalAssoc.find(ext);
    if (it != g_settings.internalAssoc.end() && !it->second.empty()) {
        std::wstring prog = it->second;
        std::wstring params;
        if (Lower(prog).find(L"%1") != std::wstring::npos) {
            params = prog;
            size_t p = Lower(params).find(L"%1");
            globalReplace:;
            params.replace(p, 2, L"\"" + file + L"\"");
            // prog part before params is ambiguous; most entries are "prog %1"
            size_t sp = params.find(L' ');
            std::wstring exe = sp == std::wstring::npos ? params : params.substr(0, sp);
            std::wstring args = sp == std::wstring::npos ? L"" : params.substr(sp + 1);
            HINSTANCE r = ShellExecuteW(owner, L"open", exe.c_str(), args.c_str(), workDir.c_str(), SW_SHOWNORMAL);
            return (UINT_PTR)r > 32;
        }
        std::wstring args = L"\"" + file + L"\"";
        HINSTANCE r = ShellExecuteW(owner, L"open", prog.c_str(), args.c_str(), workDir.c_str(), SW_SHOWNORMAL);
        return (UINT_PTR)r > 32;
    }
    HINSTANCE r = ShellExecuteW(owner, L"open", file.c_str(), nullptr, workDir.c_str(), SW_SHOWNORMAL);
    return (UINT_PTR)r > 32;
}

void FilePanel::OpenEntry(int i)
{
    if (i < 0 || i >= (int)entries_.size()) return;
    const FileEntry& e = entries_[i];
    if (e.dir) {
        if (mode_ == PanelMode::Archive) {
            archiveInner_ = e.arcName;
            selected_ = -1; top_ = 0;
            Refresh();
        } else if (mode_ == PanelMode::Ftp) {
            ftpDir_ = e.arcName;
            selected_ = -1; top_ = 0;
            Refresh();
        } else if (mode_ == PanelMode::Wfx) {
            wfxDir_ = e.arcName;
            selected_ = -1; top_ = 0;
            Refresh();
        } else if (mode_ == PanelMode::Virtual) {
            if (GetFileAttributesW(e.full.c_str()) != INVALID_FILE_ATTRIBUTES)
                Navigate(e.full);
        } else {
            Navigate(e.full);
        }
        return;
    }
    std::wstring path = e.full;
    if ((mode_ == PanelMode::Normal || mode_ == PanelMode::Virtual) && !e.dir) {
        if (ZipIsArchive(e.full)) {
            EnterArchiveFile(e.full, L"", nullptr);
            return;
        }
        if (WcxPlugin* plug = g_plugins.FindWcx(e.full)) {
            EnterArchiveFile(e.full, L"", plug);
            return;
        }
    }
    if (mode_ == PanelMode::Archive || mode_ == PanelMode::Ftp || mode_ == PanelMode::Wfx) {
        std::wstring tmp = ExtractToTempForOpen(e);
        if (tmp.empty()) {
            TcMsg(GetParent(hwnd_), L"Cannot open file from archive/remote location.", L"Total Commander", { L"OK" });
            return;
        }
        path = tmp;
    }
    OpenWithAssoc(GetParent(hwnd_), path, Path());
}

void FilePanel::ViewCursor()
{
    const FileEntry* e = CursorEntry();
    if (!e || e->dir) return;
    std::wstring path = e->full;
    if (mode_ == PanelMode::Archive || mode_ == PanelMode::Ftp || mode_ == PanelMode::Wfx) {
        path = ExtractToTempForOpen(*e);
        if (path.empty()) { TcMsg(GetParent(hwnd_), L"Cannot open file!", L"Total Commander", { L"OK" }); return; }
    }
    if (g_plugins.ShowLister(GetParent(hwnd_), path)) return;
    ShowViewer(GetParent(hwnd_), path);
}

void FilePanel::EditCursor()
{
    const FileEntry* e = CursorEntry();
    if (!e || e->dir) return;
    std::wstring path = e->full;
    if (mode_ == PanelMode::Archive || mode_ == PanelMode::Ftp || mode_ == PanelMode::Wfx) {
        path = ExtractToTempForOpen(*e);
        if (path.empty()) { TcMsg(GetParent(hwnd_), L"Cannot open file!", L"Total Commander", { L"OK" }); return; }
    }
    HINSTANCE r = ShellExecuteW(GetParent(hwnd_), L"edit", path.c_str(), nullptr, Path().c_str(), SW_SHOWNORMAL);
    if ((UINT_PTR)r <= 32) {
        ShowEditor(GetParent(hwnd_), path);
    }
}

void FilePanel::OpenCursor()
{
    if (selected_ >= 0) OpenEntry(selected_);
}

// ------------------------------------------------------------------ selection
bool FilePanel::HasSelection() const
{
    for (char m : marked_) if (m) return true;
    return false;
}
std::vector<FileEntry> FilePanel::SelectedEntries() const
{
    std::vector<FileEntry> out;
    if (HasSelection()) {
        for (size_t i = 0; i < entries_.size() && i < marked_.size(); ++i)
            if (marked_[i]) out.push_back(entries_[i]);
    } else if (selected_ >= 0 && selected_ < (int)entries_.size()) {
        out.push_back(entries_[selected_]);
    }
    return out;
}
std::vector<std::wstring> FilePanel::SelectedPaths() const
{
    std::vector<std::wstring> out;
    for (const auto& e : SelectedEntries()) out.push_back(e.full);
    return out;
}
std::vector<std::wstring> FilePanel::MarkedFullPaths() const
{
    std::vector<std::wstring> out;
    for (size_t i = 0; i < entries_.size() && i < marked_.size(); ++i)
        if (marked_[i]) out.push_back(entries_[i].full);
    return out;
}
void FilePanel::SelectAll()
{
    marked_.assign(entries_.size(), 1);
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}
void FilePanel::ClearSelection()
{
    marked_.assign(entries_.size(), 0);
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}
void FilePanel::InvertSelection()
{
    if ((int)marked_.size() != (int)entries_.size()) marked_.assign(entries_.size(), 0);
    for (auto& m : marked_) m = m ? 0 : 1;
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}
void FilePanel::SelectByMask(const std::wstring& mask, bool select)
{
    if ((int)marked_.size() != (int)entries_.size()) marked_.assign(entries_.size(), 0);
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].dir) continue;
        if (MaskMatches(entries_[i].name, mask)) marked_[i] = select ? 1 : 0;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}
void FilePanel::SelectSameExtension()
{
    const FileEntry* e = CursorEntry();
    if (!e) return;
    if ((int)marked_.size() != (int)entries_.size()) marked_.assign(entries_.size(), 0);
    for (size_t i = 0; i < entries_.size(); ++i)
        if (!entries_[i].dir && _wcsicmp(entries_[i].ext.c_str(), e->ext.c_str()) == 0)
            marked_[i] = 1;
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}
void FilePanel::ToggleMark(int i)
{
    if (i < 0 || i >= (int)entries_.size()) return;
    if ((int)marked_.size() != (int)entries_.size()) marked_.assign(entries_.size(), 0);
    marked_[i] = marked_[i] ? 0 : 1;
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}
void FilePanel::SaveSelectionNames()
{
    savedNames_.clear();
    for (size_t i = 0; i < entries_.size() && i < marked_.size(); ++i)
        if (marked_[i]) savedNames_.push_back(entries_[i].full);
}
void FilePanel::RestoreSelection()
{
    marked_.assign(entries_.size(), 0);
    for (size_t i = 0; i < entries_.size(); ++i) {
        for (const auto& n : savedNames_)
            if (_wcsicmp(entries_[i].full.c_str(), n.c_str()) == 0) { marked_[i] = 1; break; }
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}
void FilePanel::MarkByFullPaths(const std::vector<std::wstring>& fulls, bool clearFirst)
{
    if (clearFirst) marked_.assign(entries_.size(), 0);
    if ((int)marked_.size() != (int)entries_.size()) marked_.assign(entries_.size(), 0);
    for (size_t i = 0; i < entries_.size(); ++i)
        for (const auto& f : fulls)
            if (_wcsicmp(entries_[i].full.c_str(), f.c_str()) == 0) { marked_[i] = 1; break; }
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}

// ------------------------------------------------------------------ view setters
void FilePanel::SetFilter(const std::wstring& f)
{
    filter_ = f.empty() ? L"*.*" : f;
    Refresh();
}
void FilePanel::SetViewMode(int v)
{
    view_ = v;
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}
void FilePanel::SetSortColumn(int col)
{
    if (sortCol_ == col) ascending_ = !ascending_;
    else { sortCol_ = col; ascending_ = true; }
    // marks must travel with entries: preserve by key
    std::vector<std::wstring> keys;
    for (size_t i = 0; i < entries_.size() && i < marked_.size(); ++i)
        if (marked_[i]) keys.push_back(Lower(entries_[i].full.empty() ? entries_[i].arcName : entries_[i].full));
    SortEntries();
    marked_.assign(entries_.size(), 0);
    for (size_t i = 0; i < entries_.size(); ++i) {
        std::wstring key = Lower(entries_[i].full.empty() ? entries_[i].arcName : entries_[i].full);
        for (const auto& k : keys) if (k == key) { marked_[i] = 1; break; }
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}
void FilePanel::ToggleReverseOrder()
{
    ascending_ = !ascending_;
    if (sortCol_ < 0) sortCol_ = 0;
    SortEntries();
    InvalidateRect(hwnd_, nullptr, FALSE);
}
void FilePanel::SetShowHidden(bool v)
{
    showHidden_ = v;
    Refresh();
}

// ------------------------------------------------------------------ tabs
std::wstring FilePanel::EncodeCurrentTab() const
{
    if (mode_ == PanelMode::Archive)
        return std::wstring(archivePlugin_ ? L"zipP:" : L"zipZ:") + archiveFile_ + L"|" + archiveInner_;
    if (mode_ == PanelMode::Ftp)
        return L"ftp:" + ftpDir_;
    if (mode_ == PanelMode::Wfx)
        return L"wfx:" + (wfxPlugin_ ? wfxPlugin_->path : L"") + L"|" + wfxDir_;
    return path_;
}
bool FilePanel::DecodeTab(const std::wstring& enc)
{
    if (enc.rfind(L"zipP:", 0) == 0 || enc.rfind(L"zipZ:", 0) == 0) {
        bool plug = enc.rfind(L"zipP:", 0) == 0;
        std::wstring rest = enc.substr(5);
        size_t bar = rest.find_last_of(L'|');
        std::wstring file = bar == std::wstring::npos ? rest : rest.substr(0, bar);
        std::wstring inner = bar == std::wstring::npos ? L"" : rest.substr(bar + 1);
        WcxPlugin* pl = plug ? g_plugins.FindWcx(file) : nullptr;
        EnterArchiveFile(file, inner, pl);
        return true;
    }
    if (enc.rfind(L"ftp:", 0) == 0) {
        if (!ftp_) return false;
        ftpDir_ = enc.substr(4);
        mode_ = PanelMode::Ftp;
        selected_ = -1; top_ = 0;
        Refresh();
        return true;
    }
    if (enc.rfind(L"wfx:", 0) == 0) {
        std::wstring rest = enc.substr(4);
        size_t bar = rest.find_last_of(L'|');
        std::wstring ppath = bar == std::wstring::npos ? rest : rest.substr(0, bar);
        std::wstring dir = bar == std::wstring::npos ? L"\\" : rest.substr(bar + 1);
        for (auto& p : const_cast<std::vector<WfxPlugin>&>(g_plugins.Wfx())) {
            if (_wcsicmp(p.path.c_str(), ppath.c_str()) == 0 || BaseNameOf(p.path) == BaseNameOf(ppath)) {
                wfxPlugin_ = &p;
                wfxSession_.plugin = &p;
                wfxDir_ = dir;
                mode_ = PanelMode::Wfx;
                selected_ = -1; top_ = 0;
                Refresh();
                return true;
            }
        }
        return false;
    }
    Navigate(enc);
    return mode_ == PanelMode::Normal;
}
void FilePanel::UpdateCurrentTab()
{
    if (tabs_.empty()) {
        tabs_.push_back(EncodeCurrentTab());
        activeTab_ = 0;
        return;
    }
    if (activeTab_ < 0) activeTab_ = 0;
    if (activeTab_ >= (int)tabs_.size()) activeTab_ = (int)tabs_.size() - 1;
    tabs_[activeTab_] = EncodeCurrentTab();
}
void FilePanel::SetTabs(const std::vector<std::wstring>& tabs, int active)
{
    tabs_ = tabs;
    activeTab_ = active;
    if (tabs_.empty()) {
        tabs_.push_back(path_);
        activeTab_ = 0;
        return;
    }
    if (activeTab_ < 0 || activeTab_ >= (int)tabs_.size()) activeTab_ = 0;
    // only decode if encoded differs from current normal path (session-dependent modes need live connections)
    if (tabs_[activeTab_] != path_)
        DecodeTab(tabs_[activeTab_]);
}
void FilePanel::NewTab()
{
    tabs_.push_back(EncodeCurrentTab());
    activeTab_ = (int)tabs_.size() - 1;
    InvalidateRect(hwnd_, nullptr, FALSE);
    NotifyParent(WM_APP_PANEL_PATH);
}
void FilePanel::CloseTab()
{
    if (tabs_.size() <= 1) return;
    tabs_.erase(tabs_.begin() + activeTab_);
    activeTab_ = std::max<int>(0, std::min<int>(activeTab_, (int)tabs_.size() - 1));
    DecodeTab(tabs_[activeTab_]);
}
void FilePanel::SwitchTab(int i)
{
    if (i < 0 || i >= (int)tabs_.size()) return;
    activeTab_ = i;
    DecodeTab(tabs_[i]);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// ------------------------------------------------------------------ modes
void FilePanel::EnterArchiveFile(const std::wstring& file, const std::wstring& inner, WcxPlugin* plugin)
{
    if (mode_ == PanelMode::Normal) preRemotePath_ = path_;
    mode_ = PanelMode::Archive;
    branchOn_ = treeOn_ = false;
    archiveFile_ = file;
    archiveInner_ = inner;
    archivePlugin_ = plugin;
    selected_ = -1; anchor_ = -1; top_ = 0;
    Refresh();
}

void FilePanel::SetVirtualEntries(const std::wstring& title, const std::vector<FileEntry>& entries, const std::wstring& basePath)
{
    virtualTitle_ = title;
    virtualEntries_ = entries;
    virtualBase_ = basePath;
    branchOn_ = treeOn_ = false;
    mode_ = PanelMode::Virtual;
    selected_ = -1; anchor_ = -1; top_ = 0;
    Refresh();
}
void FilePanel::ClearVirtual()
{
    if (mode_ != PanelMode::Virtual) return;
    mode_ = PanelMode::Normal;
    branchOn_ = treeOn_ = false;
    virtualEntries_.clear();
    Refresh();
}
void FilePanel::SetBranchView(bool on)
{
    if (on) {
        branchOn_ = true; treeOn_ = false;
        mode_ = PanelMode::Virtual;
        virtualTitle_ = L"Branch View";
        virtualBase_ = path_;
        selected_ = -1; top_ = 0;
        Refresh();
    } else {
        branchOn_ = false;
        if (mode_ == PanelMode::Virtual) ClearVirtual();
    }
}
void FilePanel::SetTreeView(bool on)
{
    if (on) {
        treeOn_ = true; branchOn_ = false;
        mode_ = PanelMode::Virtual;
        virtualTitle_ = L"Tree";
        virtualBase_ = path_;
        selected_ = -1; top_ = 0;
        Refresh();
    } else {
        treeOn_ = false;
        if (mode_ == PanelMode::Virtual) ClearVirtual();
    }
}
void FilePanel::SetOnlySelected(bool on)
{
    if (on) {
        virtualEntries_ = SelectedEntries();
        virtualTitle_ = L"Only Selected Files";
        virtualBase_ = path_;
        branchOn_ = treeOn_ = false;
        mode_ = PanelMode::Virtual;
        selected_ = -1; top_ = 0;
        Refresh();
    } else ClearVirtual();
}

bool FilePanel::ConnectFtp(const std::wstring& host, int port, const std::wstring& user,
                           const std::wstring& password, bool passive, bool ssl, std::wstring& error)
{
    if (mode_ == PanelMode::Normal) preRemotePath_ = path_;
    ftp_ = std::make_unique<FtpSession>();
    if (!ftp_->Connect(host, port, user, password, passive, ssl, error)) {
        ftp_.reset();
        return false;
    }
    ftpDir_ = L"/";
    mode_ = PanelMode::Ftp;
    branchOn_ = treeOn_ = false;
    selected_ = -1; top_ = 0;
    Refresh();
    return true;
}
void FilePanel::DisconnectFtp()
{
    ftp_.reset();
    mode_ = PanelMode::Normal;
    Navigate(preRemotePath_.empty() ? L"C:\\" : preRemotePath_);
}

bool FilePanel::OpenWfx(WfxPlugin* plugin)
{
    if (!plugin) return false;
    if (mode_ == PanelMode::Normal) preRemotePath_ = path_;
    wfxPlugin_ = plugin;
    wfxSession_.plugin = plugin;
    wfxDir_ = L"\\";
    mode_ = PanelMode::Wfx;
    branchOn_ = treeOn_ = false;
    selected_ = -1; top_ = 0;
    Refresh();
    return true;
}
void FilePanel::CloseWfx()
{
    wfxPlugin_ = nullptr;
    wfxSession_.plugin = nullptr;
    mode_ = PanelMode::Normal;
    Navigate(preRemotePath_.empty() ? L"C:\\" : preRemotePath_);
}

void FilePanel::SetQuickView(bool on, const std::wstring& file)
{
    quickView_ = on;
    quickFile_ = file;
    InvalidateRect(hwnd_, nullptr, FALSE);
}
void FilePanel::UpdateQuickViewFile(const std::wstring& file)
{
    quickFile_ = file;
    if (quickView_) {
        for (auto& [k, bmp] : thumbCache_) DeleteObject(bmp);
        thumbCache_.clear();
        InvalidateRect(hwnd_, &rcList_, FALSE);
    }
}

void FilePanel::Command(const std::wstring& cmd)
{
    std::wstring lc = Lower(cmd);
    auto has = [&](const wchar_t* s) { return lc.find(s) != std::wstring::npos; };
    if (has(L"rereadsource")) { if (mode_ == PanelMode::Virtual && (branchOn_ || treeOn_)) Refresh(); else Refresh(); }
    else if (has(L"gotopreviousdir")) HistoryBack();
    else if (has(L"gotonextdir")) HistoryForward();
    else if (has(L"srcshort") || has(L"leftshort") || has(L"rightshort") || has(L"cm_short")) SetViewMode(0);
    else if (has(L"srcthumbs") || has(L"leftthumbs") || has(L"rightthumbs")) SetViewMode(2);
    else if (has(L"srccomments") || has(L"leftcomments") || has(L"rightcomments")) SetViewMode(3);
    else if (has(L"srclong") || has(L"leftlong") || has(L"rightlong") || has(L"cm_long")) SetViewMode(1);
    else if (has(L"srcbyname") || has(L"leftbyname") || has(L"rightbyname")) SetSortColumn(0);
    else if (has(L"srcbyext") || has(L"leftbyext") || has(L"rightbyext")) SetSortColumn(1);
    else if (has(L"srcbysize") || has(L"leftbysize") || has(L"rightbysize")) SetSortColumn(2);
    else if (has(L"srcbydatetime") || has(L"leftbydatetime") || has(L"rightbydatetime")) SetSortColumn(3);
    else if (has(L"srcunsorted") || has(L"leftunsorted") || has(L"rightunsorted")) { sortCol_ = -1; InvalidateRect(hwnd_, nullptr, FALSE); }
    else if (has(L"srcnegorder") || has(L"leftnegorder") || has(L"rightnegorder")) ToggleReverseOrder();
    else if (has(L"srcallfiles") || has(L"leftallfiles") || has(L"rightallfiles")) SetFilter(L"*.*");
    else if (has(L"srcexec") || has(L"leftexecs") || has(L"rightexecs")) SetFilter(L"*.exe;*.com;*.bat;*.cmd");
    else if (has(L"pathfocus")) SetFocus(hwnd_);
    else if (has(L"dirbranch")) SetBranchView(mode_ != PanelMode::Virtual || !branchOn_);
    else if (has(L"switchseparatetree") || has(L"srctree") || has(L"lefttree") || has(L"righttree")) SetTreeView(mode_ != PanelMode::Virtual || !treeOn_);
}

// ------------------------------------------------------------------ painting
void FilePanel::Paint()
{
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd_, &ps);
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HBITMAP oldBmp = (HBITMAP)SelectObject(mem, bmp);
    FillRectClr(mem, rc, tc::kFace);
    PaintHeader(mem);
    PaintTabs(mem);
    PaintColumns(mem);
    PaintList(mem);
    PaintStatus(mem);
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd_, &ps);
}

void FilePanel::PaintHeader(HDC dc)
{
    RECT h = rcHeader_;
    FillRectClr(dc, h, tc::kFace);
    FillRectClr(dc, rcCombo_, tc::kWhite);
    FrameRectClr(dc, rcCombo_, tc::kBorder);

    std::wstring comboText;
    if (mode_ == PanelMode::Archive) {
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(archiveFile_.c_str(), FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON)) {
            DrawIconEx(dc, rcCombo_.left + S(3), rcCombo_.top + S(3), sfi.hIcon, S(16), S(16), 0, nullptr, DI_NORMAL);
            DestroyIcon(sfi.hIcon);
        }
        std::wstring ext = Lower(ExtOf(archiveFile_, false));
        for (auto& c : ext) c = (wchar_t)towupper(c);
        comboText = ext;
    } else if (mode_ == PanelMode::Ftp) {
        comboText = L"ftp";
    } else if (mode_ == PanelMode::Wfx) {
        std::wstring root = wfxPlugin_ ? wfxPlugin_->defRoot : L"";
        comboText = root.size() > 3 ? root.substr(0, 3) : root;
    } else {
        std::wstring root = path_.substr(0, std::min<size_t>(3, path_.size()));
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(root.c_str(), FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                           SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES)) {
            DrawIconEx(dc, rcCombo_.left + S(3), rcCombo_.top + S(3), sfi.hIcon, S(16), S(16), 0, nullptr, DI_NORMAL);
            DestroyIcon(sfi.hIcon);
        }
        if (root.size() >= 1) {
            wchar_t drive[4]{};
            drive[0] = (wchar_t)towlower(root[0]);
            drive[1] = L':';
            comboText = drive;
        }
    }
    if (!(mode_ == PanelMode::Archive || mode_ == PanelMode::Normal)) {
        RECT tr{ rcCombo_.left + S(3), rcCombo_.top, rcCombo_.right - S(10), rcCombo_.bottom };
        DrawTextClr(dc, comboText, tr, g_fontUI, tc::kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else if (mode_ == PanelMode::Archive) {
        RECT tr{ rcCombo_.left + S(21), rcCombo_.top, rcCombo_.right - S(10), rcCombo_.bottom };
        DrawTextClr(dc, comboText, tr, g_fontUI, tc::kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else {
        RECT tr{ rcCombo_.left + S(21), rcCombo_.top, rcCombo_.right - S(10), rcCombo_.bottom };
        DrawTextClr(dc, comboText, tr, g_fontUI, tc::kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    POINT tri[4] = {
        { rcCombo_.right - S(14), rcCombo_.top + S(9) },
        { rcCombo_.right - S(6),  rcCombo_.top + S(9) },
        { rcCombo_.right - S(10), rcCombo_.top + S(14) },
        { rcCombo_.right - S(14), rcCombo_.top + S(9) }
    };
    HBRUSH oldBr = (HBRUSH)SelectObject(dc, GetStockObject(BLACK_BRUSH));
    Polygon(dc, tri, 3);
    SelectObject(dc, oldBr);

    RECT vt{ rcCombo_.right + S(8), 1, rcRoot_.left - S(4), rcHeader_.bottom };
    DrawTextClr(dc, volumeText_, vt, g_fontUI, tc::kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

    auto flatBtn = [&](const RECT& r, const std::wstring& text, bool hot) {
        FillRectClr(dc, r, hot ? tc::kHot : tc::kFace);
        if (hot) FrameRectClr(dc, r, tc::kHotBorder);
        DrawTextClr(dc, text, r, g_fontUI, tc::kText, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    };
    flatBtn(rcRoot_, L"\\", hotBtn_ == 0);
    flatBtn(rcParent_, L"..", hotBtn_ == 1);
}

static std::wstring TabDisplayText(const std::wstring& enc, const std::wstring& filter)
{
    if (enc.rfind(L"zip", 0) == 0) {
        std::wstring rest = enc.substr(5);
        size_t bar = rest.find_last_of(L'|');
        std::wstring file = bar == std::wstring::npos ? rest : rest.substr(0, bar);
        std::wstring inner = bar == std::wstring::npos ? L"" : rest.substr(bar + 1);
        std::wstring base = BaseNameOf(file);
        std::wstring s = base;
        if (!inner.empty()) s += L"\\" + inner;
        return s + L"\\*.*";
    }
    if (enc.rfind(L"ftp:", 0) == 0) return L"ftp:" + enc.substr(4);
    if (enc.rfind(L"wfx:", 0) == 0) {
        std::wstring rest = enc.substr(4);
        size_t bar = rest.find_last_of(L'|');
        return bar == std::wstring::npos ? rest : rest.substr(bar + 1);
    }
    return DisplayPathMask(enc, filter);
}

void FilePanel::PaintTabs(HDC dc)
{
    RECT row{ 0, S(26), width_, S(45) };
    FillRectClr(dc, row, tc::kFace);
    RECT top{ 0, S(26), width_, S(27) };
    FillRectClr(dc, top, tc::kBorder);

    tabRects_.clear();
    int availRight = width_ - S(41);
    int x = 1;
    std::vector<std::wstring> showTabs = tabs_.empty() ? std::vector<std::wstring>{ EncodeCurrentTab() } : tabs_;
    for (int i = 0; i < (int)showTabs.size(); ++i) {
        std::wstring txt = TabDisplayText(showTabs[i], filter_);
        SIZE ms = MeasureText(dc, txt, g_fontUI);
        int wdt = std::min<int>(S(190), std::max<int>(S(56), ms.cx + S(26)));
        if (showTabs.size() == 1) wdt = availRight - x;
        if (x + wdt > availRight && i != activeTab_) continue;
        if (x + wdt > availRight) wdt = std::max<int>(S(30), availRight - x);
        RECT tab{ x, S(27), x + wdt, S(44) };
        bool isActiveTab = (i == activeTab_);
        COLORREF bg = isActiveTab ? (active_ ? tc::kTabActive : tc::kTabInactive) : tc::kFaceLight;
        FillRectClr(dc, tab, bg);
        if (i == 0) {
            POINT tri[4] = { { tab.left + S(6), S(34) }, { tab.left + S(15), S(34) }, { tab.left + S(10), S(39) }, { tab.left + S(6), S(34) } };
            HBRUSH br = (HBRUSH)SelectObject(dc, GetStockObject(BLACK_BRUSH));
            Polygon(dc, tri, 3);
            SelectObject(dc, br);
        }
        RECT tr{ tab.left + S(19), S(27), tab.right - S(4), S(44) };
        std::wstring disp = txt;
        if (mode_ == PanelMode::Virtual && isActiveTab && !virtualTitle_.empty())
            disp = virtualTitle_ + L"  " + txt;
        DrawTextClr(dc, disp, tr, g_fontUI, tc::kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        tabRects_.push_back(tab);
        x += wdt + 1;
        if (x >= availRight) break;
    }
    if (tabRects_.empty() && !showTabs.empty()) {
        RECT tab{ 1, S(27), availRight, S(44) };
        FillRectClr(dc, tab, active_ ? tc::kTabActive : tc::kTabInactive);
        tabRects_.push_back(tab);
    }

    RECT right{ width_ - S(40), S(27), width_ - 1, S(44) };
    FillRectClr(dc, right, tc::kFace);
    RECT starR = rcTabStar_;
    DrawTextClr(dc, L"*", starR, g_fontUI, tc::kText, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    HBRUSH oldBr = (HBRUSH)SelectObject(dc, GetStockObject(BLACK_BRUSH));
    POINT t2[4] = {
        { rcTabArrow_.left + S(6), S(34) },
        { rcTabArrow_.left + S(15), S(34) },
        { rcTabArrow_.left + S(10), S(39) },
        { rcTabArrow_.left + S(6), S(34) }
    };
    Polygon(dc, t2, 3);
    SelectObject(dc, oldBr);

    RECT wl{ 0, S(44), width_, S(45) };
    FillRectClr(dc, wl, tc::kWhite);
    RECT bl{ 0, S(45), width_, S(46) };
    FillRectClr(dc, bl, tc::kBorder);
}

FilePanel::ColumnLayout FilePanel::Columns() const
{
    ColumnLayout c{};
    c.nameX = S(4);
    c.extW = S(97);
    c.sizeW = S(56);
    c.dateW = S(119);
    c.attrW = S(46);
    int total = width_ - S(4);
    if (view_ == 0 || view_ == 2) {
        c.nameW = total;
        c.extW = c.sizeW = c.dateW = c.attrW = 0;
    } else {
        c.nameW = total - c.extW - c.sizeW - c.dateW - c.attrW;
    }
    c.extX = c.nameX + c.nameW;
    c.sizeX = c.extX + c.extW;
    c.dateX = c.sizeX + c.sizeW;
    c.attrX = c.dateX + c.dateW;
    return c;
}

void FilePanel::PaintColumns(HDC dc)
{
    ColumnLayout c = Columns();
    RECT hdr{ 0, S(45), width_, S(66) };
    FillRectClr(dc, hdr, tc::kWhite);
    RECT top{ 0, S(45), width_, S(46) };
    FillRectClr(dc, top, tc::kBorder);
    RECT bot{ 0, S(65), width_, S(66) };
    FillRectClr(dc, bot, tc::kBorder);
    if (view_ == 2 || quickView_) return;

    struct Col { int x; int w; const wchar_t* name; int id; int pad; };
    std::vector<Col> cols = {
        { c.nameX, c.nameW, L"Name", 0, S(18) },
        { c.extX, c.extW, L"Ext", 1, S(10) },
        { c.sizeX, c.sizeW, L"Size", 2, S(6) },
        { c.dateX, c.dateW, L"Date", 3, S(3) },
        { c.attrX, c.attrW, L"Attr", 4, S(4) },
    };
    if (view_ == 0) cols.resize(1);

    for (size_t i = 0; i < cols.size(); ++i) {
        const Col& col = cols[i];
        if (col.w <= 0) continue;
        RECT cell{ col.x, S(46), col.x + col.w, S(65) };
        if (sortCol_ == col.id) FillRectClr(dc, cell, tc::kHeaderSort);
        if (i > 0) {
            RECT sep{ col.x, S(46), col.x + 1, S(65) };
            FillRectClr(dc, sep, tc::kBorderLight);
        }
        int tx = col.x + col.pad;
        if (sortCol_ == col.id) {
            int ax = col.x + (col.id == 0 ? S(4) : S(6));
            int cy = (S(46) + S(65)) / 2;
            POINT tri[3];
            if (ascending_) {
                tri[0] = { ax, cy + S(4) }; tri[1] = { ax + S(9), cy + S(4) }; tri[2] = { ax + S(4), cy - S(5) };
            } else {
                tri[0] = { ax, cy - S(5) }; tri[1] = { ax + S(9), cy - S(5) }; tri[2] = { ax + S(4), cy + S(4) };
            }
            HBRUSH br = (HBRUSH)SelectObject(dc, GetStockObject(BLACK_BRUSH));
            Polygon(dc, tri, 3);
            SelectObject(dc, br);
            tx = col.x + S(18);
        }
        RECT tr{ tx, S(46), col.x + col.w - S(2), S(65) };
        DrawTextClr(dc, col.name, tr, sortCol_ == col.id ? g_fontUIBold : g_fontUI, tc::kText,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
}

HBITMAP FilePanel::ThumbFor(const std::wstring& path)
{
    auto it = thumbCache_.find(path);
    if (it != thumbCache_.end()) return it->second;
    if (!IsImageExt(path)) { thumbCache_[path] = nullptr; return nullptr; }
    std::unique_ptr<Gdiplus::Image> img(Gdiplus::Image::FromFile(path.c_str()));
    if (!img || img->GetLastStatus() != Gdiplus::Ok) { thumbCache_[path] = nullptr; return nullptr; }
    const int TW = 96, TH = 64;
    Gdiplus::Bitmap bmp(TW, TH, PixelFormat32bppARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.Clear(Gdiplus::Color(255, 255, 255));
    UINT iw = img->GetWidth(), ih = img->GetHeight();
    if (!iw || !ih) { thumbCache_[path] = nullptr; return nullptr; }
    float scale = std::min((float)TW / iw, (float)TH / ih);
    int dw = std::max<int>(1, (int)(iw * scale)), dh = std::max<int>(1, (int)(ih * scale));
    int dx = (TW - dw) / 2, dy = (TH - dh) / 2;
    g.DrawImage(img.get(), dx, dy, dw, dh);
    HBITMAP hb = nullptr;
    bmp.GetHBITMAP(Gdiplus::Color(255, 255, 255), &hb);
    thumbCache_[path] = hb;
    return hb;
}

void FilePanel::PaintQuickView(HDC dc)
{
    RECT lr = rcList_;
    FillRectClr(dc, lr, tc::kWhite);
    if (quickFile_.empty()) {
        DrawTextClr(dc, L"(no file selected)", lr, g_fontUI, tc::kTextDisabled,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    if (IsImageExt(quickFile_)) {
        std::unique_ptr<Gdiplus::Image> img(Gdiplus::Image::FromFile(quickFile_.c_str()));
        if (img && img->GetLastStatus() == Gdiplus::Ok) {
            Gdiplus::Graphics g(dc);
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            int iw = (int)img->GetWidth(), ih = (int)img->GetHeight();
            int availW = lr.right - lr.left - S(8), availH = lr.bottom - lr.top - S(26);
            float scale = std::min((float)availW / std::max(1, iw), (float)availH / std::max(1, ih));
            int dw = std::max<int>(1, (int)(iw * scale)), dh = std::max<int>(1, (int)(ih * scale));
            int dx = lr.left + (availW - dw) / 2 + S(4), dy = lr.top + S(4) + (availH - dh) / 2;
            g.DrawImage(img.get(), dx, dy, dw, dh);
            RECT tr{ lr.left + S(4), lr.bottom - S(22), lr.right - S(4), lr.bottom };
            DrawTextClr(dc, BaseNameOf(quickFile_), tr, g_fontUI, tc::kText, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            return;
        }
    }
    // text preview
    HANDLE h = CreateFileW(quickFile_.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    std::vector<std::wstring> lines;
    if (h != INVALID_HANDLE_VALUE) {
        std::vector<char> buf(65536);
        DWORD got = 0;
        ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr);
        CloseHandle(h);
        buf.resize(got);
        size_t nul = 0;
        for (char c : buf) if (!c) ++nul;
        if (nul > buf.size() / 20) {
            lines.push_back(L"(binary file)");
        } else {
            UINT cp = CP_ACP;
            if (buf.size() >= 3 && (unsigned char)buf[0] == 0xEF) cp = CP_UTF8;
            int n = MultiByteToWideChar(cp, 0, buf.data(), (int)buf.size(), nullptr, 0);
            std::wstring w(n, L'\0');
            if (n) MultiByteToWideChar(cp, 0, buf.data(), (int)buf.size(), w.data(), n);
            size_t start = 0;
            while (start < w.size() && lines.size() < 200) {
                size_t nl = w.find_first_of(L"\r\n", start);
                if (nl == std::wstring::npos) { lines.push_back(w.substr(start)); break; }
                lines.push_back(w.substr(start, nl - start));
                start = nl + 1;
                if (start < w.size() && w[start - 1] == L'\r' && w[start] == L'\n') ++start;
            }
        }
    }
    int rowH = S(16);
    RECT clip = lr;
    int saved = SaveDC(dc);
    IntersectClipRect(dc, clip.left, clip.top, clip.right, clip.bottom - S(20));
    for (size_t i = 0; i < lines.size(); ++i) {
        int y = lr.top + S(2) + (int)i * rowH;
        if (y + rowH > lr.bottom - S(20)) break;
        RECT tr{ lr.left + S(4), y, lr.right - S(4), y + rowH };
        DrawTextClr(dc, lines[i], tr, g_fontUI, tc::kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    RestoreDC(dc, saved);
    RECT tr{ lr.left + S(4), lr.bottom - S(20), lr.right - S(4), lr.bottom };
    DrawTextClr(dc, BaseNameOf(quickFile_), tr, g_fontUIBold, tc::kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

void FilePanel::PaintThumbs(HDC dc)
{
    RECT lr = rcList_;
    FillRectClr(dc, lr, tc::kWhite);
    int cols = ThumbCols();
    int cellW = S(124), cellH = S(96);
    int first = top_ - (top_ % cols);
    int visible = ThumbVisibleCount();
    int last = std::min<int>((int)entries_.size(), first + visible);
    for (int idx = first; idx < last; ++idx) {
        int rel = idx - first;
        int cx = lr.left + (rel % cols) * cellW;
        int cy = lr.top + (rel / cols) * cellH;
        if (cy + cellH > lr.bottom) break;
        const FileEntry& e = entries_[idx];
        bool cursor = idx == selected_;
        bool marked = idx < (int)marked_.size() && marked_[idx];
        RECT cell{ cx, cy, cx + cellW, cy + cellH };
        if (cursor) {
            FillRectClr(dc, cell, active_ ? tc::kSelection : tc::kInactiveSel);
            FrameRectClr(dc, cell, active_ ? tc::kSelection : tc::kBorder);
        } else if (marked) {
            FillRectClr(dc, cell, tc::kMarkedBg);
        }
        COLORREF fg = cursor && active_ ? tc::kSelectionTxt : tc::kText;
        HBITMAP thumb = nullptr;
        if (mode_ == PanelMode::Normal || mode_ == PanelMode::Virtual)
            thumb = ThumbFor(e.full);
        else if (mode_ == PanelMode::Archive || mode_ == PanelMode::Ftp || mode_ == PanelMode::Wfx)
            thumb = nullptr;
        if (thumb) {
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP old = (HBITMAP)SelectObject(mem, thumb);
            BITMAP bm{};
            GetObjectW(thumb, sizeof(bm), &bm);
            int tx = cx + (cellW - S(96)) / 2, ty = cy + S(4);
            BitBlt(dc, tx, ty, S(96), S(64), mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteDC(mem);
        } else if (e.icon) {
            int sz = S(48);
            DrawIconEx(dc, cx + (cellW - sz) / 2, cy + S(12), e.icon, sz, sz, 0, nullptr, DI_NORMAL);
        }
        RECT tr{ cx + S(4), cy + S(68), cx + cellW - S(4), cy + cellH - S(2) };
        DrawTextClr(dc, e.name, tr, g_fontUI, fg, DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
    }
    // scrollbar (thin thumb on right, like list mode)
    if ((int)entries_.size() > visible) {
        int trackTop = lr.top + S(18);
        int trackBot = lr.bottom - S(18);
        int trackH = std::max<int>(1, trackBot - trackTop);
        int thumbH = std::max<int>(S(20), (int)((int64_t)trackH * visible / (int)entries_.size()));
        int maxTop = std::max<int>(0, (int)entries_.size() - visible);
        int alignedTop = first;
        int thumbTop = trackTop + (maxTop > 0 ? (trackH - thumbH) * alignedTop / maxTop : 0);
        int cx2 = lr.right - S(8);
        RECT thumb{ cx2 - S(1), thumbTop, cx2 + S(1), thumbTop + thumbH };
        FillRectClr(dc, thumb, tc::kBorder);
    }
}

void FilePanel::PaintList(HDC dc)
{
    if (quickView_) { PaintQuickView(dc); return; }
    if (view_ == 2) { PaintThumbs(dc); return; }
    RECT lr = rcList_;
    FillRectClr(dc, lr, tc::kWhite);
    int rowH = S(19);
    ColumnLayout c = Columns();

    int visible = std::max<int>(1, (int)(lr.bottom - lr.top) / rowH);
    int last = std::min((int)entries_.size(), top_ + visible + 1);

    for (int i = top_; i < last; ++i) {
        const FileEntry& e = entries_[i];
        int y = lr.top + (i - top_) * rowH;
        if (y + rowH > lr.bottom) break;
        bool cursor = (i == selected_);
        bool marked = i < (int)marked_.size() && marked_[i];
        COLORREF fg = tc::kText;
        if (cursor) {
            RECT sr{ lr.left, y, lr.right, y + rowH };
            FillRectClr(dc, sr, active_ ? tc::kSelection : tc::kInactiveSel);
            fg = active_ ? tc::kSelectionTxt : tc::kText;
        } else if (marked) {
            RECT sr{ lr.left, y, lr.right, y + rowH };
            FillRectClr(dc, sr, tc::kMarkedBg);
        }
        if (e.icon)
            DrawIconEx(dc, c.nameX + S(4), y + S(1), e.icon, S(16), S(16), 0, nullptr, DI_NORMAL);

        auto cell = [&](int x, int w, const std::wstring& text, COLORREF col, bool bold = false) {
            if (w <= 0) return;
            RECT r{ x, y, x + w, y + rowH };
            int saved = SaveDC(dc);
            IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
            DrawTextClr(dc, text, r, bold ? g_fontUIBold : g_fontUI, col,
                        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            RestoreDC(dc, saved);
        };
        cell(c.nameX + S(29), c.nameW - S(30), e.name, fg);
        if (view_ != 0) {
            cell(c.extX + S(10), c.extW - S(12), e.ext, fg);
            RECT sr{ c.sizeX, y, c.sizeX + c.sizeW - S(16), y + rowH };
            DrawTextClr(dc, e.dir ? L"<DIR>" : FormatThousands(e.size), sr, g_fontUI, fg,
                        DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SYSTEMTIME st{};
            FILETIME local{};
            FileTimeToLocalFileTime(&e.ft, &local);
            FileTimeToSystemTime(&local, &st);
            wchar_t d[32], t[32];
            swprintf_s(d, L"%02d.%02d.%04d", st.wDay, st.wMonth, st.wYear);
            swprintf_s(t, L"%02d:%02d", st.wHour, st.wMinute);
            RECT dr{ c.dateX + S(3), y, c.dateX + S(75), y + rowH };
            DrawTextClr(dc, d, dr, g_fontUI, fg, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            RECT tr{ c.dateX + c.dateW - S(60), y, c.dateX + c.dateW - S(8), y + rowH };
            DrawTextClr(dc, t, tr, g_fontUI, fg, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            cell(c.attrX + S(3), c.attrW - S(4), AttrString(e.attrs), fg);
            if (view_ == 3) {
                auto it = comments_.find(Lower(e.name));
                if (it != comments_.end())
                    cell(c.extX + S(10), c.nameW, it->second, tc::kTextDisabled);
            }
        }
    }

    if ((int)entries_.size() > visible) {
        RECT track{ lr.right - S(16), lr.top, lr.right, lr.bottom };
        FillRectClr(dc, track, tc::kFace);
        int trackTop = lr.top + S(18);
        int trackBot = lr.bottom - S(18);
        int trackH = std::max<int>(1, trackBot - trackTop);
        int thumbH = std::max<int>(S(20), (int)((int64_t)trackH * visible / (int)entries_.size()));
        int maxTop = std::max<int>(0, (int)entries_.size() - visible);
        int thumbTop = trackTop + (maxTop > 0 ? (trackH - thumbH) * top_ / maxTop : 0);
        int cx = lr.right - S(8);
        RECT thumb{ cx - S(1), thumbTop, cx + S(1), thumbTop + thumbH };
        FillRectClr(dc, thumb, tc::kBorder);
    }
}

void FilePanel::PaintStatus(HDC dc)
{
    RECT sr{ 0, rcStatus_.top, width_, height_ - 2 };
    FillRectClr(dc, sr, tc::kFace);
    RECT top{ 0, rcStatus_.top, width_, rcStatus_.top + 1 };
    FillRectClr(dc, top, tc::kBorderLight);
    RECT bot{ 0, height_ - 2, width_, height_ - 1 };
    FillRectClr(dc, bot, tc::kBorder);

    uint64_t totalBytes = 0, selBytes = 0;
    int totalFiles = 0, totalDirs = 0, selFiles = 0, selDirs = 0;
    bool anyMarked = HasSelection();
    for (int i = 0; i < (int)entries_.size(); ++i) {
        const auto& e = entries_[i];
        if (e.dir) ++totalDirs; else { ++totalFiles; totalBytes += e.size; }
        bool counted = anyMarked ? (i < (int)marked_.size() && marked_[i]) : (i == selected_);
        if (counted) {
            if (e.dir) ++selDirs; else { ++selFiles; selBytes += e.size; }
        }
    }
    wchar_t buf[512];
    swprintf_s(buf, L"%s k / %s k in %d / %d file(s), %d / %d dir(s)",
               FormatThousands(selBytes / 1024).c_str(), FormatThousands(totalBytes / 1024).c_str(),
               selFiles, totalFiles, selDirs, totalDirs);
    RECT tr{ 6, rcStatus_.top + 1, width_ - 4, height_ - 2 };
    DrawTextClr(dc, buf, tr, g_fontUI, tc::kText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

int FilePanel::ColumnAt(int x) const
{
    ColumnLayout c = Columns();
    if (view_ == 0) return 0;
    if (x >= c.nameX && x < c.extX) return 0;
    if (x >= c.extX && x < c.sizeX) return 1;
    if (x >= c.sizeX && x < c.dateX) return 2;
    if (x >= c.dateX && x < c.attrX) return 3;
    if (x >= c.attrX) return 4;
    return -1;
}

void FilePanel::ShowDriveMenu()
{
    HMENU m = CreatePopupMenu();
    if (mode_ == PanelMode::Archive || mode_ == PanelMode::Ftp || mode_ == PanelMode::Wfx) {
        AppendMenuW(m, MF_STRING, 6100, L"Disconnect / Exit");
        AppendMenuW(m, MF_SEPARATOR, 0, L"");
    }
    DWORD drives = GetLogicalDrives();
    int id = 6000;
    for (int i = 0; i < 26; ++i) {
        if (!(drives & (1u << i))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        wchar_t label[256]{};
        GetVolumeInformationW(root, label, 256, nullptr, nullptr, nullptr, nullptr, 0);
        std::wstring text = root;
        if (label[0]) { text += L"  "; text += label; }
        AppendMenuW(m, MF_STRING, id + i, text.c_str());
    }
    if (!g_plugins.Wfx().empty()) {
        AppendMenuW(m, MF_SEPARATOR, 0, L"");
        int wi = 0;
        for (const auto& wp : g_plugins.Wfx()) {
            std::wstring label = wp.defRoot.empty() ? BaseNameOf(wp.path) : wp.defRoot;
            AppendMenuW(m, MF_STRING, 6200 + wi, label.c_str());
            ++wi;
        }
    }
    RECT wr = rcCombo_;
    POINT pt{ wr.left, wr.bottom };
    ClientToScreen(hwnd_, &pt);
    SetForegroundWindow(hwnd_);
    int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(m);
    if (cmd == 6100) {
        if (mode_ == PanelMode::Ftp) DisconnectFtp();
        else if (mode_ == PanelMode::Wfx) CloseWfx();
        else Navigate(ParentOfPath(archiveFile_));
        SetFocus(hwnd_);
        return;
    }
    if (cmd >= 6200 && cmd < 6200 + (int)g_plugins.Wfx().size()) {
        OpenWfx(const_cast<WfxPlugin*>(&g_plugins.Wfx()[cmd - 6200]));
        SetFocus(hwnd_);
        return;
    }
    if (cmd >= 6000) {
        wchar_t root[4] = { (wchar_t)(L'A' + (cmd - 6000)), L':', L'\\', 0 };
        Navigate(root);
        SetFocus(hwnd_);
    }
}

void FilePanel::ShowTabMenu()
{
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < (int)tabs_.size(); ++i)
        AppendMenuW(m, MF_STRING | (i == activeTab_ ? MF_CHECKED : 0), 7000 + i, TabDisplayText(tabs_[i], filter_).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, L"");
    AppendMenuW(m, MF_STRING, 9100, L"New Folder Tab\tCtrl+T");
    if (tabs_.size() > 1) AppendMenuW(m, MF_STRING, 9101, L"Close Tab");
    AppendMenuW(m, MF_SEPARATOR, 0, L"");
    for (int i = 0; i < (int)history_.size(); ++i)
        AppendMenuW(m, MF_STRING | (i == histPos_ ? MF_CHECKED : 0), 8000 + i, history_[i].c_str());
    RECT wr = rcTabArrow_;
    POINT pt{ wr.left, wr.bottom };
    ClientToScreen(hwnd_, &pt);
    SetForegroundWindow(hwnd_);
    int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(m);
    if (cmd >= 7000 && cmd < 7000 + (int)tabs_.size()) SwitchTab(cmd - 7000);
    else if (cmd == 9100) NewTab();
    else if (cmd == 9101) CloseTab();
    else if (cmd >= 8000 && cmd < 8000 + (int)history_.size()) {
        histPos_ = cmd - 8000;
        mode_ = PanelMode::Normal;
        path_ = history_[histPos_];
        Refresh();
    }
    SetFocus(hwnd_);
}

// ------------------------------------------------------------------ inline rename
void FilePanel::StartInlineRename()
{
    if (renameEdit_ || selected_ < 0 || selected_ >= (int)entries_.size()) return;
    if (mode_ == PanelMode::Archive || mode_ == PanelMode::Ftp || mode_ == PanelMode::Wfx) {
        TcMsg(GetParent(hwnd_), L"Rename is not supported in this location.", L"Total Commander", { L"OK" });
        return;
    }
    const FileEntry& e = entries_[selected_];
    ColumnLayout c = Columns();
    int rowH = view_ == 2 ? S(96) : S(19);
    int y;
    int x = c.nameX + S(29);
    int w = std::max<int>(S(60), c.nameW - S(30));
    if (view_ == 2) {
        int cols = ThumbCols();
        int cx = rcList_.left + (selected_ % cols) * S(124);
        int cy = rcList_.top + ((selected_ - top_) / cols) * S(96);
        x = cx + S(4); y = cy + S(68); w = S(124) - S(8);
    } else {
        y = rcList_.top + (selected_ - top_) * rowH;
    }
    renameCancelled_ = false;
    renameIndex_ = selected_;
    renameEdit_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", e.name.c_str(),
                                  WS_CHILD | WS_VISIBLE | ES_LEFT | ES_AUTOHSCROLL,
                                  x, y, w, rowH, hwnd_, nullptr, g_hInst, nullptr);
    if (!renameEdit_) return;
    SendMessageW(renameEdit_, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
    SetWindowSubclass(renameEdit_, RenameSubProc, 1, (DWORD_PTR)this);
    SetFocus(renameEdit_);
    SendMessageW(renameEdit_, EM_SETSEL, 0, -1);
}

LRESULT CALLBACK FilePanel::RenameSubProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref)
{
    auto* self = reinterpret_cast<FilePanel*>(ref);
    switch (msg) {
    case WM_KEYDOWN: {
        if (wp == VK_RETURN) {
            wchar_t buf[1024]{};
            GetWindowTextW(hwnd, buf, 1024);
            std::wstring newName = buf;
            int idx = self->renameIndex_;
            HWND edit = hwnd;
            self->renameEdit_ = nullptr;
            DestroyWindow(edit);
            if (idx >= 0 && idx < (int)self->entries_.size() && !newName.empty()) {
                const FileEntry& e = self->entries_[idx];
                if (_wcsicmp(e.name.c_str(), newName.c_str()) != 0) {
                    std::wstring dir = ParentOfPath(e.full);
                    std::wstring dest = JoinPath(dir, newName);
                    if (RenameToPath(GetParent(self->hwnd_), e.full, dest)) {
                        self->Refresh();
                        for (int i = 0; i < (int)self->entries_.size(); ++i)
                            if (_wcsicmp(self->entries_[i].full.c_str(), dest.c_str()) == 0) { self->SelectRow(i, true); break; }
                    }
                }
            }
            SetFocus(self->hwnd_);
            return 0;
        }
        if (wp == VK_ESCAPE) {
            self->renameCancelled_ = true;
            self->renameEdit_ = nullptr;
            DestroyWindow(hwnd);
            SetFocus(self->hwnd_);
            return 0;
        }
        break;
    }
    case WM_KILLFOCUS: {
        if (!self->renameCancelled_ && self->renameEdit_ == hwnd) {
            // commit like Enter (but avoid recursion: post WM_KEYDOWN enter)
            PostMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
        }
        break;
    }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

// ------------------------------------------------------------------ window proc
LRESULT CALLBACK FilePanel::Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    FilePanel* self = reinterpret_cast<FilePanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<FilePanel*>(cs->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
    }
    if (self) return self->Handle(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT FilePanel::Handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT:
        Paint();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFOCUS:
        NotifyParent(WM_APP_PANEL_ACTIVATE);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_TIMER:
        if (wp == WM_TIMER_QUICKSEARCH) {
            quickSearch_.clear();
            KillTimer(hwnd, WM_TIMER_QUICKSEARCH);
        }
        return 0;
    case WM_DESTROY:
        if (renameEdit_) { DestroyWindow(renameEdit_); renameEdit_ = nullptr; }
        for (auto& [k, bmp] : thumbCache_) if (bmp) DeleteObject(bmp);
        thumbCache_.clear();
        return 0;
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wp;
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        auto* payload = new DropPayload();
        payload->panelIndex = index_;
        for (UINT i = 0; i < count; ++i) {
            wchar_t buf[MAX_PATH * 2]{};
            DragQueryFileW(drop, i, buf, (DWORD)std::size(buf));
            payload->paths.push_back(buf);
        }
        DragFinish(drop);
        PostMessageW(GetParent(hwnd), WM_APP + 21, 0, (LPARAM)payload);
        return 0;
    }
    case WM_RBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int row = RowAt(pt.x, pt.y);
        if (row >= 0) {
            bool marked = row < (int)marked_.size() && marked_[row];
            if (!marked && row != selected_) SelectRow(row, false);
            else selected_ = row;
        }
        POINT scr = pt;
        ClientToScreen(hwnd, &scr);
        WPARAM wpar = (WPARAM)((row & 0xFFFF) | ((UINT)index_ << 16));
        LPARAM lpar = (LPARAM)MAKELPARAM((short)scr.x, (short)scr.y);
        PostMessageW(GetParent(hwnd), WM_APP + 20, wpar, lpar);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        SetFocus(hwnd);
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (PtInRect(&rcCombo_, pt)) { ShowDriveMenu(); return 0; }
        if (PtInRect(&rcRoot_, pt)) {
            if (mode_ == PanelMode::Normal) Navigate(path_.substr(0, std::min<size_t>(3, path_.size())));
            else if (mode_ == PanelMode::Archive) Navigate(ParentPathNormal(ParentOfPath(archiveFile_)));
            else if (mode_ == PanelMode::Ftp) { ftpDir_ = L"/"; Refresh(); }
            else if (mode_ == PanelMode::Wfx) { wfxDir_ = L"\\"; Refresh(); }
            return 0;
        }
        if (PtInRect(&rcParent_, pt)) { GoUp(); return 0; }
        // folder tabs
        for (int i = 0; i < (int)tabRects_.size() && i < (int)tabs_.size(); ++i) {
            if (PtInRect(&tabRects_[i], pt)) { SwitchTab(i); return 0; }
        }
        if (PtInRect(&rcTabStar_, pt) || PtInRect(&rcTabArrow_, pt)) { ShowTabMenu(); return 0; }
        if (PtInRect(&rcCols_, pt) && view_ != 2 && !quickView_) {
            int col = ColumnAt(pt.x);
            if (col >= 0) SetSortColumn(col);
            return 0;
        }
        int visible = view_ == 2 ? ThumbVisibleCount() : std::max<int>(1, (int)(rcList_.bottom - rcList_.top) / S(19));
        if ((int)entries_.size() > visible && pt.x >= rcList_.right - S(16) &&
            pt.y >= rcList_.top && pt.y < rcList_.bottom) {
            int trackTop = rcList_.top + S(18);
            int trackBot = rcList_.bottom - S(18);
            int trackH = std::max<int>(1, trackBot - trackTop);
            int thumbH = std::max<int>(S(20), (int)((int64_t)trackH * visible / (int)entries_.size()));
            int maxTop = std::max<int>(0, (int)entries_.size() - visible);
            int thumbTop = trackTop + (maxTop > 0 ? (trackH - thumbH) * top_ / maxTop : 0);
            if (pt.y >= thumbTop && pt.y < thumbTop + thumbH) {
                scrollDrag_ = true;
                scrollDragOffset_ = pt.y - thumbTop;
                SetCapture(hwnd);
            } else {
                top_ += (pt.y < thumbTop ? -visible : visible);
                if (view_ == 2) top_ = (top_ / ThumbCols()) * ThumbCols();
                if (top_ < 0) top_ = 0;
                if (top_ > maxTop) top_ = maxTop;
                InvalidateRect(hwnd, &rcList_, FALSE);
            }
            return 0;
        }
        int row = RowAt(pt.x, pt.y);
        if (row >= 0) {
            bool shift = (GetKeyState(VK_SHIFT) & 0x80) != 0;
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x80) != 0;
            if (shift) MoveCursor(row, true);
            else if (ctrl) {
                ToggleMark(row);
                selected_ = row;
                anchor_ = row;
                InvalidateRect(hwnd, nullptr, FALSE);
            } else SelectRow(row, false);
            return 0;
        }
        break;
    }
    case WM_MOUSEMOVE: {
        if (scrollDrag_ && GetCapture() == hwnd) {
            int visible = view_ == 2 ? ThumbVisibleCount() : std::max<int>(1, (int)(rcList_.bottom - rcList_.top) / S(19));
            int trackTop = rcList_.top + S(18);
            int trackBot = rcList_.bottom - S(18);
            int trackH = std::max<int>(1, trackBot - trackTop);
            int thumbH = std::max<int>(S(20), (int)((int64_t)trackH * visible / (int)entries_.size()));
            int maxTop = std::max<int>(0, (int)entries_.size() - visible);
            int y = GET_Y_LPARAM(lp) - scrollDragOffset_;
            int span = std::max<int>(1, trackH - thumbH);
            top_ = (y - trackTop) * maxTop / span;
            if (view_ == 2) top_ = (top_ / ThumbCols()) * ThumbCols();
            if (top_ < 0) top_ = 0;
            if (top_ > maxTop) top_ = maxTop;
            InvalidateRect(hwnd, &rcList_, FALSE);
            return 0;
        }
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int hb = -1;
        if (PtInRect(&rcRoot_, pt)) hb = 0;
        else if (PtInRect(&rcParent_, pt)) hb = 1;
        if (hb != hotBtn_) {
            hotBtn_ = hb;
            InvalidateRect(hwnd, &rcHeader_, FALSE);
        }
        break;
    }
    case WM_LBUTTONUP:
        if (scrollDrag_) {
            scrollDrag_ = false;
            ReleaseCapture();
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        scrollDrag_ = false;
        return 0;
    case WM_LBUTTONDBLCLK: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int row = RowAt(pt.x, pt.y);
        if (row >= 0) {
            selected_ = row;
            OpenEntry(row);
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wp);
        int visible = view_ == 2 ? ThumbVisibleCount() : std::max<int>(1, (int)(rcList_.bottom - rcList_.top) / S(19));
        int step = view_ == 2 ? ThumbCols() * 3 : 3;
        int maxTop = std::max<int>(0, (int)entries_.size() - visible);
        top_ -= (delta / WHEEL_DELTA) * step;
        if (view_ == 2) top_ = (top_ / ThumbCols()) * ThumbCols();
        if (top_ < 0) top_ = 0;
        if (top_ > maxTop) top_ = maxTop;
        InvalidateRect(hwnd, &rcList_, FALSE);
        return 0;
    }
    case WM_CHAR: {
        wchar_t ch = (wchar_t)wp;
        if (renameEdit_) break;
        if (ch < 32 || ch == 127 || ch == VK_SPACE) break;
        if (GetKeyState(VK_CONTROL) & 0x80) break;
        if (GetKeyState(VK_MENU) & 0x80) break;
        quickSearch_ += ch;
        std::wstring needle = Lower(quickSearch_);
        int start = selected_ < 0 ? 0 : selected_ + 1;
        int found = -1;
        for (int pass = 0; pass < 2 && found < 0; ++pass) {
            for (int i = start; i < (int)entries_.size(); ++i) {
                std::wstring nm = Lower(entries_[i].name);
                if (nm.size() >= needle.size() && nm.compare(0, needle.size(), needle) == 0) { found = i; break; }
            }
            start = 0;
        }
        if (found >= 0) SelectRow(found, true);
        SetTimer(hwnd, WM_TIMER_QUICKSEARCH, 800, nullptr);
        return 0;
    }
    case WM_KEYDOWN: {
        if (renameEdit_) return 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x80) != 0;
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x80) != 0;
        int visible = view_ == 2 ? ThumbVisibleCount() : std::max<int>(1, (int)(rcList_.bottom - rcList_.top) / S(19));
        int stepY = view_ == 2 ? ThumbCols() : 1;
        int base = selected_ < 0 ? 0 : selected_;
        switch (wp) {
        case VK_UP:
            if (!entries_.empty()) MoveCursor(base - stepY, shift);
            return 0;
        case VK_DOWN:
            if (!entries_.empty()) MoveCursor(base + stepY, shift);
            return 0;
        case VK_LEFT:
            if (view_ == 2 && !entries_.empty()) MoveCursor(base - 1, shift);
            return 0;
        case VK_RIGHT:
            if (view_ == 2 && !entries_.empty()) MoveCursor(base + 1, shift);
            return 0;
        case VK_HOME:
            if (!entries_.empty()) MoveCursor(0, shift);
            return 0;
        case VK_END:
            if (!entries_.empty()) MoveCursor((int)entries_.size() - 1, shift);
            return 0;
        case VK_PRIOR:
            if (!entries_.empty()) MoveCursor(base - visible, shift);
            return 0;
        case VK_NEXT:
            if (!entries_.empty()) MoveCursor(base + visible, shift);
            return 0;
        case VK_RETURN:
            if (selected_ >= 0) OpenEntry(selected_);
            return 0;
        case VK_BACK:
            GoUp();
            return 0;
        case VK_TAB:
            PostMessageW(GetParent(hwnd), WM_APP + 12, (WPARAM)index_, 0);
            return 0;
        case VK_SPACE:
            if (selected_ >= 0) {
                ToggleMark(selected_);
                MoveCursor(std::min<int>((int)entries_.size() - 1, selected_ + stepY), false);
            }
            return 0;
        case VK_INSERT:
            if (selected_ >= 0) {
                ToggleMark(selected_);
                MoveCursor(std::min<int>((int)entries_.size() - 1, selected_ + 1), false);
            }
            return 0;
        case VK_ADD: {
            if (GetKeyState(VK_MENU) & 0x80) { SelectSameExtension(); return 0; }
            std::wstring mask = L"*.*";
            if (TcInputMask(GetParent(hwnd), L"Select Group", mask)) SelectByMask(mask, true);
            return 0;
        }
        case VK_SUBTRACT: {
            std::wstring mask = L"*.*";
            if (TcInputMask(GetParent(hwnd), L"Unselect Group", mask)) SelectByMask(mask, false);
            return 0;
        }
        case VK_MULTIPLY:
            InvertSelection();
            return 0;
        case VK_DIVIDE:
            RestoreSelection();
            return 0;
        case VK_F2:
            StartInlineRename();
            return 0;
        case VK_DELETE:
            PostMessageW(GetParent(hwnd), WM_APP + 30, VK_DELETE, 0);
            return 0;
        case 'A':
            if (ctrl) { SelectAll(); return 0; }
            break;
        }
        break;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
