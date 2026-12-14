#include "framework.h"
#include "theme.h"
#include "util.h"
#include "bars.h"
#include "panel.h"
#include "settings.h"
#include "dialogs.h"
#include "fileops.h"
#include "ftp.h"
#include "plugins.h"
#include "zip.h"
#include <commctrl.h>
#include <gdiplus.h>
#include <lm.h>
#include <winnetwk.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace MenuFlags {
enum { None = 0, SEP = 1, RIGHTJUSTIFY = 2, CHECKED = 4, DISABLED = 8, RADIOCHECK = 16 };
}

struct MenuDef {
    int parent;
    int id;
    unsigned flags;
    const wchar_t* text;
};

static const MenuDef kMenu[] = {
#include "menu_data.inc"
};
static constexpr int kMenuCount = (int)(sizeof(kMenu) / sizeof(kMenu[0]));

struct MenuIconRow { int id; int icon; };
static const MenuIconRow kMenuIcons[] = {
#include "menu_icons.inc"
};
static constexpr int kMenuIconCount = (int)(sizeof(kMenuIcons) / sizeof(kMenuIcons[0]));

static HWND g_main = nullptr;
static ButtonBar g_bar, g_vbar;
static FilePanel g_panels[2];
static HWND g_keybar = nullptr;
static HWND g_cmdline = nullptr;
static HWND g_splitter = nullptr;
static HWND g_cmdEdit = nullptr;
static int g_leftW = 528;
static int g_active = 0;
static bool g_cmdFocused = false;
static bool g_draggingSplit = false;
static bool g_verticalPanels = false;
static bool g_quickViewOn = false;
static bool g_onlySelected[2] = { false, false };
static std::wstring g_lastFilter = L"*.*";

static FilePanel& ActivePanel() { return g_panels[g_active]; }
static FilePanel& OtherPanel() { return g_panels[1 - g_active]; }

