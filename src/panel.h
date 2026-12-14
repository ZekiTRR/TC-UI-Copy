#pragma once
#include "framework.h"
#include "ftp.h"
#include "plugins.h"

struct FileEntry {
    std::wstring name;
    std::wstring ext;
    uint64_t size = 0;
    FILETIME ft{};
    DWORD attrs = 0;
    bool dir = false;
    HICON icon = nullptr;
    std::wstring full;
    std::wstring arcName;  // path inside archive / remote path for ftp/wfx
};

struct DropPayload {
    int panelIndex = 0;
    std::vector<std::wstring> paths;
};

enum class PanelMode { Normal, Archive, Ftp, Wfx, Virtual };

class FilePanel {
public:
    bool Create(HWND parent, int index);
    void Layout(int x, int y, int w, int h);
    void SetActive(bool active);
    void Navigate(const std::wstring& path);
    void Refresh();
    void GoUp();
    void FocusPanel();
    void Command(const std::wstring& cmd);
    void HistoryBack();
    void HistoryForward();
    HWND Hwnd() const { return hwnd_; }
    int Index() const { return index_; }
    std::wstring Path() const;
    const std::wstring& Filter() const { return filter_; }
    int ViewMode() const { return view_; }
    int SortColumn() const { return sortCol_; }
    bool Ascending() const { return ascending_; }
    bool IsActive() const { return active_; }
    PanelMode Mode() const { return mode_; }
    bool IsArchive() const { return mode_ == PanelMode::Archive; }
    bool IsFtp() const { return mode_ == PanelMode::Ftp; }
    bool IsWfx() const { return mode_ == PanelMode::Wfx; }
    bool IsVirtual() const { return mode_ == PanelMode::Virtual; }
    const std::wstring& ArchiveFile() const { return archiveFile_; }
    WcxPlugin* ArchivePlugin() const { return archivePlugin_; }
    const std::wstring& FtpDir() const { return ftpDir_; }
    FtpSession* Ftp() const { return ftp_.get(); }
    WfxPlugin* Wfx() const { return wfxPlugin_; }
    WfxSession* WfxSess() { return &wfxSession_; }
    const std::wstring& WfxDir() const { return wfxDir_; }
    const std::wstring& VirtualTitle() const { return virtualTitle_; }
    const std::vector<FileEntry>& Entries() const { return entries_; }
    int CursorIndex() const { return selected_; }
    const FileEntry* CursorEntry() const
    {
        return (selected_ >= 0 && selected_ < (int)entries_.size()) ? &entries_[selected_] : nullptr;
    }
    bool ShowHidden() const { return showHidden_; }

    // selection
    bool HasSelection() const;
    std::vector<FileEntry> SelectedEntries() const;
    std::vector<std::wstring> SelectedPaths() const;
    std::vector<std::wstring> MarkedFullPaths() const;
    void SelectAll();
    void ClearSelection();
    void InvertSelection();
    void SelectByMask(const std::wstring& mask, bool select);
    void SelectSameExtension();
    void ToggleMark(int i);
    void SaveSelectionNames();
    void RestoreSelection();
    void MarkByFullPaths(const std::vector<std::wstring>& fulls, bool clearFirst);

    // view / sort / filter
    void SetFilter(const std::wstring& f);
    void SetViewMode(int v);
    void SetSortColumn(int col);
    void ToggleReverseOrder();
    void SetShowHidden(bool v);

    // tabs
    std::vector<std::wstring> Tabs() const { return tabs_; }
    int ActiveTab() const { return activeTab_; }
    void SetTabs(const std::vector<std::wstring>& tabs, int active);
    void NewTab();
    void CloseTab();
    void SwitchTab(int i);

    // modes
    void EnterArchiveFile(const std::wstring& file, const std::wstring& inner, WcxPlugin* plugin);
    void SetVirtualEntries(const std::wstring& title, const std::vector<FileEntry>& entries, const std::wstring& basePath);
    void ClearVirtual();
    void SetBranchView(bool on);
    void SetTreeView(bool on);
    void SetOnlySelected(bool on);
    bool ConnectFtp(const std::wstring& host, int port, const std::wstring& user,
                    const std::wstring& password, bool passive, bool ssl, std::wstring& error);
    void DisconnectFtp();
    bool OpenWfx(WfxPlugin* plugin);
    void CloseWfx();
    void SetQuickView(bool on, const std::wstring& file);
    void UpdateQuickViewFile(const std::wstring& file);
    bool IsQuickView() const { return quickView_; }
    const std::wstring& QuickViewFile() const { return quickFile_; }

