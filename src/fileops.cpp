#include "fileops.h"
#include "plugins.h"
#include "settings.h"
#include "theme.h"
#include "util.h"
#include "zip.h"
#include <bcrypt.h>
#include <shlwapi.h>
#include <algorithm>
#include <unordered_map>

static std::wstring BaseNameOf(const std::wstring& p)
{
    std::wstring s = p;
    while (s.size() > 1 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    size_t pos = s.find_last_of(L"\\/");
    return pos == std::wstring::npos ? s : s.substr(pos + 1);
}
static std::wstring ParentOf(const std::wstring& p)
{
    std::wstring s = p;
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    size_t pos = s.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L".";
    if (pos < 2) return s.substr(0, 3);
    return s.substr(0, pos);
}
static bool IsDirPath(const std::wstring& p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
static bool IsSamePathCI(const std::wstring& a, const std::wstring& b)
{
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}
static bool IsInsideDir(const std::wstring& dir, const std::wstring& path)
{
    std::wstring d = Lower(dir), p = Lower(path);
    if (d.empty() || d.back() != L'\\') d += L'\\';
    return p.rfind(d, 0) == 0;
}

std::wstring NormalizeDir(const std::wstring& p)
{
    std::wstring s = p;
    if (s.empty()) return L"C:\\";
    if (s.back() != L'\\' && s.back() != L'/') s += L'\\';
    return s;
}

bool MakeDirs(const std::wstring& dir)
{
    if (dir.empty()) return true;
    std::wstring acc;
    for (size_t i = 0; i < dir.size(); ++i) {
        acc.push_back(dir[i]);
        if (dir[i] == L'\\' || dir[i] == L'/') {
            std::wstring part = acc;
            if (part.size() > 1 && part.back() == L'\\') part.pop_back();
            if (!part.empty() && part.back() != L':')
                CreateDirectoryW(part.c_str(), nullptr);
        }
    }
    return CreateDirectoryW(dir.c_str(), nullptr) || GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool MaskMatches(const std::wstring& name, const std::wstring& mask)
{
    std::wstring m = mask;
    if (m.empty()) return true;
    std::wstring rest;
    size_t pos = 0;
    while (pos <= m.size()) {
        size_t sep = m.find_first_of(L";|", pos);
        std::wstring one = m.substr(pos, sep == std::wstring::npos ? std::wstring::npos : sep - pos);
        // trim
        size_t a = one.find_first_not_of(L" \t");
        size_t b = one.find_last_not_of(L" \t");
        if (a != std::wstring::npos) one = one.substr(a, b - a + 1);
        if (!one.empty() && PathMatchSpecW(name.c_str(), one.c_str()))
            return true;
        if (sep == std::wstring::npos) break;
        pos = sep + 1;
    }
    return false;
}

std::vector<std::wstring> CollectRecursive(const std::wstring& root, bool includeDirs)
{
    std::vector<std::wstring> out;
    std::vector<std::wstring> stack = { root };
    while (!stack.empty()) {
        std::wstring dir = stack.back();
        stack.pop_back();
        std::wstring search = NormalizeDir(dir) + L"*";
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(search.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring full = JoinPath(dir, fd.cFileName);
            bool isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (isdir) {
                if (includeDirs) out.push_back(full);
                stack.push_back(full);
            } else {
                out.push_back(full);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(out.begin(), out.end(), [](const std::wstring& a, const std::wstring& b) {
        return StrCmpLogicalW(a.c_str(), b.c_str()) < 0;
    });
    return out;
}

static uint64_t FileSizeOf(const std::wstring& p)
{
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) return 0;
    return ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
}

void CalcOccupied(const std::vector<std::wstring>& sources, uint64_t& bytes, int& files, int& dirs)
{
    bytes = 0; files = 0; dirs = 0;
    for (const auto& s : sources) {
        if (IsDirPath(s)) {
            ++dirs;
            for (const auto& p : CollectRecursive(s, true)) {
                if (IsDirPath(p)) ++dirs;
                else { ++files; bytes += FileSizeOf(p); }
            }
        } else {
            ++files;
            bytes += FileSizeOf(s);
        }
    }
}

// ------------------------------------------------------------------ copy engine
struct OpContext {
    HWND owner = nullptr;
    OperationProgress prog;
    int overwriteAll = 0;  // 0 ask, 1 overwrite all, 2 skip all
    uint64_t done = 0;
    uint64_t total = 0;
    bool failed = false;
    std::wstring firstError;

    enum class Overwrite { Overwrite, Skip, All, Cancel };
    Overwrite AskOverwrite(const std::wstring& dest)
    {
        if (overwriteAll == 1) return Overwrite::Overwrite;
        if (overwriteAll == 2) return Overwrite::Skip;
        if (!g_settings.confirmOverwrite) { overwriteAll = 1; return Overwrite::Overwrite; }
        std::wstring text = L"File \"" + dest + L"\" already exists!\r\n\r\nOverwrite it?";
        int r = TcMsg(owner, text, L"Total Commander", { L"Overwrite", L"All", L"Skip", L"Quit" }, 0);
        if (r == 0) return Overwrite::Overwrite;
        if (r == 1) { overwriteAll = 1; return Overwrite::Overwrite; }
        if (r == 2) return Overwrite::Skip;
        return Overwrite::Cancel;
    }

    bool CopyFileChunked(const std::wstring& src, const std::wstring& dest)
    {
        HANDLE in = CreateFileW(src.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (in == INVALID_HANDLE_VALUE) { if (firstError.empty()) firstError = src; failed = true; return false; }
        MakeDirs(ParentOf(dest));
        if (GetFileAttributesW(dest.c_str()) != INVALID_FILE_ATTRIBUTES)
            SetFileAttributesW(dest.c_str(), FILE_ATTRIBUTE_NORMAL);
        HANDLE out = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (out == INVALID_HANDLE_VALUE) { CloseHandle(in); if (firstError.empty()) firstError = dest; failed = true; return false; }
        std::vector<char> buf(256 * 1024);
        bool ok = true;
        while (true) {
            DWORD got = 0;
            if (!ReadFile(in, buf.data(), (DWORD)buf.size(), &got, nullptr)) { ok = false; break; }
            if (!got) break;
            DWORD put = 0;
            if (!WriteFile(out, buf.data(), got, &put, nullptr) || put != got) { ok = false; break; }
            done += got;
            prog.SetProgress(done, total);
            prog.Pump();
            if (prog.Cancelled()) { ok = false; break; }
        }
        CloseHandle(out);
        CloseHandle(in);
        if (!ok) {
            DeleteFileW(dest.c_str());
            return false;
        }
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(src.c_str(), GetFileExInfoStandard, &fad)) {
            HANDLE hd = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (hd != INVALID_HANDLE_VALUE) {
                SetFileTime(hd, &fad.ftCreationTime, &fad.ftLastAccessTime, &fad.ftLastWriteTime);
                CloseHandle(hd);
            }
            SetFileAttributesW(dest.c_str(), fad.dwFileAttributes & ~FILE_ATTRIBUTE_DIRECTORY);
        }
        return true;
    }

    bool CopyTree(const std::wstring& src, const std::wstring& dest)
    {
        if (prog.Cancelled()) return false;
        if (IsDirPath(src)) {
            CreateDirectoryW(dest.c_str(), nullptr);
            std::wstring search = NormalizeDir(src) + L"*";
            WIN32_FIND_DATAW fd{};
            HANDLE h = FindFirstFileW(search.c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE) return true;
            bool ok = true;
            do {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                std::wstring sfull = JoinPath(src, fd.cFileName);
                std::wstring dfull = JoinPath(dest, fd.cFileName);
                prog.SetText(sfull + L"\r\n-> " + dfull);
                prog.Pump();
                if (prog.Cancelled()) { ok = false; break; }
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    if (!CopyTree(sfull, dfull)) { ok = false; break; }
                } else {
                    if (GetFileAttributesW(dfull.c_str()) != INVALID_FILE_ATTRIBUTES) {
                        auto ow = AskOverwrite(dfull);
                        if (ow == Overwrite::Cancel) { ok = false; break; }
                        if (ow == Overwrite::Skip) { done += FileSizeOf(sfull); continue; }
                    }
                    if (!CopyFileChunked(sfull, dfull)) { ok = false; break; }
                }
            } while (FindNextFileW(h, &fd));
            FindClose(h);
            return ok;
        }
        prog.SetText(src + L"\r\n-> " + dest);
        if (GetFileAttributesW(dest.c_str()) != INVALID_FILE_ATTRIBUTES && !IsSamePathCI(src, dest)) {
            auto ow = AskOverwrite(dest);
            if (ow == Overwrite::Cancel) return false;
            if (ow == Overwrite::Skip) { done += FileSizeOf(src); return true; }
        }
        return CopyFileChunked(src, dest);
    }
};

bool CopyOrMoveFiles(HWND owner, const std::vector<std::wstring>& sources,
                     const std::wstring& destDir, bool move)
{
    if (sources.empty()) return false;
    std::wstring dest = NormalizeDir(destDir);
    MakeDirs(dest);
    OpContext ctx;
    ctx.owner = owner;
    ctx.total = 0;
    // copy into itself check
    for (const auto& s : sources) {
        if (IsDirPath(s) && IsInsideDir(s, dest)) {
            TcMsg(owner, L"You cannot copy/move a directory to its own subdirectory!", L"Total Commander", { L"OK" });
            return false;
        }
    }
    for (const auto& s : sources) {
        uint64_t b = 0; int f = 0, d = 0;
        CalcOccupied({ s }, b, f, d);
        ctx.total += b;
    }
    if (!ctx.prog.Create(owner, move ? L"Move" : L"Copy"))
        return false;
    bool ok = true;
    for (const auto& s : sources) {
        if (ctx.prog.Cancelled()) { ok = false; break; }
        std::wstring dpath = JoinPath(dest, BaseNameOf(s));
        if (IsSamePathCI(s, dpath)) continue;
        if (!ctx.CopyTree(s, dpath)) { ok = false; break; }
        if (move) {
            // delete source tree silently
            auto all = CollectRecursive(s, true);
            std::sort(all.begin(), all.end(), [](const std::wstring& a, const std::wstring& b) { return a.size() > b.size(); });
            if (!IsDirPath(s)) DeleteFileW(s.c_str());
            else {
                for (const auto& p : all) {
                    if (IsDirPath(p)) RemoveDirectoryW(p.c_str());
                    else { SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL); DeleteFileW(p.c_str()); }
                }
                RemoveDirectoryW(s.c_str());
            }
        }
    }
    std::wstring err = ctx.firstError;
    ctx.prog.Close();
    if (!ok && !err.empty() && !ctx.prog.Cancelled())
        TcMsg(owner, L"Error copying/moving:\r\n" + err, L"Total Commander", { L"OK" });
    return ok;
}

static bool DeleteTree(const std::wstring& path, OpContext* ctx)
{
    if (IsDirPath(path)) {
        std::wstring search = NormalizeDir(path) + L"*";
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(search.c_str(), &fd);
        bool ok = true;
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                std::wstring full = JoinPath(path, fd.cFileName);
                if (ctx) {
                    ctx->done += FileSizeOf(full);
                    ctx->prog.SetProgress(ctx->done, ctx->total);
                    ctx->prog.Pump();
                    if (ctx->prog.Cancelled()) { ok = false; break; }
                }
                if (!DeleteTree(full, ctx)) ok = false;
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (!RemoveDirectoryW(path.c_str())) ok = false;
        return ok;
    }
    SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
    return DeleteFileW(path.c_str()) != FALSE;
}

bool DeletePaths(HWND owner, const std::vector<std::wstring>& sources)
{
    if (sources.empty()) return false;
    if (g_settings.confirmDelete) {
        std::wstring text;
        if (sources.size() == 1) {
            if (IsDirPath(sources[0]))
                text = L"Do you really want to delete the selected directory\r" + sources[0] + L"?";
            else
                text = L"Do you really want to delete the selected file\r" + sources[0] + L"?";
        } else {
            text = L"Do you really want to delete the " + std::to_wstring(sources.size()) + L" selected files/directories?";
        }
        if (TcMsg(owner, text, L"Delete", { L"OK", L"Cancel" }, 0) != 0)
            return false;
    }
    OpContext ctx;
    ctx.owner = owner;
    ctx.total = 0;
    for (const auto& s : sources) { uint64_t b = 0; int f = 0, d = 0; CalcOccupied({ s }, b, f, d); ctx.total += b; }
    ctx.prog.Create(owner, L"Delete");
    bool ok = true;
    for (const auto& s : sources) {
        if (ctx.prog.Cancelled()) { ok = false; break; }
        ctx.prog.SetText(s);
        if (!DeleteTree(s, &ctx)) { ok = false; break; }
    }
    ctx.prog.Close();
    if (!ok && !ctx.prog.Cancelled())
        TcMsg(owner, L"Error deleting file(s)!\r\nThey may be in use or write-protected.", L"Total Commander", { L"OK" });
    return ok;
}

bool MakeFolderInteractive(HWND owner, const std::wstring& parent, std::wstring& created)
{
    std::wstring name = L"New Folder";
    if (!TcInput(owner, L"New Folder", L"New folder (directory):", name))
        return false;
    created = JoinPath(parent, name);
    if (CreateDirectoryW(created.c_str(), nullptr)) return true;
    if (GetFileAttributesW(created.c_str()) != INVALID_FILE_ATTRIBUTES) {
        TcMsg(owner, L"Directory already exists!", L"Total Commander", { L"OK" });
        return false;
    }
    TcMsg(owner, L"Cannot create directory!\r\nPlease remove the write protection!", L"Total Commander", { L"OK" });
    return false;
}

bool RenameToPath(HWND owner, const std::wstring& src, const std::wstring& dest)
{
    if (IsSamePathCI(src, dest)) return true;
    if (GetFileAttributesW(dest.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (g_settings.confirmOverwrite) {
            int r = TcMsg(owner, L"File \"" + dest + L"\" already exists!\r\nOverwrite it?", L"Total Commander",
                          { L"Overwrite", L"Skip" }, 0);
            if (r != 0) return false;
        }
        if (IsDirPath(dest)) {
            if (!DeleteTree(dest, nullptr)) return false;
        } else {
            SetFileAttributesW(dest.c_str(), FILE_ATTRIBUTE_NORMAL);
            DeleteFileW(dest.c_str());
        }
    }
    MakeDirs(ParentOf(dest));
    if (MoveFileExW(src.c_str(), dest.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING))
        return true;
    // cross-volume with copy fallback via CopyOrMove
    return CopyOrMoveFiles(owner, { src }, ParentOf(dest), true);
}

// ------------------------------------------------------------------ attributes / occupied
bool ApplyAttributesInteractive(HWND owner, const std::vector<std::wstring>& sources)
{
    if (sources.empty()) return false;
    DWORD a0 = GetFileAttributesW(sources[0].c_str());
    AttrOptions opts;
    if (!ShowAttributesDialog(owner, a0, opts)) return false;
    DWORD mask = FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE;
    DWORD want = (opts.readOnly ? FILE_ATTRIBUTE_READONLY : 0) | (opts.hidden ? FILE_ATTRIBUTE_HIDDEN : 0) |
                 (opts.system ? FILE_ATTRIBUTE_SYSTEM : 0) | (opts.archive ? FILE_ATTRIBUTE_ARCHIVE : 0);
    auto applyOne = [&](const std::wstring& p) {
        DWORD cur = GetFileAttributesW(p.c_str());
        if (cur == INVALID_FILE_ATTRIBUTES) return;
        DWORD na = (cur & ~mask & ~FILE_ATTRIBUTE_DIRECTORY) | want | (cur & FILE_ATTRIBUTE_DIRECTORY);
        SetFileAttributesW(p.c_str(), na);
    };
    for (const auto& s : sources) {
        if (IsDirPath(s)) {
            applyOne(s);
            if (opts.subdirs || opts.files) {
                for (const auto& p : CollectRecursive(s, true)) {
                    bool dir = IsDirPath(p);
                    if ((dir && opts.subdirs) || (!dir && opts.files)) applyOne(p);
                }
            }
        } else applyOne(s);
    }
    return true;
}

bool CalcOccupiedDialog(HWND owner, const std::vector<std::wstring>& sources)
{
    uint64_t bytes = 0; int files = 0, dirs = 0;
    CalcOccupied(sources, bytes, files, dirs);
    std::wstring text;
    if (dirs > 0)
        text = L"Total space occupied:\r" + FormatThousands(bytes) + L" bytes in " + FormatThousands(files) +
               L" file(s),\rin " + FormatThousands(dirs) + L" directories";
    else
        text = L"Total space occupied:\r" + FormatThousands(bytes) + L" bytes in " + FormatThousands(files) + L" file(s)";
    return TcMsg(owner, text, L"Calculate Occupied Space", { L"OK" }) == 0;
}

// ------------------------------------------------------------------ pack / unpack
bool PackSelected(HWND owner, const std::vector<std::wstring>& sources, const std::wstring& sourceDir)
{
    if (sources.empty()) return false;
    PackOptions opts;
    std::wstring firstBase = BaseNameOf(sources[0]);
    size_t dot = firstBase.find_last_of(L'.');
    std::wstring stem = (dot == std::wstring::npos) ? firstBase : firstBase.substr(0, dot);
    opts.archive = JoinPath(sourceDir, (sources.size() == 1 ? stem : std::wstring(L"archive")) + L".zip");
    if (!ShowPackDialog(owner, opts)) return false;
    if (opts.archive.empty()) return false;
    // option: use a WCX plugin by extension is handled by caller; here builtin ZIP.
    auto buildItems = [&](const std::wstring& src) {
        std::vector<ZipPackItem> items;
        std::wstring base = BaseNameOf(src);
        if (IsDirPath(src)) {
            items.push_back({ src, base + L"\\", true });
            if (opts.subdirs) {
                for (const auto& p : CollectRecursive(src, true)) {
                    std::wstring rel = p.substr(src.size());
                    while (!rel.empty() && (rel[0] == L'\\' || rel[0] == L'/')) rel.erase(rel.begin());
                    bool dir = IsDirPath(p);
                    items.push_back({ p, base + L"\\" + rel + (dir ? L"\\" : L""), dir });
                }
            }
        } else {
            items.push_back({ src, base, false });
        }
        return items;
    };

    auto doPack = [&](const std::wstring& arcPath, const std::vector<ZipPackItem>& items) -> bool {
        OperationProgress prog;
        WcxPlugin* plug = g_plugins.FindWcx(arcPath);
        bool isZip = ZipIsArchive(arcPath) || Lower(arcPath).size() >= 4 &&
                     Lower(arcPath).substr(Lower(arcPath).size() - 4) == L".zip";
        bool exists = GetFileAttributesW(arcPath.c_str()) != INVALID_FILE_ATTRIBUTES;
        if (plug && !isZip) {
            // WCX plugin pack: top-level names from the item arc names, packed from sourceDir
            std::vector<std::wstring> names;
            for (const auto& itm : items) {
                std::wstring first = itm.arcName;
                size_t bs = first.find(L'\\');
                if (bs != std::wstring::npos) first = first.substr(0, bs + 1);
                bool dup = false;
                for (const auto& n : names) if (n == first) dup = true;
                if (!dup) names.push_back(first);
            }
            prog.Create(owner, L"Pack");
            bool ok = g_plugins.WcxPack(plug, arcPath, NormalizeDir(sourceDir), names, opts.subdirs, opts.moveAfter, &prog);
            prog.Close();
            return ok;
        }
        prog.Create(owner, L"Pack");
        bool ok;
        if (exists && ZipIsArchive(arcPath)) {
            // add to existing archive (TC behaviour)
            ok = ZipAppend(arcPath, items,
                           [&](uint64_t cur, uint64_t tot, const std::wstring& curFile) {
                               prog.SetText(curFile);
                               prog.SetProgress(cur, tot);
                           },
                           [&]() { prog.Pump(); return prog.Cancelled(); });
        } else {
            if (exists) {
                prog.Close();
                int r = TcMsg(owner, L"Archive already exists!\r\nOverwrite it?", L"Pack Files", { L"Overwrite", L"Cancel" }, 0);
                if (r != 0) return false;
                prog.Create(owner, L"Pack");
            }
            ok = ZipPack(arcPath, items,
                         [&](uint64_t cur, uint64_t tot, const std::wstring& curFile) {
                             prog.SetText(curFile);
                             prog.SetProgress(cur, tot);
                         },
                         [&]() { prog.Pump(); return prog.Cancelled(); });
        }
        prog.Close();
        return ok;
    };

    if (opts.separate) {
        std::wstring arcDir = ParentOf(opts.archive);
        std::wstring ext = L".zip";
        size_t d = opts.archive.find_last_of(L'.');
        if (d != std::wstring::npos) ext = opts.archive.substr(d);
        bool ok = true;
        std::vector<std::wstring> doneSrc;
        for (const auto& s : sources) {
            std::wstring b = BaseNameOf(s);
            size_t dd = b.find_last_of(L'.');
            std::wstring stm = (dd == std::wstring::npos) ? b : b.substr(0, dd);
            std::wstring arcPath = JoinPath(arcDir, stm + ext);
            if (!doPack(arcPath, buildItems(s))) { ok = false; break; }
            doneSrc.push_back(s);
        }
        if (ok && opts.moveAfter)
            for (const auto& s : doneSrc) DeleteTree(s, nullptr);
        return ok;
    }
    auto items = [&]() {
        std::vector<ZipPackItem> all;
        for (const auto& s : sources) {
            auto part = buildItems(s);
            all.insert(all.end(), part.begin(), part.end());
        }
        return all;
    }();
    bool ok = doPack(opts.archive, items);
    if (ok && opts.moveAfter) {
        for (const auto& s : sources) DeleteTree(s, nullptr);
    }
    return ok;
}

bool UnpackSelected(HWND owner, const std::vector<std::wstring>& archives, const std::wstring& defaultTarget)
{
    UnpackOptions opts;
    opts.target = defaultTarget;
    if (!ShowUnpackDialog(owner, opts)) return false;
    MakeDirs(opts.target);
    int overwriteAll = 0;
    for (const auto& arc : archives) {
        if (!ZipIsArchive(arc)) {
            TcMsg(owner, L"Unsupported archive format (7z/RAR need a WCX packer plugin):\r\n" + arc,
                  L"Unpack", { L"OK" });
            continue;
        }
        OperationProgress prog;
        prog.Create(owner, L"Unpack");
        bool ok = ZipExtractAll(arc, opts.target, opts.keepPaths,
                                 [&](uint64_t cur, uint64_t tot, const std::wstring& f) {
                                     prog.SetText(f);
                                     prog.SetProgress(cur, tot);
                                 },
                                 [&](const std::wstring& dest) -> int {
                                     if (!opts.overwriteAsk || overwriteAll == 1) return 0;
                                     if (overwriteAll == 2) return 1;
                                     if (!g_settings.confirmOverwrite) return 0;
                                     int r = TcMsg(owner, L"File \"" + dest + L"\" already exists!\r\nOverwrite it?",
                                                   L"Total Commander", { L"Overwrite", L"All", L"Skip", L"Quit" }, 0);
                                     if (r == 0) return 0;
                                     if (r == 1) { overwriteAll = 1; return 0; }
                                     if (r == 2) return 1;
                                     return 3;
                                 },
                                 [&]() { prog.Pump(); return prog.Cancelled(); });
        prog.Close();
        if (!ok) return false;
    }
    return true;
}

// ------------------------------------------------------------------ split / combine / encode
bool SplitFileInteractive(HWND owner, const std::wstring& path)
{
    uint64_t size = FileSizeOf(path);
    std::wstring val = L"1420";
    if (!TcInput(owner, L"Split File", L"Split into parts of size (KB):", val))
        return false;
    uint64_t kb = _wcstoui64(val.c_str(), nullptr, 10);
    if (!kb) return false;
    uint64_t partSize = kb * 1024;
    int parts = (int)((size + partSize - 1) / partSize);
    OperationProgress prog;
    prog.Create(owner, L"Split File");
    HANDLE in = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (in == INVALID_HANDLE_VALUE) { prog.Close(); return false; }
    bool ok = true;
    uint64_t done = 0;
    std::vector<char> buf(256 * 1024);
    for (int i = 0; i < parts && ok; ++i) {
        wchar_t suffix[32];
        swprintf_s(suffix, L".%03d", i + 1);
        std::wstring part = path + suffix;
        HANDLE out = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (out == INVALID_HANDLE_VALUE) { ok = false; break; }
        uint64_t remain = partSize;
        while (remain) {
            DWORD want = (DWORD)std::min<uint64_t>(remain, buf.size());
            DWORD got = 0;
            if (!ReadFile(in, buf.data(), want, &got, nullptr) || !got) break;
            DWORD put = 0;
            if (!WriteFile(out, buf.data(), got, &put, nullptr)) { ok = false; break; }
            remain -= got;
            done += got;
            prog.SetText(part);
            prog.SetProgress(done, size);
            prog.Pump();
            if (prog.Cancelled()) { ok = false; break; }
        }
        CloseHandle(out);
    }
    CloseHandle(in);
    prog.Close();
    if (!ok) TcMsg(owner, L"Error splitting file!", L"Split File", { L"OK" });
    return ok;
}

bool CombineFilesInteractive(HWND owner, const std::wstring& firstPart)
{
    std::wstring base = firstPart;
    size_t dot = base.find_last_of(L'.');
    if (dot != std::wstring::npos) base = base.substr(0, dot);
    std::wstring target = base;
    if (!TcInput(owner, L"Combine Files", L"Combine parts into file:", target))
        return false;
    if (GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (TcMsg(owner, L"File already exists!\r\nOverwrite it?", L"Combine Files", { L"Overwrite", L"Cancel" }, 0) != 0)
            return false;
    }
    HANDLE out = CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    std::vector<char> buf(256 * 1024);
    for (int i = 1; i <= 999; ++i) {
        wchar_t suffix[32];
        swprintf_s(suffix, L".%03d", i);
        std::wstring part = base + suffix;
        HANDLE in = CreateFileW(part.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (in == INVALID_HANDLE_VALUE) break;
        while (true) {
            DWORD got = 0;
            if (!ReadFile(in, buf.data(), (DWORD)buf.size(), &got, nullptr) || !got) break;
            DWORD put = 0;
            if (!WriteFile(out, buf.data(), got, &put, nullptr)) ok = false;
        }
        CloseHandle(in);
        if (!ok) break;
    }
    CloseHandle(out);
    return ok;
}

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static bool ReadSmallFile(const std::wstring& path, std::vector<unsigned char>& out)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::vector<unsigned char> buf(65536);
    out.clear();
    while (true) {
        DWORD got = 0;
        if (!ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr) || !got) break;
        out.insert(out.end(), buf.begin(), buf.begin() + got);
    }
    CloseHandle(h);
    return true;
}
static bool WriteBytesFile(const std::wstring& path, const void* data, size_t len)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = WriteFile(h, data, (DWORD)len, &put, nullptr) && put == len;
    CloseHandle(h);
    return ok;
}

bool EncodeFileInteractive(HWND owner, const std::wstring& path, bool decode)
{
    int choice = TcMsg(owner, decode ? L"Decode selected file as:" : L"Encode selected file as:",
                       L"Encode/Decode", { L"UUE", L"MIME (Base64)", L"Cancel" }, 0);
    if (choice < 0 || choice == 2) return false;
    std::vector<unsigned char> data;
    if (!ReadSmallFile(path, data)) return false;
    if (!decode) {
        std::wstring outPath = path + (choice == 0 ? L".uue" : L".b64");
        std::string text;
        if (choice == 0) {
            std::string name;
            int n = WideCharToMultiByte(CP_ACP, 0, BaseNameOf(path).c_str(), -1, nullptr, 0, nullptr, nullptr);
            name.resize(n - 1);
            WideCharToMultiByte(CP_ACP, 0, BaseNameOf(path).c_str(), -1, name.data(), n, nullptr, nullptr);
            text = "begin 644 " + name + "\r\n";
            for (size_t i = 0; i < data.size(); i += 45) {
                size_t chunk = std::min<size_t>(45, data.size() - i);
                text.push_back((char)(chunk + 32));
                for (size_t k = 0; k < chunk; k += 3) {
                    unsigned b0 = data[i + k];
                    unsigned b1 = (k + 1 < chunk) ? data[i + k + 1] : 0;
                    unsigned b2 = (k + 2 < chunk) ? data[i + k + 2] : 0;
                    text.push_back((char)((b0 >> 2) + 32));
                    text.push_back((char)(((b0 & 3) << 4) + (b1 >> 4) + 32));
                    text.push_back((char)(((b1 & 15) << 2) + (b2 >> 6) + 32));
                    text.push_back((char)((b2 & 63) + 32));
                }
                text += "\r\n";
            }
            text += "`\r\nend\r\n";
        } else {
            for (size_t i = 0; i < data.size(); i += 3) {
                size_t chunk = std::min<size_t>(3, data.size() - i);
                unsigned b0 = data[i];
                unsigned b1 = chunk > 1 ? data[i + 1] : 0;
                unsigned b2 = chunk > 2 ? data[i + 2] : 0;
                text.push_back(kB64[b0 >> 2]);
                text.push_back(kB64[((b0 & 3) << 4) | (b1 >> 4)]);
                text.push_back(chunk > 1 ? kB64[((b1 & 15) << 2) | (b2 >> 6)] : '=');
                text.push_back(chunk > 2 ? kB64[b2 & 63] : '=');
                if (text.size() % 77 == 0) text += "\r\n";
            }
            text += "\r\n";
        }
        if (GetFileAttributesW(outPath.c_str()) != INVALID_FILE_ATTRIBUTES &&
            TcMsg(owner, L"File already exists!\r\nOverwrite it?", L"Encode", { L"Overwrite", L"Cancel" }, 0) != 0)
            return false;
        return WriteBytesFile(outPath, text.data(), text.size());
    }
    // decode
    std::string text(data.begin(), data.end());
    std::vector<unsigned char> out;
    std::wstring target;
    if (choice == 0) {
        // UUE
        size_t pos = text.find("begin");
        if (pos == std::string::npos) { TcMsg(owner, L"Not a UUE file!", L"Decode", { L"OK" }); return false; }
        size_t eol = text.find('\n', pos);
        std::string begin = text.substr(pos, eol - pos);
        size_t sp = begin.rfind(' ');
        std::string fname = (sp == std::string::npos) ? "decoded.bin" : begin.substr(sp + 1);
        target = JoinPath(ParentOf(path), std::wstring(fname.begin(), fname.end()));
        size_t cur = eol + 1;
        auto val = [](char c) { return (unsigned char)c - 32; };
        while (cur < text.size()) {
            size_t nl = text.find('\n', cur);
            if (nl == std::string::npos) nl = text.size();
            std::string line = text.substr(cur, nl - cur);
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
            if (line.empty() || line == "`" || line.rfind("end", 0) == 0) break;
            int count = val(line[0]);
            std::string body = line.substr(1);
            for (size_t i = 0; i + 3 < body.size() + 1 && (int)out.size() >= 0;) {
                if (i + 3 >= body.size()) break;
                unsigned v0 = val(body[i]), v1 = val(body[i + 1]), v2 = val(body[i + 2]), v3 = val(body[i + 3]);
                out.push_back((unsigned char)((v0 << 2) | (v1 >> 4)));
                if ((int)out.size() % 100000) {}
                if (count > 1) out.push_back((unsigned char)(((v1 & 15) << 4) | (v2 >> 2)));
                if (count > 2) out.push_back((unsigned char)(((v2 & 3) << 6) | v3));
                count -= 3;
                i += 4;
                if (count <= 0) break;
            }
            cur = nl + 1;
        }
    } else {
        target = path;
        size_t dot = target.find_last_of(L'.');
        if (dot != std::wstring::npos) target = target.substr(0, dot);
        auto b64val = [](char c) -> int {
            if (c >= 'A' && c <= 'Z') return c - 'A';
            if (c >= 'a' && c <= 'z') return c - 'a' + 26;
            if (c >= '0' && c <= '9') return c - '0' + 52;
            if (c == '+') return 62;
            if (c == '/') return 63;
            return -1;
        };
        int acc = 0, accBits = 0;
        for (char c : text) {
            int v = b64val(c);
            if (v < 0) continue;
            acc = (acc << 6) | v;
            accBits += 6;
            if (accBits >= 8) {
                accBits -= 8;
                out.push_back((unsigned char)((acc >> accBits) & 0xFF));
            }
        }
    }
    if (GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (TcMsg(owner, L"File already exists!\r\nOverwrite it?", L"Decode", { L"Overwrite", L"Cancel" }, 0) != 0)
            return false;
    }
    return WriteBytesFile(target, out.data(), out.size());
}

// ------------------------------------------------------------------ checksums
static std::wstring HashFileHex(const std::wstring& path, int algo, bool& ok)
{
    ok = false;
    if (algo == 0) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return {};
        std::vector<unsigned char> buf(65536);
        uint32_t crc = 0;
        while (true) {
            DWORD got = 0;
            if (!ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr) || !got) break;
            crc = Crc32(buf.data(), got, crc);
        }
        CloseHandle(h);
        wchar_t out[16]{};
        swprintf_s(out, L"%08x", crc);
        ok = true;
        return out;
    }
    const wchar_t* name = (algo == 1) ? BCRYPT_MD5_ALGORITHM : BCRYPT_SHA1_ALGORITHM;
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, name, nullptr, 0) != 0) return {};
    DWORD hashLen = 0, cb = 0;
    BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&hashLen, sizeof(hashLen), &cb, 0);
    std::vector<unsigned char> obj(hashLen);
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(alg, &hash, obj.data(), hashLen, nullptr, 0, 0) != 0) {
        BCryptCloseAlgorithmProvider(alg, 0);
        return {};
    }
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { BCryptDestroyHash(hash); BCryptCloseAlgorithmProvider(alg, 0); return {}; }
    std::vector<unsigned char> buf(65536);
    while (true) {
        DWORD got = 0;
        if (!ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr) || !got) break;
        BCryptHashData(hash, buf.data(), got, 0);
    }
    CloseHandle(h);
    DWORD digestLen = 0;
    BCryptGetProperty(alg, L"DigestLength", (PUCHAR)&digestLen, sizeof(digestLen), &cb, 0);
    std::vector<unsigned char> digest(digestLen);
    BCryptFinishHash(hash, digest.data(), digestLen, 0);
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    std::wstring out;
    const wchar_t* hex = L"0123456789abcdef";
    for (unsigned char b : digest) { out.push_back(hex[b >> 4]); out.push_back(hex[b & 15]); }
    ok = true;
    return out;
}