static std::wstring PlainMenuText(const wchar_t* text)
{
    std::wstring s;
    for (const wchar_t* p = text; *p && *p != L'\t'; ++p) {
        if (*p == L'&') continue;
        s.push_back(*p);
    }
    return s;
}
static std::wstring BaseNameOf(const std::wstring& p)
{
    std::wstring s = p;
    while (s.size() > 1 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    size_t pos = s.find_last_of(L"\\/");
    return pos == std::wstring::npos ? s : s.substr(pos + 1);
}
static std::wstring ParentOfPathMain(const std::wstring& p)
{
    std::wstring s = p;
    while (s.size() > 1 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    size_t pos = s.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L".";
    if (pos < 2 && s.size() >= 3) return s.substr(0, 3);
    return s.substr(0, pos);
}
static bool IsDirLocal(const std::wstring& p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static int MenuIconFor(const MenuDef& d)
{
    for (int i = 0; i < kMenuIconCount; ++i)
        if (kMenuIcons[i].id == d.id)
            return kMenuIcons[i].icon;
    std::wstring s = PlainMenuText(d.text);
    if (s.rfind(L"Pack...", 0) == 0) return 30;
    if (s.rfind(L"Unpack Specific Files...", 0) == 0) return 31;
    if (s.rfind(L"Multi-Rename Tool...", 0) == 0) return 46;
    if (s.rfind(L"Search...", 0) == 0) return 47;
    if (s.rfind(L"Synchronize Dirs...", 0) == 0) return 48;
    if (s.rfind(L"Compare By Content...", 0) == 0) return 49;
    return -1;
}

static HMENU BuildMenu()
{
    HMENU main = CreateMenu();
    std::vector<HMENU> subs(kMenuCount, nullptr);
    for (int i = 0; i < kMenuCount; ++i) {
        const MenuDef& d = kMenu[i];
        HMENU target = (d.parent < 0) ? main : subs[d.parent];
        if (!target) continue;
        bool hasChild = (i + 1 < kMenuCount && kMenu[i + 1].parent == i);
        MENUITEMINFOW mii{};
        mii.cbSize = sizeof(mii);
        mii.fMask = MIIM_FTYPE | MIIM_ID | MIIM_DATA;
        mii.wID = d.id;
        mii.dwItemData = (ULONG_PTR)&d;
        if (d.flags & MenuFlags::SEP) {
            mii.fType = MFT_SEPARATOR;
        } else if (d.parent < 0) {
            mii.fType = MFT_STRING;
        } else {
            mii.fType = MFT_OWNERDRAW;
        }
        if (hasChild) {
            HMENU sub = CreatePopupMenu();
            subs[i] = sub;
            mii.fMask |= MIIM_SUBMENU;
            mii.hSubMenu = sub;
        }
        if (d.flags & MenuFlags::RIGHTJUSTIFY) mii.fType |= MFT_RIGHTJUSTIFY;
        if (d.flags & MenuFlags::CHECKED) { mii.fMask |= MIIM_STATE; mii.fState |= MFS_CHECKED; }
        if (d.flags & MenuFlags::DISABLED) { mii.fMask |= MIIM_STATE; mii.fState |= MFS_DISABLED; }
        if (d.flags & MenuFlags::RADIOCHECK) mii.fType |= MFT_RADIOCHECK;
        InsertMenuItemW(target, GetMenuItemCount(target), TRUE, &mii);
    }
    return main;
}

static void UpdateCmdPath()
{
    if (!g_cmdline) return;
    std::wstring p = ActivePanel().Path();
    if (p.size() >= 2 && p[1] == L':') p[0] = (wchar_t)towlower(p[0]);
    if (!p.empty() && p.back() != L'\\' && p.back() != L'/') p += L'\\';
    p += L'>';
    SetWindowTextW(g_cmdline, p.c_str());
    InvalidateRect(g_cmdline, nullptr, FALSE);
}

static std::wstring ViewCmdFor(int view)
{
    switch (view) {
    case 0: return L"cm_SrcShort";
    case 2: return L"cm_SrcThumbs";
    case 3: return L"cm_SrcComments";
    default: return L"cm_SrcLong";
    }
}

static void RefreshQuickView()
{
    auto& other = OtherPanel();
    if (!g_quickViewOn) { other.SetQuickView(false, L""); return; }
    const FileEntry* e = ActivePanel().CursorEntry();
    std::wstring file;
    if (e && !e->dir && ActivePanel().Mode() == PanelMode::Normal) file = e->full;
    other.SetQuickView(true, file);
}

static void SetActivePanel(int idx)
{
    if (idx < 0 || idx > 1) return;
    g_active = idx;
    for (int i = 0; i < 2; ++i) g_panels[i].SetActive(i == idx);
    g_bar.SetActiveCommand(ViewCmdFor(g_panels[idx].ViewMode()));
    UpdateCmdPath();
    RefreshQuickView();
}

static void LayoutMain(HWND hwnd)
{
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int cw = rc.right, ch = rc.bottom;
    if (cw < 400) cw = 400;
    if (ch < 300) ch = 300;

    g_bar.Layout(0, 1, cw, S(32));

    int top = S(34);
    int bottom = ch - S(53);
    int mainH = bottom - top;
    if (mainH < 100) mainH = 100;

    if (!g_verticalPanels) {
        g_vbar.SetOrientation(true);
        int maxLeft = cw - S(35) - S(200);
        if (g_leftW < S(180)) g_leftW = S(180);
        if (g_leftW > maxLeft) g_leftW = maxLeft;
        g_panels[0].Layout(0, top, g_leftW, mainH);
        if (g_splitter) MoveWindow(g_splitter, g_leftW, top, S(3), mainH, TRUE);
        g_vbar.Layout(g_leftW + S(3), top, S(32), mainH);
        g_panels[1].Layout(g_leftW + S(35), top, cw - g_leftW - S(35), mainH);
    } else {
        g_vbar.SetOrientation(false);
        int half = (mainH - S(32)) / 2;
        if (half < S(100)) half = std::max<int>(S(100), mainH - S(32) - S(100));
        g_panels[0].Layout(0, top, cw, half);
        g_vbar.Layout(0, top + half, cw, S(32));
        if (g_splitter) MoveWindow(g_splitter, 0, 0, 0, 0, TRUE);
        g_panels[1].Layout(0, top + half + S(32), cw, mainH - half - S(32));
    }

    if (g_cmdline) MoveWindow(g_cmdline, 0, bottom, cw, S(27), TRUE);
    if (g_keybar) MoveWindow(g_keybar, 0, bottom + S(27), cw, S(26), TRUE);
}

// ------------------------------------------------------------------ settings/theme
static void CaptureSettingsFromPanels()
{
    if (!g_main) return;
    RECT rc{};
    if (GetWindowRect(g_main, &rc) && !IsIconic(g_main)) {
        g_settings.windowRect = rc;
        g_settings.hasWindowRect = true;
    }
    g_settings.leftW = g_leftW;
    g_settings.verticalPanels = g_verticalPanels;
    for (int i = 0; i < 2; ++i) {
        FilePanel& p = g_panels[i];
        if (p.Mode() == PanelMode::Normal || p.Mode() == PanelMode::Virtual) {
            std::wstring path = p.Path();
            if (i == 0) g_settings.leftPath = path; else g_settings.rightPath = path;
        }
        if (i == 0) {
            g_settings.leftFilter = p.Filter();
            g_settings.leftView = p.ViewMode();
            g_settings.leftSort = p.SortColumn();
            g_settings.leftAsc = p.Ascending();
            g_settings.leftTabs = p.Tabs();
            g_settings.leftTab = p.ActiveTab();
        } else {
            g_settings.rightFilter = p.Filter();
            g_settings.rightView = p.ViewMode();
            g_settings.rightSort = p.SortColumn();
            g_settings.rightAsc = p.Ascending();
            g_settings.rightTabs = p.Tabs();
            g_settings.rightTab = p.ActiveTab();
        }
        g_settings.showHidden = p.ShowHidden();
    }
}

static void SaveSettingsNow()
{
    CaptureSettingsFromPanels();
    SaveSettings();
}

static void ApplyThemeAndRefresh(bool dark)
{
    g_settings.darkMode = dark;
    tc::ApplyTheme(dark);
    InitFonts();
    g_icons.SetDark(dark);
    g_bar.Reload();
    g_vbar.Reload();
    for (int i = 0; i < 2; ++i) g_panels[i].Refresh();
    if (g_main) {
        InvalidateRect(g_main, nullptr, FALSE);
        DrawMenuBar(g_main);
    }
    if (g_cmdEdit) SendMessageW(g_cmdEdit, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
    SaveSettingsNow();
}

static void RefreshFtpMenuState()
{
    if (!g_main) return;
    HMENU main = GetMenu(g_main);
    if (!main) return;
    HMENU net = GetSubMenu(main, 3);  // Files, Mark, Commands, Net
    if (!net) return;
    bool any = g_panels[0].IsFtp() || g_panels[1].IsFtp();
    int n = GetMenuItemCount(net);
    for (int i = 0; i < n; ++i) {
        MENUITEMINFOW mii{};
        mii.cbSize = sizeof(mii);
        mii.fMask = MIIM_ID | MIIM_STATE;
        if (GetMenuItemInfoW(net, i, TRUE, &mii) && mii.wID == 73) {
            mii.fMask = MIIM_STATE;
            mii.fState = any ? 0 : MFS_DISABLED;
            SetMenuItemInfoW(net, i, TRUE, &mii);
            break;
        }
    }
}

// ------------------------------------------------------------------ transfer helpers
struct TransferItem {
    std::wstring localPath;
    std::wstring rel;
    bool dir = false;
};

static std::wstring MakeTempSubdir()
{
    wchar_t tmp[MAX_PATH * 2]{};
    GetTempPathW((DWORD)std::size(tmp), tmp);
    static int counter = 0;
    wchar_t sub[64];
    swprintf_s(sub, L"TCCloneXfer\\%lu_%d\\", (unsigned long)GetTickCount(), ++counter);
    std::wstring dir = std::wstring(tmp) + sub;
    MakeDirs(dir);
    return dir;
}

static bool RemoveLocalRecursive(const std::wstring& path)
{
    DWORD a = GetFileAttributesW(path.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return true;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
        return DeleteFileW(path.c_str()) != FALSE;
    }
    for (const auto& p : CollectRecursive(path, true)) {
        if (GetFileAttributesW(p.c_str()) & FILE_ATTRIBUTE_DIRECTORY) continue;
        SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(p.c_str());
    }
    auto all = CollectRecursive(path, true);
    std::sort(all.begin(), all.end(), [](const std::wstring& x, const std::wstring& y) { return x.size() > y.size(); });
    for (const auto& p : all) RemoveDirectoryW(p.c_str());
    return RemoveDirectoryW(path.c_str()) != FALSE;
}

static void CollectItemsFromLocalTree(const std::wstring& localRoot, const std::wstring& relBase,
                                      std::vector<TransferItem>& items)
{
    DWORD a = GetFileAttributesW(localRoot.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return;
    bool dir = (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (!dir) {
        items.push_back({ localRoot, relBase, false });
        return;
    }
    items.push_back({ localRoot, relBase, true });
    for (const auto& p : CollectRecursive(localRoot, true)) {
        std::wstring rel = p.substr(localRoot.size());
        while (!rel.empty() && (rel[0] == L'\\' || rel[0] == L'/')) rel.erase(rel.begin());
        bool d = (GetFileAttributesW(p.c_str()) & FILE_ATTRIBUTE_DIRECTORY) != 0;
        std::wstring r = relBase + L"\\" + rel;
        items.push_back({ p, r, d });
    }
}

static bool DownloadFtpRecursive(FtpSession* ftp, const std::wstring& remoteDir,
                                 const std::wstring& localDir, std::vector<TransferItem>& items,
                                 const std::wstring& relBase)
{
    MakeDirs(localDir);
    std::vector<RemoteEntry> rem;
    std::wstring err;
    if (!ftp->List(remoteDir, rem, err)) return false;
    for (const auto& r : rem) {
        std::wstring remotePath = remoteDir + (remoteDir.back() == L'/' ? L"" : L"/") + r.name;
        std::wstring localPath = JoinPath(localDir, r.name);
        std::wstring rel = relBase.empty() ? r.name : relBase + L"\\" + r.name;
        if (r.dir) {
            items.push_back({ localPath, rel, true });
            if (!DownloadFtpRecursive(ftp, remotePath, localPath, items, rel)) return false;
        } else {
            if (!ftp->Download(remotePath, localPath, err)) return false;
            items.push_back({ localPath, rel, false });
        }
    }
    return true;
}

static bool DownloadWfxRecursive(WfxSession* sess, const std::wstring& remoteDir,
                                 const std::wstring& localDir, std::vector<TransferItem>& items,
                                 const std::wstring& relBase)
{
    MakeDirs(localDir);
    std::vector<RemoteEntry> rem;
    if (!sess->List(remoteDir, rem)) return false;
    for (const auto& r : rem) {
        std::wstring remotePath = remoteDir + (remoteDir.back() == L'\\' ? L"" : L"\\") + r.name;
        std::wstring localPath = JoinPath(localDir, r.name);
        std::wstring rel = relBase.empty() ? r.name : relBase + L"\\" + r.name;
        if (r.dir) {
            items.push_back({ localPath, rel, true });
            if (!DownloadWfxRecursive(sess, remotePath, localPath, items, rel)) return false;
        } else {
            if (!sess->Download(r, remotePath, localPath)) return false;
            items.push_back({ localPath, rel, false });
        }
    }
    return true;
}

static bool GatherFromPanel(FilePanel& src, std::vector<TransferItem>& items, std::wstring& tempRoot)
{
    items.clear();
    tempRoot.clear();
    auto sel = src.SelectedEntries();
    if (sel.empty()) return false;
    if (src.Mode() == PanelMode::Normal || src.Mode() == PanelMode::Virtual) {
        for (const auto& e : sel)
            items.push_back({ e.full, e.name, e.dir });
        return true;
    }
    tempRoot = MakeTempSubdir();
    if (src.Mode() == PanelMode::Archive) {
        // need archive entry list: re-list via plugin/zip
        std::vector<ZipEntry> all;
        bool ok = src.ArchivePlugin() ? g_plugins.WcxList(src.ArchivePlugin(), src.ArchiveFile(), all)
                                      : ZipList(src.ArchiveFile(), all);
        if (!ok) return false;
        for (const auto& e : sel) {
            std::vector<ZipEntry> sub;
            for (const auto& z : all) {
                std::wstring zn = z.name;
                while (!zn.empty() && (zn[0] == L'\\' || zn[0] == L'/')) zn.erase(zn.begin());
                if (e.dir) {
                    std::wstring pref = e.arcName + L"\\";
                    if (_wcsicmp(zn.c_str(), pref.c_str()) == 0 || _wcsnicmp(zn.c_str(), pref.c_str(), pref.size()) == 0)
                        sub.push_back(z);
                } else if (_wcsicmp(zn.c_str(), e.arcName.c_str()) == 0) {
                    sub.push_back(z);
                }
            }
            for (const auto& z : sub) {
                if (z.dir) continue;
                std::wstring dest = JoinPath(tempRoot, z.name);
                MakeDirs(ParentOfPathMain(dest));
                bool ex = false;
                if (src.ArchivePlugin()) {
                    std::vector<std::wstring> wanted = { Lower(z.name) };
                    ex = g_plugins.WcxExtract(src.ArchivePlugin(), src.ArchiveFile(), tempRoot, wanted, nullptr);
                } else {
                    ex = ZipExtractOne(src.ArchiveFile(), z, dest, {});
                }
                if (!ex && GetFileAttributesW(dest.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
                std::wstring rel = e.dir ? (e.name + z.name.substr(e.arcName.size())) : e.name;
                while (!rel.empty() && (rel[0] == L'\\' || rel[0] == L'/')) rel.erase(rel.begin());
                items.push_back({ dest, rel, false });
            }
            if (e.dir) items.insert(items.begin(), { JoinPath(tempRoot, e.arcName), e.name, true });
        }
        return true;
    }
    if (src.Mode() == PanelMode::Ftp) {
        for (const auto& e : sel) {
            if (e.dir) {
                std::wstring localDir = JoinPath(tempRoot, e.name);
                std::vector<TransferItem> sub;
                if (!DownloadFtpRecursive(src.Ftp(), e.arcName, localDir, sub, e.name)) return false;
                items.push_back({ localDir, e.name, true });
                items.insert(items.end(), sub.begin(), sub.end());
            } else {
                std::wstring err;
                std::wstring dest = JoinPath(tempRoot, e.name);
                if (!src.Ftp()->Download(e.arcName, dest, err)) return false;
                items.push_back({ dest, e.name, false });
            }
        }
        return true;
    }
    if (src.Mode() == PanelMode::Wfx) {
        for (const auto& e : sel) {
            if (e.dir) {
                std::wstring localDir = JoinPath(tempRoot, e.name);
                std::vector<TransferItem> sub;
                if (!DownloadWfxRecursive(src.WfxSess(), e.arcName, localDir, sub, e.name)) return false;
                items.push_back({ localDir, e.name, true });
                items.insert(items.end(), sub.begin(), sub.end());
            } else {
                RemoteEntry re;
                re.name = e.name; re.size = e.size; re.ft = e.ft; re.attrs = e.attrs; re.dir = false;
                std::wstring dest = JoinPath(tempRoot, e.name);
                if (!src.WfxSess()->Download(re, e.arcName, dest)) return false;
                items.push_back({ dest, e.name, false });
            }
        }
        return true;
    }
    return false;
}

static bool UploadFtpRecursive(FtpSession* ftp, const std::wstring& localPath, const std::wstring& remotePath)
{
    std::wstring err;
    DWORD a = GetFileAttributesW(localPath.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return false;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY))
        return ftp->Upload(localPath, remotePath, err);
    ftp->MkDir(remotePath, err);
    std::wstring search = NormalizeDir(localPath) + L"*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(search.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return true;
    bool ok = true;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring rp = remotePath + (remotePath.back() == L'/' ? L"" : L"/") + fd.cFileName;
        if (!UploadFtpRecursive(ftp, JoinPath(localPath, fd.cFileName), rp)) ok = false;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

static bool UploadWfxRecursive(WfxSession* sess, const std::wstring& localPath, const std::wstring& remotePath)
{
    DWORD a = GetFileAttributesW(localPath.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return false;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY))
        return sess->Upload(localPath, remotePath);
    sess->MkDir(remotePath);
    std::wstring search = NormalizeDir(localPath) + L"*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(search.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return true;
    bool ok = true;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring rp = remotePath + (remotePath.back() == L'\\' ? L"" : L"\\") + fd.cFileName;
        if (!UploadWfxRecursive(sess, JoinPath(localPath, fd.cFileName), rp)) ok = false;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return ok;
}

static bool ExecuteTransfer(FilePanel& dst, const std::vector<TransferItem>& items, const std::wstring& tempRoot)
{
    if (items.empty()) return false;
    if (dst.Mode() == PanelMode::Normal || dst.Mode() == PanelMode::Virtual) {
        std::vector<std::wstring> srcs;
        for (const auto& it : items)
            if (!it.dir) srcs.push_back(it.localPath);
            else srcs.push_back(it.localPath);
        // dirs already expanded in gathered items for remote sources; for normal sources CopyOrMove handles recursion.
        // Deduplicate: only top-level items (rel without extra subpath beyond itself) - gathered file items under dirs are children.
        std::vector<std::wstring> tops;
        for (const auto& it : items) {
            bool child = false;
            for (const auto& o : items) {
                if (o.dir && &o != &it) {
                    std::wstring pref = o.localPath;
                    if (pref.size() < it.localPath.size() && _wcsnicmp(it.localPath.c_str(), pref.c_str(), pref.size()) == 0 &&
                        (it.localPath[pref.size()] == L'\\')) { child = true; break; }
                }
            }
            if (!child) tops.push_back(it.localPath);
        }
        return CopyOrMoveFiles(g_main, tops, dst.Path(), false);
    }
    if (dst.Mode() == PanelMode::Archive) {
        std::vector<ZipPackItem> packItems;
        for (const auto& it : items) {
            if (it.dir) {
                packItems.push_back({ it.localPath, it.rel + L"\\", true });
                for (const auto& p : CollectRecursive(it.localPath, true)) {
                    std::wstring sub = p.substr(it.localPath.size());
                    while (!sub.empty() && (sub[0] == L'\\' || sub[0] == L'/')) sub.erase(sub.begin());
                    bool d = IsDirLocal(p);
                    packItems.push_back({ p, it.rel + L"\\" + sub + (d ? L"\\" : L""), d });
                }
            } else {
                packItems.push_back({ it.localPath, it.rel, false });
            }
        }
        OperationProgress prog;
        prog.Create(g_main, L"Pack");
        bool ok = false;
        WcxPlugin* plug = dst.ArchivePlugin();
        if (plug) {
            std::wstring srcRoot = !tempRoot.empty() ? tempRoot : ParentOfPathMain(items[0].localPath);
            std::vector<std::wstring> names;
            for (const auto& itm : packItems) {
                std::wstring first = itm.arcName;
                size_t bs = first.find(L'\\');
                if (bs != std::wstring::npos) first = first.substr(0, bs + 1);
                bool dup = false;
                for (const auto& n : names) if (n == first) dup = true;
                if (!dup) names.push_back(first);
            }
            ok = g_plugins.WcxPack(plug, dst.ArchiveFile(), NormalizeDir(srcRoot), names, true, false, &prog);
        } else if (ZipIsArchive(dst.ArchiveFile())) {
            ok = ZipAppend(dst.ArchiveFile(), packItems,
                           [&](uint64_t c, uint64_t t, const std::wstring& f) { prog.SetText(f); prog.SetProgress(c, t); },
                           [&]() { prog.Pump(); return prog.Cancelled(); });
        } else {
            ok = ZipPack(dst.ArchiveFile(), packItems,
                         [&](uint64_t c, uint64_t t, const std::wstring& f) { prog.SetText(f); prog.SetProgress(c, t); },
                         [&]() { prog.Pump(); return prog.Cancelled(); });
        }
        prog.Close();
        return ok;
    }
    if (dst.Mode() == PanelMode::Ftp) {
        OperationProgress prog;
        prog.Create(g_main, L"Upload to FTP");
        std::wstring err;
        bool ok = true;
        // only top-level items
        for (const auto& it : items) {
            prog.SetText(it.localPath);
            prog.Pump();
            if (prog.Cancelled()) { ok = false; break; }
            std::wstring remote = dst.FtpDir() + (dst.FtpDir().back() == L'/' ? L"" : L"/") + it.rel;
            // skip children of dir items (recursive upload handles them)
            bool child = false;
            for (const auto& o : items) {
                if (o.dir && &o != &it && it.localPath.size() > o.localPath.size() &&
                    _wcsnicmp(it.localPath.c_str(), o.localPath.c_str(), o.localPath.size()) == 0) child = true;
            }
            if (child) continue;
            if (!UploadFtpRecursive(dst.Ftp(), it.localPath, remote)) { ok = false; break; }
        }
        prog.Close();
        if (!ok && !err.empty()) TcMsg(g_main, err, L"FTP Upload", { L"OK" });
        return ok;
    }
    if (dst.Mode() == PanelMode::Wfx) {
        OperationProgress prog;
        prog.Create(g_main, L"Upload");
        bool ok = true;
        for (const auto& it : items) {
            prog.SetText(it.localPath);
            prog.Pump();
            if (prog.Cancelled()) { ok = false; break; }
            bool child = false;
            for (const auto& o : items) {
                if (o.dir && &o != &it && it.localPath.size() > o.localPath.size() &&
                    _wcsnicmp(it.localPath.c_str(), o.localPath.c_str(), o.localPath.size()) == 0) child = true;
            }
            if (child) continue;
            std::wstring remote = dst.WfxDir() + (dst.WfxDir().back() == L'\\' ? L"" : L"\\") + it.rel;
            if (!UploadWfxRecursive(dst.WfxSess(), it.localPath, remote)) { ok = false; break; }
        }
        prog.Close();
        return ok;
    }
    return false;
}

static bool DeleteRemoteRecursive(FilePanel& p, const std::vector<FileEntry>& entries)
{
    if (p.Mode() == PanelMode::Ftp) {
        std::function<bool(const std::wstring&, bool)> del = [&](const std::wstring& remote, bool isdir) -> bool {
            std::wstring err;
            if (!isdir) return p.Ftp()->DeleteFile(remote, err);
            std::vector<RemoteEntry> rem;
            if (p.Ftp()->List(remote, rem, err)) {
                for (const auto& r : rem) {
                    std::string dummy;
                    std::wstring rp = remote + (remote.back() == L'/' ? L"" : L"/") + r.name;
                    if (!del(rp, r.dir)) return false;
                }
            }
            return p.Ftp()->RemoveDir(remote, err);
        };
        for (const auto& e : entries)
            if (!del(e.arcName, e.dir)) return false;
        return true;
    }
    if (p.Mode() == PanelMode::Wfx) {
        std::function<bool(const std::wstring&, bool)> del = [&](const std::wstring& remote, bool isdir) -> bool {
            if (!isdir) return p.WfxSess()->Delete(remote, false);
            std::vector<RemoteEntry> rem;
            if (p.WfxSess()->List(remote, rem)) {
                for (const auto& r : rem) {
                    std::wstring rp = remote + (remote.back() == L'\\' ? L"" : L"\\") + r.name;
                    if (!del(rp, r.dir)) return false;
                }
            }
            return p.WfxSess()->Delete(remote, true);
        };
        for (const auto& e : entries)
            if (!del(e.arcName, e.dir)) return false;
        return true;
    }
    if (p.Mode() == PanelMode::Archive) {
        std::vector<std::wstring> names;
        for (const auto& e : entries) names.push_back(e.arcName);
        if (p.ArchivePlugin())
            return g_plugins.WcxDelete(p.ArchivePlugin(), p.ArchiveFile(), names);
        // builtin: rebuild without deleted entries
        std::wstring tempRoot = MakeTempSubdir();
        std::vector<ZipEntry> all;
        if (!ZipList(p.ArchiveFile(), all)) return false;
        if (!ZipExtractAll(p.ArchiveFile(), tempRoot, true, {}, nullptr)) return false;
        for (const auto& e : entries) {
            std::wstring target = JoinPath(tempRoot, e.arcName);
            RemoveLocalRecursive(target);
        }
        std::vector<ZipPackItem> items;
        for (const auto& path : CollectRecursive(tempRoot, true)) {
            std::wstring rel = path.substr(tempRoot.size());
            while (!rel.empty() && (rel[0] == L'\\' || rel[0] == L'/')) rel.erase(rel.begin());
            bool d = IsDirLocal(path);
            items.push_back({ path, rel + (d ? L"\\" : L""), d });
        }
        std::wstring newArc = p.ArchiveFile() + L".newzip";
        if (!ZipPack(newArc, items, {})) return false;
        DeleteFileW(p.ArchiveFile().c_str());
        return MoveFileW(newArc.c_str(), p.ArchiveFile().c_str()) != FALSE;
    }
    return false;
}

static bool CopyActiveToOther(bool move)
{
    FilePanel& src = ActivePanel();
    FilePanel& dst = OtherPanel();
    std::vector<TransferItem> items;
    std::wstring tempRoot;
    if (!GatherFromPanel(src, items, tempRoot)) {
        TcMsg(g_main, L"No file selected!", L"Total Commander", { L"OK" });
        return false;
    }
    bool ok = ExecuteTransfer(dst, items, tempRoot);
    if (ok && move) {
        if (src.Mode() == PanelMode::Normal || src.Mode() == PanelMode::Virtual) {
            for (const auto& e : src.SelectedEntries())
                RemoveLocalRecursive(e.full);
        } else {
            DeleteRemoteRecursive(src, src.SelectedEntries());
        }
    }
    src.Refresh();
    dst.Refresh();
    return ok;
}

static bool DeleteActive()
{
    FilePanel& p = ActivePanel();
    auto sel = p.SelectedEntries();
    if (sel.empty()) return false;
    if (p.Mode() == PanelMode::Normal || p.Mode() == PanelMode::Virtual) {
        if (DeletePaths(g_main, p.SelectedPaths())) {
            p.Refresh();
            return true;
        }
        return false;
    }
    std::wstring text = sel.size() == 1
        ? (L"Do you really want to delete the selected file/directory\r\n" + sel[0].name + L"?")
        : (L"Do you really want to delete the " + std::to_wstring(sel.size()) + L" selected files/directories?");
    if (g_settings.confirmDelete && TcMsg(g_main, text, L"Delete", { L"OK", L"Cancel" }, 0) != 0)
        return false;
    OperationProgress prog;
    prog.Create(g_main, L"Delete");
    bool ok = DeleteRemoteRecursive(p, sel);
    prog.Close();
    if (!ok) TcMsg(g_main, L"Error deleting file(s)!", L"Total Commander", { L"OK" });
    p.Refresh();
    return ok;
}

static bool MkdirActive()
{
    FilePanel& p = ActivePanel();
    std::wstring name = L"New Folder";
    if (!TcInput(g_main, L"New Folder", L"New folder (directory):", name)) return false;
    if (name.empty()) return false;
    if (p.Mode() == PanelMode::Normal || p.Mode() == PanelMode::Virtual) {
        std::wstring created;
        if (CreateDirectoryW(JoinPath(p.Path(), name).c_str(), nullptr)) { p.Refresh(); return true; }
        TcMsg(g_main, L"Cannot create directory!", L"Total Commander", { L"OK" });
        return false;
    }
    if (p.Mode() == PanelMode::Ftp) {
        std::wstring err;
        std::wstring remote = p.FtpDir() + (p.FtpDir().back() == L'/' ? L"" : L"/") + name;
        if (p.Ftp()->MkDir(remote, err)) { p.Refresh(); return true; }
        TcMsg(g_main, err, L"Total Commander", { L"OK" });
        return false;
    }
    if (p.Mode() == PanelMode::Wfx) {
        std::wstring remote = p.WfxDir() + (p.WfxDir().back() == L'\\' ? L"" : L"\\") + name;
        if (p.WfxSess()->MkDir(remote)) { p.Refresh(); return true; }
        TcMsg(g_main, L"Cannot create directory!", L"Total Commander", { L"OK" });
        return false;
    }
    if (p.Mode() == PanelMode::Archive) {
        std::wstring arcName = p.Path().substr(p.ArchiveFile().size());
        while (!arcName.empty() && (arcName[0] == L'\\' || arcName[0] == L'/')) arcName.erase(arcName.begin());
        std::wstring full = arcName.empty() ? name : arcName + L"\\" + name;
        if (p.ArchivePlugin()) {
            TcMsg(g_main, L"Creating folders in archives is not supported by this packer plugin.", L"Total Commander", { L"OK" });
            return false;
        }
        std::vector<ZipPackItem> items = { { L"", full + L"\\", true } };
        bool ok = ZipIsArchive(p.ArchiveFile())
            ? ZipAppend(p.ArchiveFile(), items, {})
            : ZipPack(p.ArchiveFile(), items, {});
        if (ok) p.Refresh();
        return ok;
    }
    return false;
}

static bool RenameMoveInteractive()
{
    FilePanel& src = ActivePanel();
    FilePanel& dst = OtherPanel();
    if (dst.Mode() != PanelMode::Normal && dst.Mode() != PanelMode::Virtual) {
        return CopyActiveToOther(true);
    }
    auto sel = src.SelectedEntries();
    if (sel.empty()) return false;
    if (src.Mode() != PanelMode::Normal && src.Mode() != PanelMode::Virtual) {
        return CopyActiveToOther(true);
    }
    if (sel.size() == 1) {
        std::wstring init = JoinPath(dst.Path(), sel[0].name);
        std::wstring target = init;
        if (!TcInput(g_main, L"Rename/Move", L"Rename/Move selected file to:", target))
            return false;
        if (target.empty()) return false;
        bool targetIsDir = IsDirLocal(target) || target.back() == L'\\' || target.back() == L'/';
        if (targetIsDir) {
            bool ok = CopyOrMoveFiles(g_main, src.SelectedPaths(), target, true);
            if (ok) { src.Refresh(); dst.Refresh(); }
            return ok;
        }
        bool ok = RenameToPath(g_main, sel[0].full, target);
        if (ok) { src.Refresh(); dst.Refresh(); }
        return ok;
    }
    std::wstring target = dst.Path();
    if (!TcInput(g_main, L"Rename/Move", L"Rename/Move selected files to:", target))
        return false;
    bool ok = CopyOrMoveFiles(g_main, src.SelectedPaths(), target, true);
    if (ok) { src.Refresh(); dst.Refresh(); }
    return ok;
}

static bool PackActive()
{
    FilePanel& p = ActivePanel();
    if (p.Mode() == PanelMode::Normal || p.Mode() == PanelMode::Virtual) {
        bool ok = PackSelected(g_main, p.SelectedPaths(), p.Path());
        p.Refresh();
        OtherPanel().Refresh();
        return ok;
    }
    std::vector<TransferItem> items;
    std::wstring tempRoot;
    if (!GatherFromPanel(p, items, tempRoot)) return false;
    std::vector<std::wstring> srcs;
    for (const auto& it : items) if (!it.dir) srcs.push_back(it.localPath);
    // top-level dirs are in items as dir entries pointing at temp dirs; pack those too via their paths
    std::vector<std::wstring> tops;
    for (const auto& it : items) {
        bool child = false;
        for (const auto& o : items)
            if (o.dir && &o != &it && it.localPath.size() > o.localPath.size() &&
                _wcsnicmp(it.localPath.c_str(), o.localPath.c_str(), o.localPath.size()) == 0) child = true;
        if (!child) tops.push_back(it.localPath);
    }
    bool ok = PackSelected(g_main, tops, tempRoot);
    p.Refresh();
    return ok;
}

static bool UnpackActive()
{
    FilePanel& p = ActivePanel();
    FilePanel& dst = OtherPanel();
    std::vector<std::wstring> archives;
    std::vector<std::wstring> pluginArcs;
    std::wstring defaultTarget = dst.Path();
    if (p.Mode() == PanelMode::Archive) {
        archives.push_back(p.ArchiveFile());
    } else if (p.Mode() == PanelMode::Normal || p.Mode() == PanelMode::Virtual) {
        for (const auto& e : p.SelectedEntries())
            if (!e.dir) archives.push_back(e.full);
    } else {
        TcMsg(g_main, L"Unpack is only supported for local files and archives.", L"Total Commander", { L"OK" });
        return false;
    }
    if (archives.empty()) return false;
    UnpackOptions opts;
    opts.target = (dst.Mode() == PanelMode::Normal || dst.Mode() == PanelMode::Virtual) ? dst.Path() : defaultTarget;
    if (!ShowUnpackDialog(g_main, opts)) return false;
    MakeDirs(opts.target);
    int overwriteAll = 0;
    for (const auto& arc : archives) {
        OperationProgress prog;
        prog.Create(g_main, L"Unpack");
        bool ok = false;
        if (ZipIsArchive(arc)) {
            ok = ZipExtractAll(arc, opts.target, opts.keepPaths,
                               [&](uint64_t c, uint64_t t, const std::wstring& f) { prog.SetText(f); prog.SetProgress(c, t); },
                               [&](const std::wstring& dest) -> int {
                                   if (!opts.overwriteAsk || overwriteAll == 1) return 0;
                                   if (overwriteAll == 2) return 1;
                                   if (!g_settings.confirmOverwrite) return 0;
                                   int r = TcMsg(g_main, L"File \"" + dest + L"\" already exists!\r\nOverwrite it?",
                                                 L"Total Commander", { L"Overwrite", L"All", L"Skip", L"Quit" }, 0);
                                   if (r == 1) { overwriteAll = 1; return 0; }
                                   if (r == 2) return 1;
                                   if (r == 3) return 3;
                                   return 0;
                               },
                               [&]() { prog.Pump(); return prog.Cancelled(); });
        } else if (WcxPlugin* plug = g_plugins.FindWcx(arc)) {
            std::vector<std::wstring> wanted;
            ok = g_plugins.WcxExtract(plug, arc, opts.target, wanted, &prog);
        } else {
            prog.Close();
            TcMsg(g_main, L"Unsupported archive format (no WCX plugin registered):\r\n" + arc, L"Unpack", { L"OK" });
            continue;
        }
        prog.Close();
        if (!ok) return false;
    }
    p.Refresh();
    dst.Refresh();
    return true;
}

static bool TestActiveArchives()
{
    FilePanel& p = ActivePanel();
    std::vector<std::wstring> arcs;
    if (p.Mode() == PanelMode::Archive) arcs.push_back(p.ArchiveFile());
    else for (const auto& e : p.SelectedEntries()) if (!e.dir) arcs.push_back(e.full);
    std::wstring report;
    for (const auto& arc : arcs) {
        std::wstring rep;
        bool ok = false;
        if (ZipIsArchive(arc)) ok = ZipTest(arc, rep);
        else if (WcxPlugin* plug = g_plugins.FindWcx(arc)) ok = g_plugins.WcxTest(plug, arc, rep);
        else rep = L"Unsupported archive format";
        report += arc + L"\r\n" + rep + L"\r\n\r\n";
    }
    if (report.empty()) report = L"No archive selected!";
    ShowTextDialog(g_main, L"Test Archive(s)", report);
    return true;
}

static bool SearchInteractive(bool toOther)
{
    FilePanel& src = ActivePanel();
    if (src.Mode() != PanelMode::Normal && src.Mode() != PanelMode::Virtual) {
        TcMsg(g_main, L"Search is only supported in local directories.", L"Search", { L"OK" });
        return false;
    }
    SearchOptions opts;
    if (!ShowSearchDialog(g_main, opts)) return false;
    auto hits = SearchRecursive(g_main, src.Path(), opts);
    std::vector<FileEntry> entries;
    entries.reserve(hits.size());
    for (const auto& h : hits) {
        FileEntry e;
        e.name = h.name;
        e.full = h.full;
        e.arcName = h.full;
        e.size = h.size;
        e.ft = h.ft;
        e.dir = h.dir;
        size_t dot = h.name.find_last_of(L'.');
        if (!h.dir && dot != std::wstring::npos && dot > 0) e.ext = h.name.substr(dot + 1);
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(h.full.c_str(), h.dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                           SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES | (h.dir ? 0 : SHGFI_USEFILEATTRIBUTES)))
            e.icon = sfi.hIcon;
        entries.push_back(std::move(e));
    }
    FilePanel& target = toOther ? OtherPanel() : src;
    target.SetVirtualEntries(L"Search result:", entries, src.Path());
    SetActivePanel(toOther ? 1 - g_active : g_active);
    target.FocusPanel();
    return true;
}

static bool MultiRenameInteractive()
{
    FilePanel& p = ActivePanel();
    if (p.Mode() != PanelMode::Normal && p.Mode() != PanelMode::Virtual) {
        TcMsg(g_main, L"Multi-rename is only supported for local files.", L"Multi-Rename", { L"OK" });
        return false;
    }
    auto sel = p.SelectedEntries();
    if (sel.empty()) return false;
    std::vector<std::wstring> inputs;
    for (const auto& e : sel) inputs.push_back(e.full);
    MultiRenameOptions opts;
    std::vector<std::wstring> outputs;
    if (!ShowMultiRenameDialog(g_main, inputs, opts, outputs)) return false;
    if (outputs.size() != inputs.size()) return false;
    // validate
    std::unordered_set<std::wstring> seen;
    for (const auto& o : outputs) {
        if (o.empty() || o.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) {
            TcMsg(g_main, L"Invalid new file name: " + o, L"Multi-Rename", { L"OK" });
            return false;
        }
        std::wstring low = Lower(o);
        if (seen.count(low)) {
            TcMsg(g_main, L"Duplicate new file name: " + o, L"Multi-Rename", { L"OK" });
            return false;
        }
        seen.insert(low);
    }
    bool savedConfirm = g_settings.confirmOverwrite;
    g_settings.confirmOverwrite = false;
    bool ok = true;
    for (size_t i = 0; i < inputs.size(); ++i) {
        std::wstring dest = JoinPath(ParentOfPathMain(inputs[i]), outputs[i]);
        if (_wcsicmp(inputs[i].c_str(), dest.c_str()) == 0) continue;
        if (!RenameToPath(g_main, inputs[i], dest)) { ok = false; break; }
    }
    g_settings.confirmOverwrite = savedConfirm;
    p.Refresh();
    return ok;
}

static bool SyncInteractive()
{
    FilePanel& L = g_panels[0];
    FilePanel& R = g_panels[1];
    if ((L.Mode() != PanelMode::Normal && L.Mode() != PanelMode::Virtual) ||
        (R.Mode() != PanelMode::Normal && R.Mode() != PanelMode::Virtual)) {
        TcMsg(g_main, L"Synchronize directories is only supported for local directories.", L"Synchronize", { L"OK" });
        return false;
    }
    std::wstring leftDir = L.Path(), rightDir = R.Path();
    SyncOptions opts;
    auto rows = ComputeSync(leftDir, rightDir, opts);
    auto recompute = [&](const SyncOptions& o) { return ComputeSync(leftDir, rightDir, o); };
    if (!ShowSyncDialog(g_main, rows, opts, recompute)) return false;
    bool ok = ApplySync(g_main, leftDir, rightDir, rows);
    L.Refresh();
    R.Refresh();
    return ok;
}

static bool CompareContentInteractive()
{
    auto getFile = [&](FilePanel& p) -> std::wstring {
        const FileEntry* e = p.CursorEntry();
        if (!e || e->dir) return {};
        if (p.Mode() == PanelMode::Normal || p.Mode() == PanelMode::Virtual) return e->full;
        return {};
    };
    std::wstring a = getFile(ActivePanel());
    std::wstring b = getFile(OtherPanel());
    // two selected in active panel take precedence
    auto sel = ActivePanel().SelectedEntries();
    if (sel.size() >= 2 && ActivePanel().Mode() == PanelMode::Normal) {
        a = sel[0].full;
        b = sel[1].full;
    }
    if (a.empty() || b.empty()) {
        TcMsg(g_main, L"Please select one file in each panel (or two files in the active panel)!", L"Compare By Content", { L"OK" });
        return false;
    }
    return CompareContentDialog(g_main, a, b);
}

static void SetClipboardText(const std::wstring& text)
{
    if (!OpenClipboard(g_main)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        auto* p = (wchar_t*)GlobalLock(mem);
        memcpy(p, text.c_str(), bytes);
        GlobalUnlock(mem);
        SetClipboardData(CF_UNICODETEXT, mem);
    }
    CloseClipboard();
}

static bool CopyNamesToClipboard(int variant)  // 0 names, 1 paths, 2 details, 3 path+details
{
    FilePanel& p = ActivePanel();
    auto sel = p.SelectedEntries();
    if (sel.empty()) return false;
    std::wstring text;
    for (size_t i = 0; i < sel.size(); ++i) {
        const auto& e = sel[i];
        if (i) text += L"\r\n";
        if (variant == 0) text += e.name;
        else if (variant == 1) text += e.full;
        else {
            SYSTEMTIME st{}; FILETIME loc{};
            FileTimeToLocalFileTime(&e.ft, &loc);
            FileTimeToSystemTime(&loc, &st);
            wchar_t date[32], tim[32];
            swprintf_s(date, L"%02d.%02d.%04d", st.wDay, st.wMonth, st.wYear);
            swprintf_s(tim, L"%02d:%02d", st.wHour, st.wMinute);
            std::wstring nm = (variant == 3) ? e.full : e.name;
            wchar_t szbuf[64];
            std::wstring sz = e.dir ? L"<DIR>" : FormatThousands(e.size);
            text += nm + L"\t" + sz + L"\t" + date + L"\t" + tim;
        }
    }
    SetClipboardText(text);
    return true;
}

static bool AttributesActive()
{
    FilePanel& p = ActivePanel();
    if (p.Mode() != PanelMode::Normal && p.Mode() != PanelMode::Virtual) {
        if (p.Mode() == PanelMode::Wfx && p.WfxSess()) {
            TcMsg(g_main, L"Change Attributes is not supported by this file system plugin.", L"Total Commander", { L"OK" });
            return false;
        }
        TcMsg(g_main, L"Change Attributes is not supported in this location.", L"Total Commander", { L"OK" });
        return false;
    }
    bool ok = ApplyAttributesInteractive(g_main, p.SelectedPaths());
    if (ok) p.Refresh();
    return ok;
}

static std::wstring RemoteCalcText(FilePanel& p)
{
    uint64_t bytes = 0;
    int files = 0, dirs = 0;
    std::function<void(const std::vector<FileEntry>&)> walk = [&](const std::vector<FileEntry>& ents) {
        for (const auto& e : ents) {
            if (!e.dir) { ++files; bytes += e.size; }
            else {
                ++dirs;
                std::vector<RemoteEntry> rem;
                bool ok = false;
                if (p.Mode() == PanelMode::Ftp && p.Ftp()) {
                    std::wstring err;
                    ok = p.Ftp()->List(e.arcName, rem, err);
                    std::vector<FileEntry> sub;
                    for (const auto& r : rem) {
                        FileEntry f;
                        f.name = r.name; f.size = r.size; f.ft = r.ft; f.attrs = r.attrs; f.dir = r.dir;
                        f.arcName = e.arcName + (e.arcName.back() == L'/' ? L"" : L"/") + r.name;
                        sub.push_back(f);
                    }
                    walk(sub);
                } else if (p.Mode() == PanelMode::Wfx) {
                    ok = p.WfxSess()->List(e.arcName, rem);
                    std::vector<FileEntry> sub;
                    for (const auto& r : rem) {
                        FileEntry f;
                        f.name = r.name; f.size = r.size; f.ft = r.ft; f.attrs = r.attrs; f.dir = r.dir;
                        f.arcName = e.arcName + (e.arcName.back() == L'\\' ? L"" : L"\\") + r.name;
                        sub.push_back(f);
                    }
                    walk(sub);
                } else if (p.Mode() == PanelMode::Archive) {
                    // direct sizes only (archive entries already hold sizes for files in current dir)
                }
            }
        }
    };
    walk(p.SelectedEntries());
    std::wstring text = L"Total space occupied:\r" + FormatThousands(bytes) + L" bytes in " +
                        FormatThousands(files) + L" file(s)";
    if (dirs) text += L",\rin " + FormatThousands(dirs) + L" directories";
    return text;
}

static bool OccupiedActive()
{
    FilePanel& p = ActivePanel();
    if (p.Mode() == PanelMode::Normal || p.Mode() == PanelMode::Virtual)
        return CalcOccupiedDialog(g_main, p.SelectedPaths());
    TcMsg(g_main, RemoteCalcText(p), L"Calculate Occupied Space", { L"OK" });
    return true;
}

static bool EditCommentActive()
{
    FilePanel& p = ActivePanel();
    const FileEntry* e = p.CursorEntry();
    if (!e) return false;
    if (p.Mode() != PanelMode::Normal) {
        TcMsg(g_main, L"Comments are only supported for local files.", L"Edit Comment", { L"OK" });
        return false;
    }
    auto comments = LoadComments(p.Path());
    std::wstring cur;
    auto it = comments.find(Lower(e->name));
    if (it != comments.end()) cur = it->second;
    if (!TcInput(g_main, L"Edit Comment", L"Comment:", cur, true)) return false;
    SaveComment(p.Path(), e->name, cur);
    p.Refresh();
    return true;
}

static bool PropertiesActive()
{
    FilePanel& p = ActivePanel();
    const FileEntry* e = p.CursorEntry();
    if (!e) return false;
    std::wstring path = e->full;
    HINSTANCE r = ShellExecuteW(g_main, L"properties", path.c_str(), nullptr, p.Path().c_str(), SW_SHOWNORMAL);
    return (UINT_PTR)r > 32;
}

static bool PrintActive(int variant)  // 0 list, 1 list+subdirs, 2 contents
{
    FilePanel& p = ActivePanel();
    std::wstring content;
    if (variant == 2) {
        for (const auto& e : p.SelectedEntries()) {
            if (e.dir) continue;
            HANDLE h = CreateFileW(e.full.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h == INVALID_HANDLE_VALUE) continue;
            std::vector<char> buf(1024 * 1024);
            DWORD got = 0;
            ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr);
            CloseHandle(h);
            buf.resize(got);
            int n = MultiByteToWideChar(CP_ACP, 0, buf.data(), (int)buf.size(), nullptr, 0);
            std::wstring w(n, L'\0');
            if (n) MultiByteToWideChar(CP_ACP, 0, buf.data(), (int)buf.size(), w.data(), n);
            content += L"--- " + e.full + L"\r\n" + w + L"\r\n";
        }
    } else {
        std::vector<std::wstring> lines;
        auto addEntry = [&](const std::wstring& full, const std::wstring& name, uint64_t sz, FILETIME ft, bool dir) {
            SYSTEMTIME st{}; FILETIME loc{};
            FileTimeToLocalFileTime(&ft, &loc);
            FileTimeToSystemTime(&loc, &st);
            wchar_t buf[1024];
            swprintf_s(buf, L"%s\t%s\t%02d.%02d.%04d %02d:%02d", name.c_str(),
                       dir ? L"<DIR>" : FormatThousands(sz).c_str(), st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute);
            lines.push_back(buf);
        };
        if (variant == 1 && (p.Mode() == PanelMode::Normal)) {
            for (const auto& path : CollectRecursive(p.Path(), true)) {
                WIN32_FILE_ATTRIBUTE_DATA fad{};
                if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) continue;
                bool dir = (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                uint64_t sz = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
                addEntry(path, path, sz, fad.ftLastWriteTime, dir);
            }
        } else {
            for (const auto& e : p.Entries())
                addEntry(e.full, e.name, e.size, e.ft, e.dir);
        }
        for (const auto& l : lines) content += l + L"\r\n";
    }
    wchar_t tmp[MAX_PATH * 2]{};
    GetTempPathW((DWORD)std::size(tmp), tmp);
    std::wstring out = std::wstring(tmp) + L"TCClonePrintList.txt";
    HANDLE h = CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    int n = WideCharToMultiByte(CP_ACP, 0, content.c_str(), (int)content.size(), nullptr, 0, nullptr, nullptr);
    std::string bytes(n, '\0');
    if (n) WideCharToMultiByte(CP_ACP, 0, content.c_str(), (int)content.size(), bytes.data(), n, nullptr, nullptr);
    DWORD put = 0;
    WriteFile(h, bytes.data(), (DWORD)bytes.size(), &put, nullptr);
    CloseHandle(h);
    HINSTANCE r = ShellExecuteW(g_main, L"print", out.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if ((UINT_PTR)r <= 32) ShowViewer(g_main, out);
    return true;
}

static void CompareDirectories(bool hideSame)
{
    FilePanel& L = g_panels[0];
    FilePanel& R = g_panels[1];
    if ((L.Mode() != PanelMode::Normal && L.Mode() != PanelMode::Virtual) ||
        (R.Mode() != PanelMode::Normal && R.Mode() != PanelMode::Virtual)) {
        TcMsg(g_main, L"Compare Directories is only supported for local directories.", L"Total Commander", { L"OK" });
        return;
    }
    auto collect = [](const std::wstring& root) {
        std::map<std::wstring, std::pair<std::wstring, FILETIME>> m;
        for (const auto& p : CollectRecursive(root, false)) {
            std::wstring rel = p.substr(root.size());
            while (!rel.empty() && (rel[0] == L'\\' || rel[0] == L'/')) rel.erase(rel.begin());
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            FILETIME ft{};
            if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) ft = fad.ftLastWriteTime;
            m[Lower(rel)] = { p, ft };
        }
        return m;
    };
    auto lm = collect(NormalizeDir(L.Path()));
    auto rm = collect(NormalizeDir(R.Path()));
    std::vector<std::wstring> lnew, rnew;
    auto newer = [](const FILETIME& a, const FILETIME& b) {
        ULARGE_INTEGER x, y;
        x.HighPart = a.dwHighDateTime; x.LowPart = a.dwLowDateTime;
        y.HighPart = b.dwHighDateTime; y.LowPart = b.dwLowDateTime;
        return x.QuadPart > y.QuadPart;
    };
    for (const auto& [k, v] : lm) {
        auto it = rm.find(k);
        if (it == rm.end() || newer(v.second, it->second.second)) lnew.push_back(v.first);
    }
    for (const auto& [k, v] : rm) {
        auto it = lm.find(k);
        if (it == lm.end() || newer(v.second, it->second.second)) rnew.push_back(v.first);
    }
    L.MarkByFullPaths(lnew, true);
    R.MarkByFullPaths(rnew, true);
    if (hideSame) {
        FilePanel* panels[2] = { &L, &R };
        std::vector<std::wstring>* news[2] = { &lnew, &rnew };
        for (int i = 0; i < 2; ++i) {
            std::vector<FileEntry> keep;
            for (const auto& e : panels[i]->Entries()) {
                for (const auto& f : *news[i])
                    if (_wcsicmp(e.full.c_str(), f.c_str()) == 0) { keep.push_back(e); break; }
            }
            panels[i]->SetVirtualEntries(L"Compare Directories", keep, panels[i]->Path());
        }
    }
}

static bool CdTreeInteractive()
{
    FilePanel& p = ActivePanel();
    if (p.Mode() != PanelMode::Normal && p.Mode() != PanelMode::Virtual) {
        TcMsg(g_main, L"CD Tree is only supported for local drives.", L"CD Tree", { L"OK" });
        return false;
    }
    std::wstring root = p.Path().substr(0, 3);
    std::vector<std::wstring> dirs = { root };
    for (const auto& path : CollectRecursive(root, true)) {
        if (IsDirLocal(path)) dirs.push_back(path);
        if (dirs.size() > 10000) break;
    }
    std::wstring chosen;
    if (ShowCdTreeDialog(g_main, dirs, chosen) && !chosen.empty())
        p.Navigate(chosen);
    return true;
}

static bool HotlistInteractive()
{
    FilePanel& p = ActivePanel();
    std::wstring chosen;
    HotlistAction act = ShowHotlistDialog(g_main, g_settings.hotlist, p.Path(), chosen);
    if (act == HotlistAction::Go && !chosen.empty()) {
        p.Navigate(chosen);
    } else if (act == HotlistAction::Add) {
        for (const auto& d : g_settings.hotlist)
            if (_wcsicmp(d.c_str(), chosen.c_str()) == 0) return true;
        g_settings.hotlist.push_back(chosen);
        SaveSettingsNow();
    } else if (act == HotlistAction::Delete) {
        auto& v = g_settings.hotlist;
        v.erase(std::remove_if(v.begin(), v.end(), [&](const std::wstring& d) { return _wcsicmp(d.c_str(), chosen.c_str()) == 0; }), v.end());
        SaveSettingsNow();
    }
    return true;
}

static std::wstring SystemInfoText()
{
    std::wstring out;
    {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOEXW*);
        auto fn = (RtlGetVersionFn)GetProcAddress(ntdll, "RtlGetVersion");
        OSVERSIONINFOEXW os{};
        os.dwOSVersionInfoSize = sizeof(os);
        if (fn && fn(&os) == 0) {
            wchar_t buf[256];
            swprintf_s(buf, L"Windows %s (%lu.%lu.%lu)\r\n", os.szCSDVersion, os.dwMajorVersion, os.dwMinorVersion, os.dwBuildNumber);
            out += buf;
        }
    }
    {
        MEMORYSTATUSEX ms{}; ms.dwLength = sizeof(ms);
        if (GlobalMemoryStatusEx(&ms)) {
            wchar_t buf[256];
            swprintf_s(buf, L"Memory: %s KB total, %s KB free\r\n",
                       FormatThousands(ms.ullTotalPhys / 1024).c_str(), FormatThousands(ms.ullAvailPhys / 1024).c_str());
            out += buf;
        }
    }
    {
        HKEY hk = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_QUERY_VALUE, &hk) == ERROR_SUCCESS) {
            wchar_t buf[512]{};
            DWORD len = (DWORD)std::size(buf) * sizeof(wchar_t);
            if (RegQueryValueExW(hk, L"ProcessorNameString", nullptr, nullptr, (LPBYTE)buf, &len) == ERROR_SUCCESS)
                out += std::wstring(L"CPU: ") + buf + L"\r\n";
            RegCloseKey(hk);
        }
    }
    out += L"\r\nDrives:\r\n";
    DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(drives & (1u << i))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        ULARGE_INTEGER avail{}, tot{}, free64{};
        wchar_t label[256]{};
        GetVolumeInformationW(root, label, 256, nullptr, nullptr, nullptr, nullptr, 0);
        if (GetDiskFreeSpaceExW(root, &avail, &tot, &free64)) {
            wchar_t buf[512];
            swprintf_s(buf, L"%s [%s] %s k free of %s k\r\n", root, label,
                       FormatThousands(free64.QuadPart / 1024).c_str(), FormatThousands(tot.QuadPart / 1024).c_str());
            out += buf;
        }
    }
    return out;
}

static bool VolumeLabelInteractive()
{
    FilePanel& p = ActivePanel();
    std::wstring path = p.Path();
    if (path.size() < 2 || path[1] != L':') {
        TcMsg(g_main, L"Volume label can only be set for local drives.", L"Volume Label", { L"OK" });
        return false;
    }
    std::wstring root = path.substr(0, 3);
    wchar_t label[256]{};
    GetVolumeInformationW(root.c_str(), label, 256, nullptr, nullptr, nullptr, nullptr, 0);
    std::wstring val = label;
    std::wstring prompt = L"Volume label for drive " + root + L":";
    if (!TcInput(g_main, L"Volume Label", prompt.c_str(), val))
        return false;
    if (!SetVolumeLabelW(root.c_str(), val.c_str())) {
        TcMsg(g_main, L"Cannot set volume label (administrator rights required).", L"Volume Label", { L"OK" });
        return false;
    }
    p.Refresh();
    return true;
}

static void ShowNetworkConnections()
{
    HANDLE h = nullptr;
    DWORD type = RESOURCE_CONNECTED;
    NETRESOURCEW nr{};
    nr.dwType = RESOURCETYPE_ANY;
    if (WNetOpenEnumW(RESOURCE_GLOBALNET, type, 0, &nr, &h) != NO_ERROR) {
        TcMsg(g_main, L"No network connections.", L"Network Connections", { L"OK" });
        return;
    }
    std::wstring out;
    DWORD count = 0xFFFFFFFF;
    DWORD bytes = 16384;
    std::vector<char> buf(bytes);
    DWORD r = WNetEnumResourceW(h, &count, buf.data(), &bytes);
    if (r == NO_ERROR) {
        auto* res = (NETRESOURCEW*)buf.data();
        for (DWORD i = 0; i < count; ++i) {
            out += (res[i].lpRemoteName ? res[i].lpRemoteName : L"");
            out += L"   ";
            out += (res[i].lpProvider ? res[i].lpProvider : L"");
            out += L"\r\n";
            ++res;
        }
    }
    WNetCloseEnum(h);
    ShowTextDialog(g_main, L"Network Connections", out.empty() ? L"(none)" : out);
}

static bool DisconnectNetworkDriveInteractive()
{
    std::wstring drive = L"Z:";
    if (!TcInput(g_main, L"Disconnect Network Drives", L"Drive letter to disconnect (e.g. Z:):", drive))
        return false;
    std::wstring root = drive.substr(0, 2) + L"\\";
    DWORD r = WNetCancelConnection2W(root.c_str(), 0, TRUE);
    if (r != NO_ERROR) {
        wchar_t buf[128];
        swprintf_s(buf, L"Disconnect failed (error %lu)", (unsigned long)r);
        TcMsg(g_main, buf, L"Network", { L"OK" });
        return false;
    }
    return true;
}

static bool ShareCurrentInteractive(bool share)
{
    FilePanel& p = ActivePanel();
    std::wstring def = BaseNameOf(p.Path());
    std::wstring val = def;
    if (!TcInput(g_main, share ? L"Share Current Directory" : L"Unshare Directory",
                 (share ? L"Share name:" : L"Share name to remove:"), val))
        return false;
    if (!share) {
        NET_API_STATUS st = NetShareDel(nullptr, val.data(), 0);
        TcMsg(g_main, st == NERR_Success ? L"Share removed." : L"Cannot remove share.", L"Network", { L"OK" });
        return st == NERR_Success;
    }
    SHARE_INFO_2 si{};
    si.shi2_netname = val.data();
    si.shi2_type = STYPE_DISKTREE;
    si.shi2_remark = (LPWSTR)L"Shared by TCClone";
    si.shi2_permissions = 0;
    si.shi2_max_uses = -1;
    si.shi2_current_uses = 0;
    si.shi2_path = const_cast<wchar_t*>(p.Path().c_str());
    DWORD parmErr = 0;
    NET_API_STATUS st = NetShareAdd(nullptr, 2, (LPBYTE)&si, &parmErr);
    TcMsg(g_main, st == NERR_Success ? L"Directory shared." : L"Cannot share directory (administrator rights required).", L"Network", { L"OK" });
    return st == NERR_Success;
}

static void ShowAdminShares()
{
    LPBYTE buf = nullptr;
    DWORD entries = 0, total = 0, resume = 0;
    NET_API_STATUS st = NetShareEnum(nullptr, 2, &buf, 0xFFFFFFFF, &entries, &total, &resume);
    std::wstring out;
    if (st == NERR_Success && buf) {
        auto* arr = (SHARE_INFO_2*)buf;
        for (DWORD i = 0; i < entries; ++i) {
            out += arr[i].shi2_netname ? arr[i].shi2_netname : L"";
            out += L"\t";
            out += arr[i].shi2_path ? arr[i].shi2_path : L"";
            out += L"\r\n";
        }
        NetApiBufferFree(buf);
    }
    ShowTextDialog(g_main, L"Admin Shares", out.empty() ? L"(none / access denied)" : out);
}

static bool FtpConnectInteractive(bool isNew)
{
    (void)isNew;
    FilePanel& p = ActivePanel();
    if (p.IsFtp()) p.DisconnectFtp();
    FtpConnectOptions opts;
    opts.host = g_settings.ftpHost;
    opts.user = g_settings.ftpUser;
    opts.port = g_settings.ftpPort;
    opts.passive = g_settings.ftpPassive;
    opts.anonymous = g_settings.ftpAnonymous;
    opts.ssl = g_settings.ftpSsl;
    if (!ShowFtpConnectDialog(g_main, opts)) return false;
    g_settings.ftpHost = opts.host;
    g_settings.ftpUser = opts.user;
    g_settings.ftpPort = opts.port;
    g_settings.ftpPassive = opts.passive;
    g_settings.ftpAnonymous = opts.anonymous;
    g_settings.ftpSsl = opts.ssl;
    SaveSettingsNow();
    std::wstring err;
    bool ok = p.ConnectFtp(opts.host, opts.port, opts.user, opts.password, opts.passive, opts.ssl, err);
    RefreshFtpMenuState();
    if (!ok) TcMsg(g_main, L"FTP connection failed:\r\n" + err, L"FTP Connect", { L"OK" });
    return ok;
}

static bool FtpDownloadFromListInteractive()
{
    FilePanel& p = ActivePanel();
    if (p.Mode() != PanelMode::Normal && p.Mode() != PanelMode::Virtual) {
        TcMsg(g_main, L"Download target must be a local directory.", L"FTP Download From List", { L"OK" });
        return false;
    }
    std::wstring listPath;
    if (!TcInput(g_main, L"FTP Download From List", L"List file with ftp:// URLs (one per line):", listPath))
        return false;
    std::ifstream f(listPath, std::ios::binary);
    if (!f) { TcMsg(g_main, L"Cannot open list file!", L"FTP", { L"OK" }); return false; }
    std::vector<std::wstring> urls;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        int n = MultiByteToWideChar(CP_UTF8, 0, line.data(), (int)line.size(), nullptr, 0);
        std::wstring w(n, L'\0');
        if (n) MultiByteToWideChar(CP_UTF8, 0, line.data(), (int)line.size(), w.data(), n);
        if (w.rfind(L"ftp://", 0) == 0) urls.push_back(w);
    }
    OperationProgress prog;
    prog.Create(g_main, L"FTP Download From List");
    int okCount = 0;
    for (const auto& url : urls) {
        prog.SetText(url);
        prog.Pump();
        if (prog.Cancelled()) break;
        // parse ftp://[user[:pass]@]host[:port]/path
        std::wstring rest = url.substr(6);
        std::wstring user = L"anonymous", pass = L"user@tcclone.local", hostport, path = L"/";
        size_t at = rest.find(L'@');
        std::wstring hostpart = rest;
        if (at != std::wstring::npos) {
            std::wstring cred = rest.substr(0, at);
            hostpart = rest.substr(at + 1);
            size_t co = cred.find(L':');
            if (co != std::wstring::npos) { user = cred.substr(0, co); pass = cred.substr(co + 1); }
            else user = cred;
        }
        size_t slash = hostpart.find(L'/');
        hostport = slash == std::wstring::npos ? hostpart : hostpart.substr(0, slash);
        if (slash != std::wstring::npos) path = hostpart.substr(slash);
        int port = 21;
        size_t co = hostport.find(L':');
        if (co != std::wstring::npos) { port = _wtoi(hostport.substr(co + 1).c_str()); hostport = hostport.substr(0, co); }
        FtpSession sess;
        std::wstring err;
        if (!sess.Connect(hostport, port, user, pass, true, false, err)) continue;
        std::wstring fname = BaseNameOf(path);
        if (fname.empty()) fname = L"download";
        std::wstring dest = JoinPath(p.Path(), fname);
        if (sess.Download(path, dest, err)) ++okCount;
    }
    prog.Close();
    TcMsg(g_main, L"Downloaded " + std::to_wstring(okCount) + L" of " + std::to_wstring(urls.size()) + L" file(s).",
          L"FTP Download From List", { L"OK" });
    p.Refresh();
    return okCount > 0;
}