    void OpenCursor();
    void ViewCursor();
    void EditCursor();
    void InlineRename() { StartInlineRename(); }

private:
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(HWND, UINT, WPARAM, LPARAM);
    void Paint();
    void PaintHeader(HDC);
    void PaintTabs(HDC);
    void PaintColumns(HDC);
    void PaintList(HDC);
    void PaintStatus(HDC);
    void PaintQuickView(HDC);
    void PaintThumbs(HDC);
    void SortEntries();
    void UpdateVolume();
    void EnsureVisible();
    int RowAt(int x, int y) const;
    void OpenEntry(int i);
    std::wstring ExtractToTempForOpen(const FileEntry& e);
    void ShowDriveMenu();
    void ShowTabMenu();
    void SelectRow(int i, bool ensure);
    void MoveCursor(int i, bool extend);
    int ColumnAt(int x) const;
    void NotifyParent(UINT msg);
    RECT HeaderRectFor(int i) const { return {}; }
    std::wstring EncodeCurrentTab() const;
    bool DecodeTab(const std::wstring& enc);
    void UpdateCurrentTab();
    int ThumbCols() const;
    int ThumbVisibleCount() const;
    HBITMAP ThumbFor(const std::wstring& path);
    void StartInlineRename();
    static LRESULT CALLBACK RenameSubProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

    HWND hwnd_ = nullptr;
    int index_ = 0;
    int width_ = 0, height_ = 0;
    bool active_ = false;
    PanelMode mode_ = PanelMode::Normal;
    std::wstring path_ = L"C:\\";
    std::wstring preRemotePath_ = L"C:\\";
    std::wstring filter_ = L"*.*";
    std::wstring volumeText_;
    std::vector<FileEntry> entries_;
    std::vector<char> marked_;
    std::vector<std::wstring> savedNames_;
    int selected_ = -1;
    int anchor_ = -1;
    int top_ = 0;
    int hotBtn_ = -1;
    bool scrollDrag_ = false;
    int scrollDragOffset_ = 0;
    int sortCol_ = 0;
    bool ascending_ = true;
    int view_ = 1;  // 0 brief, 1 full, 2 thumbs, 3 comments, -1 unsorted handled by sortCol_
    bool showHidden_ = false;
    std::vector<std::wstring> history_;
    int histPos_ = -1;
    std::vector<std::wstring> tabs_;
    int activeTab_ = 0;
    mutable std::vector<RECT> tabRects_;

    std::wstring archiveFile_;
    std::wstring archiveInner_;
    WcxPlugin* archivePlugin_ = nullptr;
    std::vector<ZipEntry> archiveEntries_;

    std::unique_ptr<FtpSession> ftp_;
    std::wstring ftpDir_ = L"/";

    WfxPlugin* wfxPlugin_ = nullptr;
    WfxSession wfxSession_;
    std::wstring wfxDir_ = L"\\";

    std::vector<FileEntry> virtualEntries_;
    std::wstring virtualTitle_;
    std::wstring virtualBase_;
    bool branchOn_ = false;
    bool treeOn_ = false;

    bool quickView_ = false;
    std::wstring quickFile_;
    std::map<std::wstring, HBITMAP> thumbCache_;

    std::wstring quickSearch_;
    std::map<std::wstring, std::wstring> comments_;
    HWND renameEdit_ = nullptr;
    int renameIndex_ = -1;
    bool renameCancelled_ = false;

    RECT rcHeader_{}, rcTabs_{}, rcCols_{}, rcList_{}, rcStatus_{};
    RECT rcCombo_{}, rcRoot_{}, rcParent_{}, rcTabStar_{}, rcTabArrow_{};

    struct ColumnLayout {
        int nameX, extX, sizeX, dateX, attrX;
        int nameW, extW, sizeW, dateW, attrW;
    };
    ColumnLayout Columns() const;
};