bool CreateChecksumInteractive(HWND owner, const std::vector<std::wstring>& sources, const std::wstring& sourceDir)
{
    int algo = TcMsg(owner, L"Create checksum file with algorithm:", L"Create Checksum File(s)",
                     { L"CRC32", L"MD5", L"SHA1", L"Cancel" }, 0);
    if (algo < 0 || algo == 3) return false;
    const wchar_t* ext = (algo == 0 ? L"crc32" : (algo == 1 ? L"md5" : L"sha1"));
    std::vector<std::wstring> files;
    for (const auto& s : sources) {
        if (IsDirPath(s)) {
            for (const auto& p : CollectRecursive(s, false)) files.push_back(p);
        } else files.push_back(s);
    }
    std::wstring content;
    OperationProgress prog;
    prog.Create(owner, L"Create Checksum File(s)");
    for (const auto& f : files) {
        prog.SetText(f);
        prog.Pump();
        if (prog.Cancelled()) { prog.Close(); return false; }
        bool ok = false;
        std::wstring hex = HashFileHex(f, algo, ok);
        if (!ok) continue;
        content += hex + L"  " + BaseNameOf(f) + L"\r\n";
    }
    prog.Close();
    std::wstring out = JoinPath(sourceDir, std::wstring(L"checksums.") + ext);
    if (GetFileAttributesW(out.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (TcMsg(owner, L"Checksum file already exists!\r\nOverwrite it?", L"Create Checksum", { L"Overwrite", L"Cancel" }, 0) != 0)
            return false;
    }
    int n = WideCharToMultiByte(CP_ACP, 0, content.c_str(), (int)content.size(), nullptr, 0, nullptr, nullptr);
    std::string bytes(n, '\0');
    if (n) WideCharToMultiByte(CP_ACP, 0, content.c_str(), (int)content.size(), bytes.data(), n, nullptr, nullptr);
    return WriteBytesFile(out, bytes.data(), bytes.size());
}

bool VerifyChecksumInteractive(HWND owner, const std::wstring& checksumFile)
{
    std::vector<unsigned char> data;
    if (!ReadSmallFile(checksumFile, data)) return false;
    std::string text(data.begin(), data.end());
    int algo = 1;
    std::wstring lower = Lower(checksumFile);
    if (lower.size() >= 3 && lower.substr(lower.size() - 3) == L"crc") algo = 0;
    else if (lower.size() >= 4 && lower.substr(lower.size() - 4) == L"sha1") algo = 2;
    int okCount = 0, failCount = 0;
    std::wstring report;
    std::wstring dir = ParentOf(checksumFile);
    std::stringstream ss(text);
    std::string line;
    OperationProgress prog;
    prog.Create(owner, L"Verify Checksums");
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 10) continue;
        size_t sp = line.find_first_of(" \t");
        if (sp == std::string::npos) continue;
        std::string hex = line.substr(0, sp);
        std::string rest = line.substr(sp);
        size_t b = rest.find_first_not_of(" \t*");
        if (b == std::string::npos) continue;
        std::string fname = rest.substr(b);
        std::wstring wname(fname.begin(), fname.end());
        std::wstring full = JoinPath(dir, wname);
        prog.SetText(full);
        prog.Pump();
        bool ok = false;
        std::string got = "";
        {
            bool hok = false;
            std::wstring hexw = HashFileHex(full, algo, hok);
            if (hok) {
                int nn = WideCharToMultiByte(CP_ACP, 0, hexw.c_str(), (int)hexw.size(), nullptr, 0, nullptr, nullptr);
                got.assign(nn, '\0');
                WideCharToMultiByte(CP_ACP, 0, hexw.c_str(), (int)hexw.size(), got.data(), nn, nullptr, nullptr);
            }
            ok = hok && (_stricmp(got.c_str(), hex.c_str()) == 0);
        }
        if (ok) ++okCount;
        else { ++failCount; report += L"FAILED: " + wname + L"\r\n"; }
    }
    prog.Close();
    std::wstring summary = L"OK: " + std::to_wstring(okCount) + L"\r\nFailed: " + std::to_wstring(failCount) + L"\r\n";
    if (failCount) summary += L"\r\n" + report;
    ShowTextDialog(owner, L"Verify Checksums", summary);
    return failCount == 0;
}