static void ToggleQuickView()
{
    g_quickViewOn = !g_quickViewOn;
    RefreshQuickView();
}

static void SwapPanels()
{
    struct Snap {
        std::wstring path;
        std::vector<std::wstring> tabs;
        int tab = 0;
        std::wstring filter;
        int view = 1, sort = 0;
        bool asc = true;
    };
    auto snap = [](FilePanel& p) {
        Snap s;
        s.path = p.Path();
        s.tabs = p.Tabs();
        s.tab = p.ActiveTab();
        s.filter = p.Filter();
        s.view = p.ViewMode();
        s.sort = p.SortColumn();
        s.asc = p.Ascending();
        return s;
    };
    Snap a = snap(g_panels[0]), b = snap(g_panels[1]);
    auto apply = [](FilePanel& p, const Snap& s) {
        if (p.Mode() == PanelMode::Normal || p.Mode() == PanelMode::Virtual)
            p.Navigate(s.path);
        p.SetTabs(s.tabs, s.tab);
        p.SetFilter(s.filter);
        p.SetViewMode(s.view);
    };
    apply(g_panels[0], b);
    apply(g_panels[1], a);
    UpdateCmdPath();
}

static bool HelpIndex()
{
    std::wstring chm = FindTcFile(L"TOTALCMD.CHM");
    if (!chm.empty()) {
        HINSTANCE r = ShellExecuteW(g_main, L"open", chm.c_str(), nullptr, nullptr, SW_SHOW);
        return (UINT_PTR)r > 32;
    }
    TcMsg(g_main, L"Total Commander help (TOTALCMD.CHM) not found next to the executable.", L"Help", { L"OK" });
    return false;
}

