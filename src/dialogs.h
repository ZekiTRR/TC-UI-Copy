#pragma once
#include "framework.h"
#include "settings.h"

// --- generic TC-style dialogs (near 1:1 with the originals) ---

int TcMsg(HWND owner, const std::wstring& text, const wchar_t* caption,
          const std::vector<std::wstring>& buttons, int defButton = 0);
inline int TcMsg2(HWND owner, const std::wstring& text, const wchar_t* caption,
                  const wchar_t* b1, const wchar_t* b2)
{
    return TcMsg(owner, text, caption, { b1, b2 }, 0);
}
inline bool TcConfirm(HWND owner, const std::wstring& text, const wchar_t* caption = L"Total Commander")
{
    return TcMsg(owner, text, caption, { L"OK", L"Cancel" }, 0) == 0;
}
bool TcInput(HWND owner, const wchar_t* caption, const wchar_t* prompt,
             std::wstring& inout, bool multiline = false);
bool TcInputMask(HWND owner, const wchar_t* caption, std::wstring& mask);

class OperationProgress {
public:
    bool Create(HWND owner, const wchar_t* title);
    void SetText(const std::wstring& text);
    void SetProgress(uint64_t cur, uint64_t total);
    bool Cancelled() const { return cancelled_; }
    void SetCancelled(bool v) { cancelled_ = v; }
    void Pump();
    void Close();
    ~OperationProgress();
private:
    struct Impl;
    Impl* impl_ = nullptr;
    bool cancelled_ = false;
    HWND owner_ = nullptr;
    HWND dlg_ = nullptr;
    HWND label_ = nullptr;
    HWND bar_ = nullptr;
};

struct PackOptions {
    std::wstring archive;
    bool subdirs = true;
    bool separate = false;
    bool moveAfter = false;
};
bool ShowPackDialog(HWND owner, PackOptions& opts);

struct UnpackOptions {
    std::wstring target;
    bool keepPaths = true;
    bool overwriteAsk = true;
};
bool ShowUnpackDialog(HWND owner, UnpackOptions& opts);

struct AttrOptions {
    bool readOnly = false, hidden = false, system = false, archive = false;
    bool subdirs = true, files = true;
};
bool ShowAttributesDialog(HWND owner, DWORD initialAttrs, AttrOptions& opts);

struct SearchOptions {
    std::wstring nameMask = L"*.*";
    std::wstring text;
    bool useText = false;
    uint64_t minSize = 0, maxSize = 0;
    bool useSize = false;
    std::wstring dateFrom, dateTo;
};
bool ShowSearchDialog(HWND owner, SearchOptions& opts);

struct MultiRenameOptions {
    std::wstring pattern = L"[N]";
    std::wstring search;
    std::wstring replace;
    bool lowercase = false;
    bool uppercase = false;
};
std::vector<std::wstring> MultiRenameCompute(const std::vector<std::wstring>& inputs,
                                             const MultiRenameOptions& opts);
bool ShowMultiRenameDialog(HWND owner, const std::vector<std::wstring>& inputs,
                           MultiRenameOptions& opts, std::vector<std::wstring>& outputs);

enum class SyncDir { None, LeftToRight, RightToLeft };
struct SyncRow {
    std::wstring rel;
    std::wstring info;
    SyncDir dir = SyncDir::LeftToRight;
};
struct SyncOptions {
    bool byName = true, byDate = true, bySize = false, byContent = false;
};
bool ShowSyncDialog(HWND owner, std::vector<SyncRow>& rows, SyncOptions& opts,
                    const std::function<std::vector<SyncRow>(const SyncOptions&)>& recompute = {});

struct FtpConnectOptions {
    std::wstring host, user, password;
    int port = 21;
    bool passive = true, anonymous = false, ssl = false;
};
bool ShowFtpConnectDialog(HWND owner, FtpConnectOptions& opts);

struct ConfigOptions {
    bool dark = false;
    int fontHeight = 12;
    bool showHidden = false;
    bool confirmDelete = true;
    bool confirmOverwrite = true;
};
bool ShowConfigDialog(HWND owner, ConfigOptions& opts);

enum class HotlistAction { Close, Go, Add, Delete };
HotlistAction ShowHotlistDialog(HWND owner, const std::vector<std::wstring>& dirs,
                                const std::wstring& current, std::wstring& chosen);

bool ShowCdTreeDialog(HWND owner, const std::vector<std::wstring>& dirs, std::wstring& chosen);
bool ShowButtonBarDialog(HWND owner, const wchar_t* caption, std::wstring& barFile);
void ShowTextDialog(HWND owner, const wchar_t* caption, const std::wstring& text);
void ShowAboutDialog(HWND owner);

HWND ShowViewer(HWND owner, const std::wstring& path);
HWND ShowEditor(HWND owner, const std::wstring& path);