// ------------------------------------------------------------------ search
static bool ParseDateToFileTime(const std::wstring& s, bool endOfDay, FILETIME& out)
{
    int d = 0, m = 0, y = 0;
    if (swscanf_s(s.c_str(), L"%d.%d.%d", &d, &m, &y) != 3) return false;
    SYSTEMTIME st{};
    st.wDay = (WORD)d; st.wMonth = (WORD)m; st.wYear = (WORD)y;
    if (endOfDay) { st.wHour = 23; st.wMinute = 59; st.wSecond = 59; }
    return SystemTimeToFileTime(&st, &out) != FALSE;
}

static bool FileContainsText(const std::wstring& path, const std::wstring& needleWide)
{
    if (needleWide.empty()) return true;
    std::string needle;
    int n = WideCharToMultiByte(CP_ACP, 0, needleWide.c_str(), (int)needleWide.size(), nullptr, 0, nullptr, nullptr);
    needle.assign(n, '\0');
    if (n) WideCharToMultiByte(CP_ACP, 0, needleWide.c_str(), (int)needleWide.size(), needle.data(), n, nullptr, nullptr);
    for (auto& c : needle) c = (char)tolower((unsigned char)c);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::string tail;
    std::vector<unsigned char> buf(65536);
    bool found = false;
    while (!found) {
        DWORD got = 0;
        if (!ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr) || !got) break;
        std::string chunk = tail;
        chunk.append((const char*)buf.data(), got);
        for (auto& c : chunk) c = (char)tolower((unsigned char)c);
        if (chunk.find(needle) != std::string::npos) { found = true; break; }
        size_t keep = needle.size() > 1 ? needle.size() - 1 : 0;
        tail = chunk.size() > keep ? chunk.substr(chunk.size() - keep) : chunk;
    }
    CloseHandle(h);
    return found;
}