static bool HelpKeyboard()
{
    std::wstring txt = FindTcFile(L"KEYBOARD.TXT");
    if (!txt.empty()) {
        ShowEditor(g_main, txt);
        return true;
    }
    ShowTextDialog(g_main, L"Keyboard",
                   L"F1 Help\r\nF2 Rename (inline)\r\nF3 View\r\nF4 Edit\r\nF5 Copy\r\nF6 Rename/Move\r\n"
                   L"F7 New Folder\r\nF8 Delete\r\nF10 Menu\r\n"
                   L"Ctrl+F1 Brief, Ctrl+F2 Full, Ctrl+Shift+F1 Thumbnails\r\n"
                   L"Ctrl+F3..F7 Sort by Name/Ext/Date/Size/Unsorted\r\n"
                   L"Ctrl+F10 All files, Ctrl+F11 Programs, Ctrl+F12 Custom filter\r\n"
                   L"Ctrl+L Calculate occupied space, Ctrl+M Multi-Rename\r\n"
                   L"Ctrl+D Directory hotlist, Ctrl+T New tab, Ctrl+Q Quick view\r\n"
                   L"Ctrl+R Reread, Ctrl+U Swap panels\r\n"
                   L"Alt+F5 Pack, Alt+F7 Search, Alt+F9 Unpack, Alt+F10 CD Tree\r\n"
                   L"Alt+Left/Right Go back/forward\r\n"
                   L"Num+ Select group, Num- Unselect, Num* Invert, Space/Insert Mark\r\n");
    return true;
}

static bool ConfigInteractive()
{
    ConfigOptions opts;
    opts.dark = g_settings.darkMode;
    opts.fontHeight = g_settings.fontHeight;
    opts.showHidden = g_settings.showHidden;
    opts.confirmDelete = g_settings.confirmDelete;
    opts.confirmOverwrite = g_settings.confirmOverwrite;
    if (!ShowConfigDialog(g_main, opts)) return false;
    bool darkChanged = opts.dark != g_settings.darkMode;
    bool fontChanged = opts.fontHeight != g_settings.fontHeight;
    g_settings.fontHeight = opts.fontHeight;
    g_settings.confirmDelete = opts.confirmDelete;
    g_settings.confirmOverwrite = opts.confirmOverwrite;
    if (opts.showHidden != g_settings.showHidden) {
        g_settings.showHidden = opts.showHidden;
        for (int i = 0; i < 2; ++i) g_panels[i].SetShowHidden(opts.showHidden);
    }
    if (fontChanged) {
        InitFonts();
        for (int i = 0; i < 2; ++i) InvalidateRect(g_panels[i].Hwnd(), nullptr, FALSE);
        if (g_cmdEdit) SendMessageW(g_cmdEdit, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
        InvalidateRect(g_main, nullptr, FALSE);
    }
    if (darkChanged) ApplyThemeAndRefresh(opts.dark);
    SaveSettingsNow();
    return true;
}

static bool ButtonBarInteractive(bool vertical)
{
    std::wstring cur = vertical ? g_settings.buttonBar2File : g_settings.buttonBarFile;
    if (cur.empty())
        cur = FindTcFile(vertical ? L"VERTICAL.BAR" : L"DEFAULT.BAR");
    if (!ShowButtonBarDialog(g_main, vertical ? L"Button Bar 2 (Vertical)..." : L"Button Bar...", cur))
        return false;
    std::wstring use = cur;
    if (use.empty())
        use = FindTcFile(vertical ? L"VERTICAL.BAR" : L"DEFAULT.BAR");
    if (vertical) {
        g_settings.buttonBar2File = cur;
        g_vbar.Load(use);
    } else {
        g_settings.buttonBarFile = cur;
        g_bar.Load(use);
    }
    SaveSettingsNow();
    return true;
}

static void ExecuteMenuId(int id);

// ------------------------------------------------------------------ command dispatcher
static void ExecuteCommand(const std::wstring& rawCmd);

static void ExecuteCommand(const std::wstring& rawCmd)
{
    std::wstring lc = Lower(rawCmd);
    FilePanel& p = ActivePanel();
    auto contains = [&](const wchar_t* s) { return lc.find(s) != std::wstring::npos; };

    // panel-targeted view commands (Left/Right variants go to their panel)
    int targetIdx = g_active;
    if (contains(L"left")) targetIdx = 0;
    else if (contains(L"right")) targetIdx = 1;
    bool isViewCmd = contains(L"short") || contains(L"long") || contains(L"thumbs") || contains(L"comments") ||
                     contains(L"byname") || contains(L"byext") || contains(L"bysize") || contains(L"bydatetime") ||
                     contains(L"unsorted") || contains(L"negorder") || contains(L"allfiles") || contains(L"execs");
    if (isViewCmd) {
        g_panels[targetIdx].Command(rawCmd);
        if (targetIdx == g_active)
            g_bar.SetActiveCommand(ViewCmdFor(p.ViewMode()));
        return;
    }

    if (lc == L"cm_quit" || lc == L"cm_exit") { PostMessageW(g_main, WM_CLOSE, 0, 0); return; }
    if (contains(L"rereadsource")) { p.Refresh(); return; }
    if (contains(L"list") && (lc == L"cm_list" || contains(L"viewer"))) { p.ViewCursor(); return; }
    if (lc == L"cm_edit") { p.EditCursor(); return; }
    if (contains(L"copy") && contains(L"clipboard")) { CopyNamesToClipboard(contains(L"fullnames") || contains(L"withpath") ? 1 : 0); return; }
    if (contains(L"ftpconnect")) { FtpConnectInteractive(false); return; }
    if (contains(L"ftpnew")) { FtpConnectInteractive(true); return; }
    if (contains(L"packfiles")) { PackActive(); return; }
    if (contains(L"unpackfiles")) { UnpackActive(); return; }
    if (contains(L"searchfor")) { SearchInteractive(false); return; }
    if (contains(L"multirenamefiles")) { MultiRenameInteractive(); return; }
    if (contains(L"filesync")) { SyncInteractive(); return; }
    if (contains(L"exchangeselection")) { p.InvertSelection(); return; }
    if (contains(L"gotopreviousdir")) { p.HistoryBack(); return; }
    if (contains(L"gotonextdir")) { p.HistoryForward(); return; }
    if (contains(L"dirbranch")) { p.Command(rawCmd); return; }
    if (contains(L"switchseparatetree")) { p.Command(rawCmd); return; }
    if (contains(L"srctree") || contains(L"lefttree") || contains(L"righttree")) { p.Command(rawCmd); return; }
    if (contains(L"pathfocus")) { p.FocusPanel(); return; }
    if (lc == L"cm_copy" || lc == L"cm_copyfiles") { CopyActiveToOther(false); return; }
    if (lc == L"cm_renmov" || contains(L"renmov")) { RenameMoveInteractive(); return; }
    if (contains(L"mkdir")) { MkdirActive(); return; }
    if (contains(L"delete")) { DeleteActive(); return; }
    if (contains(L"comparecontent")) { CompareContentInteractive(); return; }
    if (contains(L"testarchive")) { TestActiveArchives(); return; }
    if (contains(L"setattrib")) { AttributesActive(); return; }
    if (contains(L"properties")) { PropertiesActive(); return; }
    if (contains(L"occupied") || contains(L"countdir")) { OccupiedActive(); return; }
    if (contains(L"editcomment")) { EditCommentActive(); return; }
    if (contains(L"splitfile")) {
        const FileEntry* e = p.CursorEntry();
        if (e && !e->dir && p.Mode() == PanelMode::Normal) SplitFileInteractive(g_main, e->full);
        return;
    }
    if (contains(L"combinefiles")) {
        const FileEntry* e = p.CursorEntry();
        if (e && !e->dir && p.Mode() == PanelMode::Normal) CombineFilesInteractive(g_main, e->full);
        return;
    }
    if (contains(L"encodefile")) {
        const FileEntry* e = p.CursorEntry();
        if (e && !e->dir && p.Mode() == PanelMode::Normal) { EncodeFileInteractive(g_main, e->full, false); p.Refresh(); }
        return;
    }
    if (contains(L"decodefile")) {
        const FileEntry* e = p.CursorEntry();
        if (e && !e->dir && p.Mode() == PanelMode::Normal) { EncodeFileInteractive(g_main, e->full, true); p.Refresh(); }
        return;
    }
    if (contains(L"createchecksum")) { CreateChecksumInteractive(g_main, p.SelectedPaths(), p.Path()); return; }
    if (contains(L"verifychecksum")) {
        const FileEntry* e = p.CursorEntry();
        if (e && p.Mode() == PanelMode::Normal) VerifyChecksumInteractive(g_main, e->full);
        return;
    }
    if (contains(L"renameonly")) { p.InlineRename(); return; }
    if (contains(L"quickview")) { ToggleQuickView(); return; }
    if (contains(L"newfoldertab")) { p.NewTab(); return; }
    if (contains(L"about")) { ShowAboutDialog(g_main); return; }
    // fallback: let the panel handle view/sort/history/misc commands
    p.Command(rawCmd);
}

static void ExecuteMenuId(int id)
{
    FilePanel& p = ActivePanel();
    FilePanel& o = OtherPanel();
    switch (id) {
    case 2: AttributesActive(); break;
    case 3: PackActive(); break;
    case 4: UnpackActive(); break;
    case 5: TestActiveArchives(); break;
    case 6: CompareContentInteractive(); break;
    case 7: {
        const FileEntry* e = p.CursorEntry();
        if (e && !e->dir) {
            std::wstring args = L"shell32.dll,OpenAs_RunDLL \"" + e->full + L"\"";
            ShellExecuteW(g_main, L"open", L"rundll32.exe", args.c_str(), p.Path().c_str(), SW_SHOWNORMAL);
        }
        break;
    }
    case 8: {
        std::wstring ext, prog;
        if (TcInput(g_main, L"Internal Associations", L"Extension (without dot, e.g. txt):", ext) && !ext.empty()) {
            auto it = g_settings.internalAssoc.find(Lower(ext));
            prog = it == g_settings.internalAssoc.end() ? L"" : it->second;
            if (TcInput(g_main, L"Internal Associations", L"Program (empty = remove):", prog)) {
                if (prog.empty()) g_settings.internalAssoc.erase(Lower(ext));
                else g_settings.internalAssoc[Lower(ext)] = prog;
                SaveSettingsNow();
            }
        }
        break;
    }
    case 9: PropertiesActive(); break;
    case 10: OccupiedActive(); break;
    case 11: MultiRenameInteractive(); break;
    case 12: EditCommentActive(); break;
    case 14: PrintActive(0); break;
    case 15: PrintActive(1); break;
    case 16: PrintActive(2); break;
    case 18: ExecuteCommand(L"cm_SplitFile"); break;
    case 19: ExecuteCommand(L"cm_CombineFiles"); break;
    case 20: ExecuteCommand(L"cm_EncodeFile"); break;
    case 21: ExecuteCommand(L"cm_DecodeFile"); break;
    case 22: CreateChecksumInteractive(g_main, p.SelectedPaths(), p.Path()); break;
    case 23: {
        const FileEntry* e = p.CursorEntry();
        if (e && p.Mode() == PanelMode::Normal) VerifyChecksumInteractive(g_main, e->full);
        break;
    }
    case 25: PostMessageW(g_main, WM_CLOSE, 0, 0); break;
    case 27: {
        std::wstring mask = L"*.*";
        if (TcInputMask(g_main, L"Select Group", mask)) p.SelectByMask(mask, true);
        break;
    }
    case 28: {
        std::wstring mask = L"*.*";
        if (TcInputMask(g_main, L"Unselect Group", mask)) p.SelectByMask(mask, false);
        break;
    }
    case 29: p.SelectAll(); break;
    case 30: p.ClearSelection(); break;
    case 31: p.InvertSelection(); break;
    case 64: p.SelectSameExtension(); break;
    case 33: p.SaveSelectionNames(); break;
    case 34: p.RestoreSelection(); break;
    case 35: {
        std::wstring path = JoinPath(p.Path(), L"selection.txt");
        if (TcInput(g_main, L"Save Selection To File", L"File name:", path)) {
            std::wstring content;
            for (const auto& s : p.SelectedPaths()) content += s + L"\r\n";
            HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                DWORD put = 0;
                WriteFile(h, content.data(), (DWORD)(content.size() * sizeof(wchar_t)), &put, nullptr);
                CloseHandle(h);
                // rewrite as ANSI for plain-text compatibility
                h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
                if (h != INVALID_HANDLE_VALUE) {
                    int n = WideCharToMultiByte(CP_ACP, 0, content.c_str(), (int)content.size(), nullptr, 0, nullptr, nullptr);
                    std::string bytes(n, '\0');
                    if (n) WideCharToMultiByte(CP_ACP, 0, content.c_str(), (int)content.size(), bytes.data(), n, nullptr, nullptr);
                    WriteFile(h, bytes.data(), (DWORD)bytes.size(), &put, nullptr);
                    CloseHandle(h);
                }
            }
        }
        break;
    }
    case 36: {
        std::wstring path = JoinPath(p.Path(), L"selection.txt");
        if (TcInput(g_main, L"Load Selection From File", L"File name:", path)) {
            std::ifstream f(path, std::ios::binary);
            std::vector<std::wstring> names;
            std::string line;
            while (std::getline(f, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                int n = MultiByteToWideChar(CP_ACP, 0, line.data(), (int)line.size(), nullptr, 0);
                std::wstring w(n, L'\0');
                if (n) MultiByteToWideChar(CP_ACP, 0, line.data(), (int)line.size(), w.data(), n);
                names.push_back(w);
            }
            p.MarkByFullPaths(names, true);
        }
        break;
    }
    case 38: CopyNamesToClipboard(0); break;
    case 39: CopyNamesToClipboard(1); break;
    case 40: CopyNamesToClipboard(2); break;
    case 41: CopyNamesToClipboard(3); break;
    case 43: CompareDirectories(false); break;
    case 44: CompareDirectories(true); break;
    case 46: CdTreeInteractive(); break;
    case 47: SearchInteractive(false); break;
    case 48: SearchInteractive(true); break;
    case 49: VolumeLabelInteractive(); break;
    case 50: ShowTextDialog(g_main, L"System Information", SystemInfoText()); break;
    case 51: SyncInteractive(); break;
    case 52: HotlistInteractive(); break;
    case 53: p.HistoryBack(); break;
    case 55: {
        std::wstring params = L"/k cd /d \"" + p.Path() + L"\"";
        ShellExecuteW(g_main, L"open", L"cmd.exe", params.c_str(), p.Path().c_str(), SW_SHOWNORMAL);
        break;
    }
    case 57: p.SetBranchView(p.Mode() != PanelMode::Virtual); break;
    case 58: {
        wchar_t desk[MAX_PATH * 2]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desk)))
            p.Navigate(desk);
        break;
    }
    case 59: ShowTextDialog(g_main, L"Background Transfer Manager", L"No background transfers.\r\n(TCClone executes file transfers synchronously; progress dialogs can be cancelled.)"); break;
    case 61: SwapPanels(); break;
    case 62:
        if ((p.Mode() == PanelMode::Normal || p.Mode() == PanelMode::Virtual) &&
            (o.Mode() == PanelMode::Normal || o.Mode() == PanelMode::Virtual))
            o.Navigate(p.Path());
        else
            TcMsg(g_main, L"Target=Source is only supported for local directories.", L"Total Commander", { L"OK" });
        break;
    case 65: ShowNetworkConnections(); break;
    case 66: DisconnectNetworkDriveInteractive(); break;
    case 67: ShareCurrentInteractive(true); break;
    case 68: ShareCurrentInteractive(false); break;
    case 69: ShowAdminShares(); break;
    case 71: FtpConnectInteractive(false); break;
    case 72: FtpConnectInteractive(true); break;
    case 73:
        if (p.IsFtp()) { p.DisconnectFtp(); RefreshFtpMenuState(); }
        break;
    case 74: {
        bool v = !g_settings.showHidden;
        g_settings.showHidden = v;
        for (int i = 0; i < 2; ++i) g_panels[i].SetShowHidden(v);
        SaveSettingsNow();
        break;
    }
    case 75: FtpDownloadFromListInteractive(); break;
    case 76: TcMsg(g_main, L"Direct cable (PORT) connections are not supported.\r\nPlease use FTP Connect instead.", L"P&ORT Connection", { L"OK" }); break;
    case 78: p.SetViewMode(0); g_bar.SetActiveCommand(L"cm_SrcShort"); break;
    case 79: p.SetViewMode(1); g_bar.SetActiveCommand(L"cm_SrcLong"); break;
    case 80: p.SetViewMode(3); g_bar.SetActiveCommand(L"cm_SrcComments"); break;
    case 81: {
        std::wstring cols = SettingString(L"CustomColumns", L"Columns", L"Name Ext Size Date Attr Comment");
        if (TcInput(g_main, L"Custom Columns Mode", L"Visible columns (space separated):", cols)) {
            WriteSettingString(L"CustomColumns", L"Columns", cols);
            p.SetViewMode(3);
        }
        break;
    }
    case 82: TcMsg(g_main, L"Custom view modes are stored per directory in tcclone.ini [CustomViews].", L"Custom View Modes", { L"OK" }); break;
    case 83: p.SetTreeView(p.Mode() != PanelMode::Virtual); break;
    case 84: p.SetTreeView(p.Mode() != PanelMode::Virtual); break;
    case 85: p.SetTreeView(false); o.SetTreeView(false); break;
    case 86: p.SetTreeView(true); break;
    case 87: p.SetTreeView(true); o.SetTreeView(true); break;
    case 88: p.SetViewMode(2); g_bar.SetActiveCommand(L"cm_SrcThumbs"); break;
    case 89: ToggleQuickView(); break;
    case 90:
        g_verticalPanels = !g_verticalPanels;
        g_settings.verticalPanels = g_verticalPanels;
        LayoutMain(g_main);
        SaveSettingsNow();
        break;
    case 91: p.NewTab(); break;
    case 93: g_lastFilter = L"*.*"; p.SetFilter(L"*.*"); break;
    case 94: g_lastFilter = L"*.exe;*.com;*.bat;*.cmd"; p.SetFilter(g_lastFilter); break;
    case 95: p.SetFilter(g_lastFilter); break;
    case 128: {
        std::wstring mask = p.Filter();
        if (TcInputMask(g_main, L"Custom Filter", mask)) {
            g_lastFilter = mask;
            p.SetFilter(mask);
        }
        break;
    }
    case 96:
        g_onlySelected[g_active] = !g_onlySelected[g_active];
        p.SetOnlySelected(g_onlySelected[g_active]);
        break;
    case 98: p.SetSortColumn(0); break;
    case 99: p.SetSortColumn(1); break;
    case 100: p.SetSortColumn(3); break;
    case 101: p.SetSortColumn(2); break;
    case 102: p.SetSortColumn(-1); break;
    case 104: p.ToggleReverseOrder(); break;
    case 106: p.Refresh(); break;
    case 108: ConfigInteractive(); break;
    case 109: ButtonBarInteractive(false); break;
    case 110: ButtonBarInteractive(true); break;
    case 111: {
        SaveSettingsNow();
        std::wstring ini = SettingsPath();
        HINSTANCE r = ShellExecuteW(g_main, L"edit", ini.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if ((UINT_PTR)r <= 32) ShowEditor(g_main, ini);
        break;
    }
    case 112: ApplyThemeAndRefresh(!g_settings.darkMode); break;
    case 113: {
        RECT rc{};
        GetWindowRect(g_main, &rc);
        g_settings.windowRect = rc;
        g_settings.hasWindowRect = true;
        SaveSettingsNow();
        break;
    }
    case 114: SaveSettingsNow(); break;
    case 125: TcMsg(g_main, L"Custom columns are configured in tcclone.ini [CustomColumns].", L"Configure custom columns", { L"OK" }); break;
    case 126: p.SetViewMode(1); p.SetFilter(L"*.*"); p.SetSortColumn(0); break;
    case 129: {
        std::wstring name = SettingString(L"CustomViews", L"Name", L"<default>");
        if (TcInput(g_main, L"Configure view modes", L"View mode name:", name))
            WriteSettingString(L"CustomViews", L"Name", name);
        break;
    }
    case 130: {
        std::wstring f = g_settings.startMenuFile;
        if (TcInput(g_main, L"Change Start Menu", L"Start menu file (.mnu):", f)) {
            g_settings.startMenuFile = f;
            SaveSettingsNow();
        }
        break;
    }
    case 131: {
        std::wstring f = g_settings.mainMenuFile;
        if (TcInput(g_main, L"Change Main Menu", L"Main menu file (.mnu):", f)) {
            g_settings.mainMenuFile = f;
            SaveSettingsNow();
        }
        break;
    }
    case 117: HelpIndex(); break;
    case 118: HelpKeyboard(); break;
    case 119: TcMsg(g_main, L"TCClone is a free, open reimplementation of the Total Commander 11.58.1 user interface.\r\nNo registration is required.", L"Registration Info", { L"OK" }); break;
    case 120: ShellExecuteW(g_main, L"open", L"https://www.ghisler.com/", nullptr, nullptr, SW_SHOWNORMAL); break;
    case 121: ShellExecuteW(g_main, L"open", L"https://www.ghisler.com/", nullptr, nullptr, SW_SHOWNORMAL); break;
    case 123: ShowAboutDialog(g_main); break;
    default:
        break;
    }
    (void)o;
}