std::vector<SearchHit> SearchRecursive(HWND owner, const std::wstring& root, const SearchOptions& opts)
{
    std::vector<SearchHit> hits;
    FILETIME ftFrom{}, ftTo{};
    bool hasFrom = ParseDateToFileTime(opts.dateFrom, false, ftFrom);
    bool hasTo = ParseDateToFileTime(opts.dateTo, true, ftTo);
    OperationProgress prog;
    prog.Create(owner, L"Search");
    int counter = 0;
    std::vector<std::wstring> stack = { root };
    while (!stack.empty()) {
        std::wstring dir = stack.back();
        stack.pop_back();
        std::wstring search = NormalizeDir(dir) + L"*";
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(search.c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            if ((++counter & 0x3FF) == 0) {
                prog.Pump();
                if (prog.Cancelled()) { FindClose(h); prog.Close(); return hits; }
            }
            bool isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            std::wstring full = JoinPath(dir, fd.cFileName);
            if (isdir) stack.push_back(full);
            if (!MaskMatches(fd.cFileName, opts.nameMask)) continue;
            uint64_t sz = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            if (opts.useSize) {
                if (opts.minSize && sz < opts.minSize) continue;
                if (opts.maxSize && sz > opts.maxSize) continue;
            }
            if (hasFrom || hasTo) {
                ULARGE_INTEGER v; v.HighPart = fd.ftLastWriteTime.dwHighDateTime; v.LowPart = fd.ftLastWriteTime.dwLowDateTime;
                ULARGE_INTEGER a, b;
                a.HighPart = ftFrom.dwHighDateTime; a.LowPart = ftFrom.dwLowDateTime;
                b.HighPart = ftTo.dwHighDateTime; b.LowPart = ftTo.dwLowDateTime;
                if (hasFrom && v.QuadPart < a.QuadPart) continue;
                if (hasTo && v.QuadPart > b.QuadPart) continue;
            }
            if (opts.useText && !opts.text.empty() && !isdir) {
                if (!FileContainsText(full, opts.text)) continue;
            }
            SearchHit hit;
            hit.full = full;
            hit.name = fd.cFileName;
            hit.size = sz;
            hit.ft = fd.ftLastWriteTime;
            hit.dir = isdir;
            hits.push_back(hit);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    prog.Close();
    return hits;
}

// ------------------------------------------------------------------ sync / compare
struct RelFile { std::wstring rel, full; uint64_t size = 0; FILETIME ft{}; };
static std::map<std::wstring, RelFile> CollectRel(const std::wstring& root)
{
    std::map<std::wstring, RelFile> out;
    for (const auto& p : CollectRecursive(root, false)) {
        std::wstring rel = p.substr(root.size());
        while (!rel.empty() && (rel[0] == L'\\' || rel[0] == L'/')) rel.erase(rel.begin());
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        RelFile rf;
        rf.rel = rel;
        rf.full = p;
        if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad)) {
            rf.size = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
            rf.ft = fad.ftLastWriteTime;
        }
        out[Lower(rel)] = rf;
    }
    return out;
}