// ------------------------------------------------------------------ context menu / drop
static void ShowContextMenu(int panelIdx, int row, POINT screenPt)
{
    FilePanel& p = g_panels[panelIdx];
    bool hasEntry = row >= 0 && row < (int)p.Entries().size();
    HMENU m = CreatePopupMenu();
    auto add = [&](int id, const wchar_t* t) { AppendMenuW(m, MF_STRING, id, t); };
    if (hasEntry) {
        add(20001, L"&View\tF3");
        add(20002, L"&Edit\tF4");
        AppendMenuW(m, MF_SEPARATOR, 0, L"");
        add(20003, L"&Copy...\tF5");
        add(20004, L"Ren&ame...\tF6");
        add(20005, L"&Move...\tF6");
        add(20006, L"&Delete\tF8");
        AppendMenuW(m, MF_SEPARATOR, 0, L"");
        add(20007, L"&Properties\tAlt+Enter");
        add(20008, L"Prin&t");
        add(20009, L"Create &Shortcut");
        AppendMenuW(m, MF_SEPARATOR, 0, L"");
        add(20010, L"Copy Names To Clipboard");
        add(20011, L"Copy Names With Path To Clipboard");
        add(20012, L"Change &Attributes...");
        AppendMenuW(m, MF_SEPARATOR, 0, L"");
        add(20013, L"Open &With...");
        add(20014, L"&Pack...\tAlt+F5");
        add(20015, L"&Unpack...\tAlt+F9");
    } else {
        add(20020, L"&Refresh\tCtrl+R");
        add(20021, L"&New Folder\tF7");
        add(20022, L"Calculate &Occupied Space...\tCtrl+L");
    }
    SetForegroundWindow(g_main);
    int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, screenPt.x, screenPt.y, 0, g_main, nullptr);
    DestroyMenu(m);
    if (!cmd) return;
    if (panelIdx != g_active) SetActivePanel(panelIdx);
    switch (cmd) {
    case 20001: p.ViewCursor(); break;
    case 20002: p.EditCursor(); break;
    case 20003: CopyActiveToOther(false); break;
    case 20004: p.InlineRename(); break;
    case 20005: RenameMoveInteractive(); break;
    case 20006: DeleteActive(); break;
    case 20007: PropertiesActive(); break;
    case 20008: {
        const FileEntry* e = p.CursorEntry();
        if (e && p.Mode() == PanelMode::Normal)
            PrintActive(0);
        break;
    }
    case 20009: {
        const FileEntry* e = p.CursorEntry();
        if (e && p.Mode() == PanelMode::Normal) {
            IShellLinkW* link = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&link)) && link) {
                link->SetPath(e->full.c_str());
                link->SetWorkingDirectory(p.Path().c_str());
                IPersistFile* pf = nullptr;
                if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, (void**)&pf)) && pf) {
                    std::wstring lnk = JoinPath(p.Path(), e->name + L".lnk");
                    pf->Save(lnk.c_str(), TRUE);
                    pf->Release();
                }
                link->Release();
                p.Refresh();
            }
        }
        break;
    }
    case 20010: CopyNamesToClipboard(0); break;
    case 20011: CopyNamesToClipboard(1); break;
    case 20012: AttributesActive(); break;
    case 20013: {
        const FileEntry* e = p.CursorEntry();
        if (e) {
            std::wstring args = L"shell32.dll,OpenAs_RunDLL \"" + e->full + L"\"";
            ShellExecuteW(g_main, L"open", L"rundll32.exe", args.c_str(), p.Path().c_str(), SW_SHOWNORMAL);
        }
        break;
    }
    case 20014: PackActive(); break;
    case 20015: UnpackActive(); break;
    case 20020: p.Refresh(); break;
    case 20021: MkdirActive(); break;
    case 20022: OccupiedActive(); break;
    default: break;
    }
}