static bool FilesEqualContent(const std::wstring& a, const std::wstring& b)
{
    HANDLE ha = CreateFileW(a.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    HANDLE hb = CreateFileW(b.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (ha == INVALID_HANDLE_VALUE || hb == INVALID_HANDLE_VALUE) {
        if (ha != INVALID_HANDLE_VALUE) CloseHandle(ha);
        if (hb != INVALID_HANDLE_VALUE) CloseHandle(hb);
        return false;
    }
    std::vector<unsigned char> ba(65536), bb(65536);
    bool same = true;
    while (true) {
        DWORD ga = 0, gb = 0;
        BOOL ra = ReadFile(ha, ba.data(), (DWORD)ba.size(), &ga, nullptr);
        BOOL rb = ReadFile(hb, bb.data(), (DWORD)bb.size(), &gb, nullptr);
        if (!ra || !rb || ga != gb) { same = ga == gb; break; }
        if (!ga) break;
        if (memcmp(ba.data(), bb.data(), ga) != 0) { same = false; break; }
    }
    CloseHandle(ha);
    CloseHandle(hb);
    return same;
}

std::vector<SyncRow> ComputeSync(const std::wstring& leftDir, const std::wstring& rightDir, const SyncOptions& opts)
{
    auto L = CollectRel(NormalizeDir(leftDir));
    auto R = CollectRel(NormalizeDir(rightDir));
    std::vector<SyncRow> rows;
    auto fmtTime = [](FILETIME ft) {
        SYSTEMTIME st{}; FILETIME loc{}; FileTimeToLocalFileTime(&ft, &loc); FileTimeToSystemTime(&loc, &st);
        wchar_t buf[64];
        swprintf_s(buf, L"%02d.%02d.%04d %02d:%02d", st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute);
        return std::wstring(buf);
    };
    for (const auto& [key, lf] : L) {
        auto it = R.find(key);
        SyncRow row;
        row.rel = lf.rel;
        row.info = FormatThousands(lf.size) + L"  " + fmtTime(lf.ft);
        if (it == R.end()) {
            row.dir = SyncDir::LeftToRight;
            row.info += L"  (only left)";
            rows.push_back(row);
            continue;
        }
        const RelFile& rf = it->second;
        bool diff = false;
        if (opts.bySize && lf.size != rf.size) diff = true;
        if (opts.byDate && memcmp(&lf.ft, &rf.ft, sizeof(FILETIME)) != 0) diff = true;
        if (opts.byContent) {
            if (lf.size != rf.size) diff = true;
            else if (!FilesEqualContent(lf.full, rf.full)) diff = true;
        }
        if (!diff) continue;
        row.info += L"  <->  " + FormatThousands(rf.size) + L"  " + fmtTime(rf.ft);
        ULARGE_INTEGER a, b;
        a.HighPart = lf.ft.dwHighDateTime; a.LowPart = lf.ft.dwLowDateTime;
        b.HighPart = rf.ft.dwHighDateTime; b.LowPart = rf.ft.dwLowDateTime;
        row.dir = (b.QuadPart > a.QuadPart) ? SyncDir::RightToLeft : SyncDir::LeftToRight;
        rows.push_back(row);
    }
    for (const auto& [key, rf] : R) {
        if (L.count(key)) continue;
        SyncRow row;
        row.rel = rf.rel;
        row.dir = SyncDir::RightToLeft;
        row.info = FormatThousands(rf.size) + L"  " + fmtTime(rf.ft) + L"  (only right)";
        rows.push_back(row);
    }
    return rows;
}

bool ApplySync(HWND owner, const std::wstring& leftDir, const std::wstring& rightDir,
               const std::vector<SyncRow>& rows)
{
    std::wstring L = NormalizeDir(leftDir), R = NormalizeDir(rightDir);
    OperationProgress prog;
    prog.Create(owner, L"Synchronize Directories");
    int total = 0;
    for (const auto& r : rows) if (r.dir != SyncDir::None) ++total;
    int done = 0;
    for (const auto& r : rows) {
        if (r.dir == SyncDir::None) continue;
        prog.Pump();
        if (prog.Cancelled()) { prog.Close(); return false; }
        std::wstring src = JoinPath(r.dir == SyncDir::LeftToRight ? L : R, r.rel);
        std::wstring dst = JoinPath(r.dir == SyncDir::LeftToRight ? R : L, r.rel);
        prog.SetText(r.rel);
        prog.SetProgress((uint64_t)done, (uint64_t)std::max(1, total));
        ++done;
        MakeDirs(ParentOf(dst));
        // silent copy (overwrite)
        HANDLE in = CreateFileW(src.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (in == INVALID_HANDLE_VALUE) continue;
        HANDLE out = CreateFileW(dst.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (out == INVALID_HANDLE_VALUE) { CloseHandle(in); continue; }
        std::vector<char> buf(65536);
        while (true) {
            DWORD got = 0;
            if (!ReadFile(in, buf.data(), (DWORD)buf.size(), &got, nullptr) || !got) break;
            DWORD put = 0;
            WriteFile(out, buf.data(), got, &put, nullptr);
        }
        CloseHandle(out);
        CloseHandle(in);
    }
    prog.Close();
    return true;
}

bool CompareContentDialog(HWND owner, const std::wstring& a, const std::wstring& b)
{
    HANDLE ha = CreateFileW(a.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    HANDLE hb = CreateFileW(b.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (ha == INVALID_HANDLE_VALUE || hb == INVALID_HANDLE_VALUE) {
        if (ha != INVALID_HANDLE_VALUE) CloseHandle(ha);
        if (hb != INVALID_HANDLE_VALUE) CloseHandle(hb);
        TcMsg(owner, L"Cannot open file(s) for comparison!", L"Compare By Content", { L"OK" });
        return false;
    }
    std::vector<unsigned char> ba(65536), bb(65536);
    uint64_t offset = 0, diffBytes = 0;
    int64_t firstDiff = -1;
    while (true) {
        DWORD ga = 0, gb = 0;
        ReadFile(ha, ba.data(), (DWORD)ba.size(), &ga, nullptr);
        ReadFile(hb, bb.data(), (DWORD)bb.size(), &gb, nullptr);
        DWORD n = std::min(ga, gb);
        for (DWORD i = 0; i < n; ++i) {
            if (ba[i] != bb[i]) {
                ++diffBytes;
                if (firstDiff < 0) firstDiff = (int64_t)(offset + i);
            }
        }
        diffBytes += (ga > gb) ? (ga - gb) : (gb - ga);
        offset += n;
        if (!ga || !gb || ga < ba.size() || gb < bb.size()) break;
    }
    CloseHandle(ha);
    CloseHandle(hb);
    std::wstring text;
    if (diffBytes == 0)
        text = L"Files are identical:\r\n" + a + L"\r\n" + b;
    else
        text = L"Files are different!\r\nDiffering bytes: " + FormatThousands(diffBytes) +
               L"\r\nFirst difference at offset: " + FormatThousands((uint64_t)std::max<int64_t>(0, firstDiff));
    TcMsg(owner, text, L"Compare By Content", { L"OK" });
    return diffBytes == 0;
}

// ------------------------------------------------------------------ descript.ion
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

std::map<std::wstring, std::wstring> LoadComments(const std::wstring& dir)
{
    std::map<std::wstring, std::wstring> out;
    std::wstring path = JoinPath(dir, L"descript.ion");
    std::ifstream f(path, std::ios::binary);
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::string name, comment;
        if (line[0] == '"') {
            size_t end = line.find('"', 1);
            if (end == std::string::npos) continue;
            name = line.substr(1, end - 1);
            comment = end + 1 < line.size() ? line.substr(end + 1) : "";
        } else {
            size_t sp = line.find(' ');
            if (sp == std::string::npos) continue;
            name = line.substr(0, sp);
            comment = line.substr(sp + 1);
        }
        while (!comment.empty() && comment[0] == ' ') comment.erase(comment.begin());
        out[Lower(AnsiToWide(name))] = AnsiToWide(comment);
    }
    return out;
}

void SaveComment(const std::wstring& dir, const std::wstring& name, const std::wstring& comment)
{
    auto all = LoadComments(dir);
    if (comment.empty()) all.erase(Lower(name));
    else all[Lower(name)] = comment;
    std::vector<std::pair<std::wstring, std::wstring>> rows;
    // preserve original casing: re-read raw names is overkill; use stored keys capitalized as given for new, others lower is acceptable for descript.ion matching by TC (case-insensitive)
    std::string content;
    for (const auto& [k, v] : all) {
        std::wstring disp = k;
        if (_wcsicmp(k.c_str(), name.c_str()) == 0) disp = name;
        std::string an = WideToAnsi(disp);
        std::string av = WideToAnsi(v);
        if (an.find(' ') != std::string::npos)
            content += "\"" + an + "\" " + av + "\r\n";
        else
            content += an + " " + av + "\r\n";
    }
    WriteBytesFile(JoinPath(dir, L"descript.ion"), content.data(), content.size());
}