static void HandleDrop(DropPayload* payload)
{
    if (!payload) return;
    FilePanel& dst = g_panels[payload->panelIndex];
    SetActivePanel(payload->panelIndex);
    if (dst.Mode() == PanelMode::Normal || dst.Mode() == PanelMode::Virtual) {
        CopyOrMoveFiles(g_main, payload->paths, dst.Path(), false);
        dst.Refresh();
    } else if (dst.Mode() == PanelMode::Archive) {
        std::vector<TransferItem> items;
        for (const auto& path : payload->paths) {
            bool dir = IsDirLocal(path);
            items.push_back({ path, BaseNameOf(path), dir });
            if (dir) {
                std::vector<TransferItem> sub;
                CollectItemsFromLocalTree(path, BaseNameOf(path), sub);
                items.insert(items.end(), sub.begin(), sub.end());
            }
        }
        ExecuteTransfer(dst, items, L"");
        dst.Refresh();
    } else if (dst.Mode() == PanelMode::Ftp || dst.Mode() == PanelMode::Wfx) {
        std::vector<TransferItem> items;
        for (const auto& path : payload->paths)
            items.push_back({ path, BaseNameOf(path), IsDirLocal(path) });
        ExecuteTransfer(dst, items, L"");
        dst.Refresh();
    }
    delete payload;
}

// ------------------------------------------------------------------ command line / key bar
static LRESULT CALLBACK EditSubclass(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref)
{
    (void)ref;
    switch (msg) {
    case WM_KEYDOWN:
        if (wp == VK_RETURN) {
            wchar_t buf[1024]{};
            GetWindowTextW(hwnd, buf, 1024);
            std::wstring text = buf;
            if (!text.empty()) {
                if (Lower(text).rfind(L"cm_", 0) == 0) {
                    ExecuteCommand(text);
                    SetWindowTextW(hwnd, L"");
                    return 0;
                }
                wchar_t full[MAX_PATH * 2]{};
                if (GetFullPathNameW(text.c_str(), (DWORD)std::size(full), full, nullptr)) {
                    DWORD a = GetFileAttributesW(full);
                    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) {
                        ActivePanel().Navigate(full);
                    } else if (a != INVALID_FILE_ATTRIBUTES && ZipIsArchive(full)) {
                        ActivePanel().EnterArchiveFile(full, L"", nullptr);
                    } else if (a != INVALID_FILE_ATTRIBUTES) {
                        if (WcxPlugin* plug = g_plugins.FindWcx(full))
                            ActivePanel().EnterArchiveFile(full, L"", plug);
                        else
                            ShellExecuteW(g_main, L"open", text.c_str(), nullptr, ActivePanel().Path().c_str(), SW_SHOWNORMAL);
                    } else if (IsDirLocal(text)) {
                        ActivePanel().Navigate(text);
                    } else {
                        ShellExecuteW(g_main, L"open", text.c_str(), nullptr, ActivePanel().Path().c_str(), SW_SHOWNORMAL);
                    }
                }
            }
            return 0;
        }
        if (wp == VK_ESCAPE) {
            SetWindowTextW(hwnd, L"");
            ActivePanel().FocusPanel();
            return 0;
        }
        break;
    case WM_SETFOCUS:
        g_cmdFocused = true;
        InvalidateRect(GetParent(hwnd), nullptr, FALSE);
        break;
    case WM_KILLFOCUS:
        g_cmdFocused = false;
        InvalidateRect(GetParent(hwnd), nullptr, FALSE);
        break;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

static void PaintCmdLine(HWND hwnd)
{
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc{};
    GetClientRect(hwnd, &rc);
    FillRectClr(dc, rc, tc::kFace);
    int pathW = std::max<int>(S(120), (int)rc.right / 3);
    int comboX = pathW + S(4);
    RECT pathR{ 0, 0, pathW - S(6), rc.bottom };
    wchar_t pathText[1024]{};
    GetWindowTextW(hwnd, pathText, 1024);
    DrawTextClr(dc, pathText, pathR, g_fontUI, tc::kText, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    RECT combo{ comboX, S(3), rc.right - 2, rc.bottom - S(3) };
    FillRectClr(dc, combo, tc::kWhite);
    FrameRectClr(dc, combo, g_cmdFocused ? tc::kAccent : tc::kBorder);
    POINT tri[4] = {
        { combo.right - S(14), combo.top + S(8) },
        { combo.right - S(6), combo.top + S(8) },
        { combo.right - S(10), combo.top + S(13) },
        { combo.right - S(14), combo.top + S(8) }
    };
    HBRUSH oldBr = (HBRUSH)SelectObject(dc, GetStockObject(BLACK_BRUSH));
    Polygon(dc, tri, 3);
    SelectObject(dc, oldBr);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK CmdProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: PaintCmdLine(hwnd); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        int pathW = std::max<int>(S(120), (int)rc.right / 3);
        int comboX = pathW + S(4);
        int editW = (rc.right - 2) - (comboX + S(3)) - S(23);
        if (g_cmdEdit) MoveWindow(g_cmdEdit, comboX + S(3), S(6), std::max<int>(10, editW), S(17), TRUE);
        return 0;
    }
    case WM_SETFOCUS: if (g_cmdEdit) SetFocus(g_cmdEdit); return 0;
    case WM_LBUTTONDOWN: if (g_cmdEdit) SetFocus(g_cmdEdit); return 0;
    case WM_COMMAND:
        if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS)
            InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static const wchar_t* kKeyLabels[7] = {
    L"F3 View", L"F4 Edit", L"F5 Copy", L"F6 Move", L"F7 NewFolder", L"F8 Delete", L"Alt+F4 Exit"
};

static LRESULT CALLBACK KeyProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        FillRectClr(dc, rc, tc::kFace);
        int cw = rc.right / 7;
        for (int i = 0; i < 7; ++i) {
            RECT cell{ i * cw, 0, (i == 6 ? rc.right : (i + 1) * cw), rc.bottom };
            if (i > 0) {
                RECT sep{ cell.left, S(4), cell.left + 1, rc.bottom - S(4) };
                FillRectClr(dc, sep, tc::kBorderMid);
            }
            DrawTextClr(dc, kKeyLabels[i], cell, g_fontUI, tc::kText, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        RECT rc{};
        GetClientRect(hwnd, &rc);
        int idx = std::min<int>(6, pt.x / std::max<int>(1, rc.right / 7));
        // TC function buttons execute their F-key command
        ExecuteCommand(idx == 0 ? L"cm_List" : idx == 1 ? L"cm_Edit" : idx == 2 ? L"cm_Copy" :
                       idx == 3 ? L"cm_RenMov" : idx == 4 ? L"cm_MkDir" : idx == 5 ? L"cm_Delete" : L"cm_Exit");
        return 0;
    }
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK SplitterProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        FillRectClr(dc, rc, tc::kFace);
        RECT line{ rc.right - 1, 0, rc.right, rc.bottom };
        FillRectClr(dc, line, tc::kBorderMid);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, g_verticalPanels ? IDC_SIZENS : IDC_SIZEWE));
        return TRUE;
    case WM_LBUTTONDOWN:
        g_draggingSplit = true;
        SetCapture(hwnd);
        return 0;
    case WM_MOUSEMOVE:
        if (g_draggingSplit) {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ClientToScreen(hwnd, &pt);
            ScreenToClient(g_main, &pt);
            if (!g_verticalPanels) {
                g_leftW = pt.x;
                LayoutMain(g_main);
            } else {
                // vertical: adjust via leftW reuse as top height fraction is not tracked; ignore drag
                LayoutMain(g_main);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_draggingSplit) {
            g_draggingSplit = false;
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        g_draggingSplit = false;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ------------------------------------------------------------------ hotkeys
static bool HandleHotkey(WPARAM vk)
{
    HWND focus = GetFocus();
    bool panelFocus = focus == g_panels[0].Hwnd() || focus == g_panels[1].Hwnd();
    bool mainFocus = focus == g_main;
    if (vk == VK_F1) { ExecuteMenuId(117); return true; }
    if (!panelFocus && !mainFocus) return false;

    bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    FilePanel& p = ActivePanel();

    if (alt && !ctrl) {
        if (vk == VK_F5) { PackActive(); return true; }
        if (vk == VK_F9) {
            if (shift) TestActiveArchives(); else UnpackActive();
            return true;
        }
        if (vk == VK_F7) { SearchInteractive(shift); return true; }
        if (vk == VK_F10) { CdTreeInteractive(); return true; }
        if (vk == VK_RETURN) { PropertiesActive(); return true; }
        if (vk == VK_LEFT) { p.HistoryBack(); return true; }
        if (vk == VK_RIGHT) { p.HistoryForward(); return true; }
        return false;
    }
    if (!ctrl && !alt && !shift) {
        switch (vk) {
        case VK_F3: p.ViewCursor(); return true;
        case VK_F4: p.EditCursor(); return true;
        case VK_F5: CopyActiveToOther(false); return true;
        case VK_F6: RenameMoveInteractive(); return true;
        case VK_F7: MkdirActive(); return true;
        case VK_F8: DeleteActive(); return true;
        }
        return false;
    }
    if (ctrl && !alt) {
        if (shift) {
            switch (vk) {
            case VK_F1: p.SetViewMode(2); g_bar.SetActiveCommand(L"cm_SrcThumbs"); return true;
            case VK_F2: p.SetViewMode(3); return true;
            case VK_F8: p.SetTreeView(p.Mode() != PanelMode::Virtual); return true;
            case 'F': if (p.IsFtp()) { p.DisconnectFtp(); RefreshFtpMenuState(); } return true;
            }
            return false;
        }
        switch (vk) {
        case VK_F1: p.SetViewMode(0); g_bar.SetActiveCommand(L"cm_SrcShort"); return true;
        case VK_F2: p.SetViewMode(1); g_bar.SetActiveCommand(L"cm_SrcLong"); return true;
        case VK_F3: p.SetSortColumn(0); return true;
        case VK_F4: p.SetSortColumn(1); return true;
        case VK_F5: p.SetSortColumn(3); return true;
        case VK_F6: p.SetSortColumn(2); return true;
        case VK_F7: p.SetSortColumn(-1); return true;
        case VK_F8: p.SetTreeView(p.Mode() != PanelMode::Virtual); return true;
        case VK_F9: PrintActive(2); return true;
        case VK_F10: p.SetFilter(L"*.*"); return true;
        case VK_F11: p.SetFilter(L"*.exe;*.com;*.bat;*.cmd"); return true;
        case VK_F12: {
            std::wstring mask = p.Filter();
            if (TcInputMask(g_main, L"Custom Filter", mask)) p.SetFilter(mask);
            return true;
        }
        case 'L': OccupiedActive(); return true;
        case 'M': MultiRenameInteractive(); return true;
        case 'Z': EditCommentActive(); return true;
        case 'D': HotlistInteractive(); return true;
        case 'T': p.NewTab(); return true;
        case 'Q': ToggleQuickView(); return true;
        case 'R': p.Refresh(); return true;
        case 'U': SwapPanels(); return true;
        case 'F': FtpConnectInteractive(false); return true;
        case 'N': FtpConnectInteractive(true); return true;
        case 'A': p.SelectAll(); return true;
        }
        return false;
    }
    if (shift && !ctrl && !alt) {
        if (vk == VK_F1) { ExecuteMenuId(81); return true; }
        if (vk == VK_F2) { CompareDirectories(false); return true; }
    }
    return false;
}

// ------------------------------------------------------------------ main window
static LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE: {
        g_main = hwnd;
        g_dpi = GetDpiForWindow(hwnd);
        if (!g_dpi) g_dpi = 96;
        tc::ApplyTheme(g_settings.darkMode);
        InitFonts();
        g_icons.SetDark(g_settings.darkMode);
        g_verticalPanels = g_settings.verticalPanels;
        g_leftW = g_settings.leftW > 0 ? g_settings.leftW : 528;

        HICON hIconBig = LoadAppIcon(32), hIconSmall = LoadAppIcon(16);
        if (hIconBig) SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIconBig);
        if (hIconSmall) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIconSmall);

        HMENU menu = BuildMenu();
        SetMenu(hwnd, menu);
        DrawMenuBar(hwnd);

        auto findData = [](const wchar_t* name) -> std::wstring { return FindTcFile(name); };

        g_bar.Create(hwnd, false);
        g_bar.SetNotify([](const std::wstring& cmd) { ExecuteCommand(cmd); });
        std::wstring barFile = !g_settings.buttonBarFile.empty() ? g_settings.buttonBarFile : findData(L"default.bar");
        if (barFile.empty()) barFile = findData(L"DEFAULT.BAR");
        g_bar.Load(barFile);

        g_vbar.Create(hwnd, true);
        g_vbar.SetNotify([](const std::wstring& cmd) { ExecuteCommand(cmd); });
        std::wstring vbarFile = !g_settings.buttonBar2File.empty() ? g_settings.buttonBar2File : findData(L"vertical.bar");
        if (vbarFile.empty()) vbarFile = findData(L"VERTICAL.BAR");
        g_vbar.Load(vbarFile);

        g_panels[0].Create(hwnd, 0);
        g_panels[1].Create(hwnd, 1);

        bool ownIni = GetFileAttributesW(SettingsPath().c_str()) != INVALID_FILE_ATTRIBUTES;
        std::wstring wincmd = FindTcFile(L"wincmd.ini");
        auto readWincmdPath = [&](const wchar_t* section, const wchar_t* def) -> std::wstring {
            if (wincmd.empty()) return def;
            wchar_t buf[MAX_PATH * 2]{};
            GetPrivateProfileStringW(section, L"path", def, buf, (DWORD)std::size(buf), wincmd.c_str());
            wchar_t expanded[MAX_PATH * 2]{};
            ExpandEnvironmentStringsW(buf, expanded, (DWORD)std::size(expanded));
            return expanded[0] ? expanded : def;
        };
        std::wstring leftPath = ownIni ? g_settings.leftPath : readWincmdPath(L"left", L"C:\\");
        std::wstring rightPath = ownIni ? g_settings.rightPath : readWincmdPath(L"right", L"D:\\");

        for (int i = 0; i < 2; ++i) {
            FilePanel& p = g_panels[i];
            p.SetFilter(i == 0 ? (ownIni ? g_settings.leftFilter : L"*.*") : (ownIni ? g_settings.rightFilter : L"*.*"));
            p.SetViewMode(i == 0 ? g_settings.leftView : g_settings.rightView);
            // sort column via repeated toggles is fragile; set through Command-like direct field using SetSortColumn semantics:
            int sc = i == 0 ? g_settings.leftSort : g_settings.rightSort;
            bool asc = i == 0 ? g_settings.leftAsc : g_settings.rightAsc;
            if (sc >= 0) {
                // SetSortColumn toggles when same; ensure starting state: call twice if needed is messy.
                // Panels start at sort 0 ascending; only adjust when different.
                if (sc != p.SortColumn())
                    p.SetSortColumn(sc);
                if (p.Ascending() != asc)
                    p.ToggleReverseOrder();
            } else {
                p.SetSortColumn(-1);
            }
            p.Navigate(i == 0 ? leftPath : rightPath);
            if (ownIni) {
                if (i == 0 && !g_settings.leftTabs.empty())
                    p.SetTabs(g_settings.leftTabs, g_settings.leftTab);
                if (i == 1 && !g_settings.rightTabs.empty())
                    p.SetTabs(g_settings.rightTabs, g_settings.rightTab);
            }
        }

        g_plugins.LoadAll(hwnd);

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = CmdProc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
        wc.lpszClassName = L"TCCloneCmdLine";
        RegisterClassExW(&wc);
        g_cmdline = CreateWindowExW(0, L"TCCloneCmdLine", nullptr,
            WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd, nullptr, g_hInst, nullptr);
        g_cmdEdit = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_LEFT,
            0, 0, 10, 17, g_cmdline, (HMENU)100, g_hInst, nullptr);
        SendMessageW(g_cmdEdit, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
        SetWindowSubclass(g_cmdEdit, EditSubclass, 1, (DWORD_PTR)&g_cmdline);

        wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = KeyProc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"TCCloneKeyBar";
        RegisterClassExW(&wc);
        g_keybar = CreateWindowExW(0, L"TCCloneKeyBar", nullptr,
            WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd, nullptr, g_hInst, nullptr);

        wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = SplitterProc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_SIZEWE);
        wc.lpszClassName = L"TCCloneSplitter";
        RegisterClassExW(&wc);
        g_splitter = CreateWindowExW(0, L"TCCloneSplitter", nullptr,
            WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd, nullptr, g_hInst, nullptr);

        SetActivePanel(0);
        UpdateCmdPath();
        RefreshFtpMenuState();
        LayoutMain(hwnd);
        return 0;
    }
    case WM_SIZE:
        LayoutMain(hwnd);
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        mmi->ptMinTrackSize.x = S(700);
        mmi->ptMinTrackSize.y = S(480);
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        FillRectClr((HDC)wp, rc, tc::kWhite);
        return 1;
    }
    case WM_MEASUREITEM: {
        auto* mis = reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
        if (mis->CtlType != ODT_MENU) break;
        auto* d = reinterpret_cast<const MenuDef*>(mis->itemData);
        if (!d) break;
        HDC dc = GetDC(hwnd);
        std::wstring full = d->text;
        std::wstring name = full, shortcut;
        size_t tab = full.find(L'\t');
        if (tab != std::wstring::npos) { name = full.substr(0, tab); shortcut = full.substr(tab + 1); }
        SIZE ns = MeasureText(dc, name, g_fontUI);
        SIZE ss = shortcut.empty() ? SIZE{} : MeasureText(dc, shortcut, g_fontUI);
        int idx = (int)(d - kMenu);
        bool hasChild = (idx + 1 < kMenuCount && kMenu[idx + 1].parent == idx);
        int w = S(24) + ns.cx + S(14);
        if (!shortcut.empty()) w += S(18) + ss.cx;
        if (hasChild) w += S(16);
        if (d->id == 13) w = std::max<int>(w, S(495));
        ReleaseDC(hwnd, dc);
        mis->itemWidth = w;
        mis->itemHeight = S(20);
        return TRUE;
    }
    case WM_DRAWITEM: {
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (dis->CtlType != ODT_MENU) break;
        auto* d = reinterpret_cast<const MenuDef*>(dis->itemData);
        if (!d) break;
        RECT rc = dis->rcItem;
        bool selected = (dis->itemState & ODS_SELECTED) != 0;
        bool disabled = (dis->itemState & ODS_DISABLED) != 0;
        FillRectClr(dis->hDC, rc, selected ? tc::kAccent : tc::kFace);
        COLORREF fg = selected ? RGB(255, 255, 255) : (disabled ? tc::kTextDisabled : tc::kText);

        if (dis->itemState & ODS_CHECKED) {
            RECT cr{ rc.left + S(4), rc.top, rc.left + S(22), rc.bottom };
            DrawTextClr(dis->hDC, L"\u2713", cr, g_fontUI, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        } else {
            bool radioActive = false;
            if ((d->flags & MenuFlags::RADIOCHECK) && !selected) {
                int view = g_panels[g_active].ViewMode();
                int sort = g_panels[g_active].SortColumn();
                bool allFiles = (g_panels[g_active].Filter() == L"*.*");
                switch (d->id) {
                case 78: radioActive = (view == 0); break;
                case 79: radioActive = (view == 1); break;
                case 88: radioActive = (view == 2); break;
                case 80: radioActive = (view == 3); break;
                case 93: radioActive = allFiles; break;
                case 94: radioActive = (g_panels[g_active].Filter() == L"*.exe;*.com;*.bat;*.cmd"); break;
                case 98: radioActive = (sort == 0); break;
                case 99: radioActive = (sort == 1); break;
                case 100: radioActive = (sort == 3); break;
                case 101: radioActive = (sort == 2); break;
                case 102: radioActive = (sort < 0); break;
                default: break;
                }
            }
            if (radioActive) {
                // light blue square behind the icon (TC radio indication)
                HBRUSH br = CreateSolidBrush(tc::kHot);
                HPEN pen = CreatePen(PS_NULL, 0, RGB(0, 0, 0));
                HBRUSH oldBr = (HBRUSH)SelectObject(dis->hDC, br);
                HPEN oldPen = (HPEN)SelectObject(dis->hDC, pen);
                RoundRect(dis->hDC, rc.left + S(6), rc.top + S(1), rc.left + S(25), rc.top + S(20), S(4), S(4));
                SelectObject(dis->hDC, oldBr);
                SelectObject(dis->hDC, oldPen);
                DeleteObject(br);
                DeleteObject(pen);
            }
            int iconIndex = MenuIconFor(*d);
            if (iconIndex >= 0) {
                HICON icon = g_icons.Get(iconIndex, 16);
                if (icon) DrawIconEx(dis->hDC, rc.left + S(7), rc.top + S(2), icon, S(16), S(16), 0, nullptr, DI_NORMAL);
            }
        }

        std::wstring full = d->text;
        std::wstring name = full, shortcut;
        size_t tab = full.find(L'\t');
        if (tab != std::wstring::npos) { name = full.substr(0, tab); shortcut = full.substr(tab + 1); }
        int idx = (int)(d - kMenu);
        bool hasChild = (idx + 1 < kMenuCount && kMenu[idx + 1].parent == idx);
        int right = rc.right - S(8) - (hasChild ? S(14) : 0);
        if (!shortcut.empty()) {
            SIZE ss = MeasureText(dis->hDC, shortcut, g_fontUI);
            RECT sr{ right - ss.cx, rc.top, right, rc.bottom };
            DrawTextClr(dis->hDC, shortcut, sr, g_fontUI, fg, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            right -= ss.cx + S(16);
        }
        RECT tr{ rc.left + S(24), rc.top, right, rc.bottom };
        std::wstring drawName = PlainMenuText(name.c_str());
        DrawTextClr(dis->hDC, drawName, tr, g_fontUI, fg, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (hasChild) {
            int ax = rc.right - S(14), cy = (rc.top + rc.bottom) / 2;
            POINT tri[3] = { { ax, cy - S(4) }, { ax, cy + S(4) }, { ax + S(6), cy } };
            HBRUSH br = (HBRUSH)SelectObject(dis->hDC, GetStockObject(BLACK_BRUSH));
            SetPolyFillMode(dis->hDC, WINDING);
            Polygon(dis->hDC, tri, 3);
            SelectObject(dis->hDC, br);
        }
        return TRUE;
    }
    case WM_COMMAND: {
        if (HIWORD(wp) != 0) break;
        int id = LOWORD(wp);
        if (id == 0) break;
        for (int i = 0; i < kMenuCount; ++i) {
            if (kMenu[i].parent >= 0 && kMenu[i].id == id && !(kMenu[i].flags & MenuFlags::SEP)) {
                ExecuteMenuId(id);
                return 0;
            }
        }
        break;
    }
    case WM_APP + 10: {
        int idx = (int)wp;
        if (idx == g_active) UpdateCmdPath();
        RefreshQuickView();
        SaveSettingsNow();
        return 0;
    }
    case WM_APP + 11:
        SetActivePanel((int)wp);
        return 0;
    case WM_APP + 12:
        g_panels[1 - g_active].FocusPanel();
        return 0;
    case WM_APP + 20: {
        int row = (int)(short)LOWORD(wp);
        int panelIdx = (int)HIWORD(wp);
        POINT pt{ (short)LOWORD(lp), (short)HIWORD(lp) };
        ShowContextMenu(panelIdx, row, pt);
        return 0;
    }
    case WM_APP + 21:
        HandleDrop(reinterpret_cast<DropPayload*>(lp));
        return 0;
    case WM_APP + 30:
        if (wp == VK_DELETE) DeleteActive();
        return 0;
    case WM_SETFOCUS:
        g_panels[g_active].FocusPanel();
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        SaveSettingsNow();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    g_hInst = hInst;
    InitCommonControls();

    ULONG_PTR gdiToken = 0;
    Gdiplus::GdiplusStartupInput gdiInput;
    Gdiplus::GdiplusStartup(&gdiToken, &gdiInput, nullptr);

    LoadSettings();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadAppIcon(32);
    wc.hIconSm = LoadAppIcon(16);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"TCCloneMain";
    RegisterClassExW(&wc);

    int wx = 100, wy = 100, ww = 1100, wh = 800;
    if (g_settings.hasWindowRect) {
        wx = g_settings.windowRect.left;
        wy = g_settings.windowRect.top;
        ww = std::max<int>(400, g_settings.windowRect.right - g_settings.windowRect.left);
        wh = std::max<int>(300, g_settings.windowRect.bottom - g_settings.windowRect.top);
    }
    HWND hwnd = CreateWindowExW(0, L"TCCloneMain",
        L"Total Commander (x64) 11.58.1 - User",
        WS_OVERLAPPEDWINDOW, wx, wy, ww, wh,
        nullptr, nullptr, hInst, nullptr);
    if (!hwnd) {
        if (gdiToken) Gdiplus::GdiplusShutdown(gdiToken);
        return 1;
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    g_panels[0].FocusPanel();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN) {
            wchar_t cls[64]{};
            GetClassNameW(msg.hwnd, cls, 64);
            if (wcscmp(cls, L"TCCloneDialog") != 0) {
                if (HandleHotkey(msg.wParam)) continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (gdiToken) Gdiplus::GdiplusShutdown(gdiToken);
    return (int)msg.wParam;
}
