#include "dialogs.h"
#include "plugins.h"
#include "theme.h"
#include "util.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

// ---------------------------------------------------------------------------
// Small TC-style modal dialog framework built on raw child controls.
// ---------------------------------------------------------------------------

struct TcDialog {
    HWND hwnd = nullptr;
    HWND owner = nullptr;
    int result = IDCANCEL;
    bool autoDelete = false;
    bool closeOnCancelCmd = true;

    virtual ~TcDialog() = default;
    virtual bool OnCreate() { return true; }
    virtual void OnCommand(int id, int code, HWND ctl) { (void)id; (void)code; (void)ctl; }
    virtual void OnDestroy() {}

    HWND Label(int x, int y, int w, int h, const wchar_t* text, HMENU id = nullptr)
    {
        return Ctrl(L"STATIC", text, SS_LEFT, x, y, w, h, id);
    }
    HWND Edit(int x, int y, int w, int h, int id, const wchar_t* text = L"", DWORD extra = 0)
    {
        DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_LEFT | ES_AUTOHSCROLL | extra;
        HWND c = CreateWindowExW(0, L"EDIT", text, style, S(x), S(y), S(w), S(h), hwnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        if (c) SendMessageW(c, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
        return c;
    }
    HWND Button(int x, int y, int w, int h, int id, const wchar_t* text, bool def = false)
    {
        DWORD extra = def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON;
        HWND c = Ctrl(L"BUTTON", text, WS_TABSTOP | extra, x, y, w, h, (HMENU)(INT_PTR)id);
        return c;
    }
    HWND Check(int x, int y, int w, int h, int id, const wchar_t* text, bool checked = false)
    {
        HWND c = Ctrl(L"BUTTON", text, WS_TABSTOP | BS_AUTOCHECKBOX, x, y, w, h, (HMENU)(INT_PTR)id);
        if (c) SendMessageW(c, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
        return c;
    }
    HWND Combo(int x, int y, int w, int id)
    {
        HWND c = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                 S(x), S(y), S(w), S(200), hwnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        if (c) SendMessageW(c, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
        return c;
    }
    HWND List(int x, int y, int w, int h, int id, bool multi = false)
    {
        DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_HASSTRINGS;
        if (multi) style |= LBS_EXTENDEDSEL;
        HWND c = CreateWindowExW(0, L"LISTBOX", L"", style, S(x), S(y), S(w), S(h), hwnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        if (c) SendMessageW(c, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
        return c;
    }
    HWND Progress(int x, int y, int w, int id)
    {
        HWND c = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE, S(x), S(y), S(w), S(16), hwnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        if (c) {
            SendMessageW(c, PBM_SETRANGE, 0, MAKELPARAM(0, 1000));
            SendMessageW(c, PBM_SETSTEP, 10, 0);
        }
        return c;
    }
    HWND Group(int x, int y, int w, int h, const wchar_t* text)
    {
        return Ctrl(L"BUTTON", text, BS_GROUPBOX, x, y, w, h, nullptr);
    }
    HWND Ctrl(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, HMENU id)
    {
        HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), hwnd, id, g_hInst, nullptr);
        if (c) SendMessageW(c, WM_SETFONT, (WPARAM)g_fontUI, TRUE);
        return c;
    }

    static std::wstring GetText(HWND c)
    {
        wchar_t buf[4096]{};
        GetWindowTextW(c, buf, 4096);
        return buf;
    }
    static bool Checked(HWND c) { return c && SendMessageW(c, BM_GETCHECK, 0, 0) == BST_CHECKED; }

    void Close(int res)
    {
        result = res;
        DestroyWindow(hwnd);
    }

    bool ShowModal(HWND own, const wchar_t* title, int w, int h)
    {
        owner = own;
        if (!Create(title, w, h, true)) return false;
        bool wasEnabled = owner && IsWindowEnabled(owner);
        if (owner) EnableWindow(owner, FALSE);
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
        MSG msg{};
        while (IsWindow(hwnd) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == WM_KEYDOWN && (msg.hwnd == hwnd || IsChild(hwnd, msg.hwnd))) {
                if (msg.wParam == VK_ESCAPE) { PostMessageW(hwnd, WM_COMMAND, IDCANCEL, 0); continue; }
                if (msg.wParam == VK_RETURN) { PostMessageW(hwnd, WM_COMMAND, IDOK, 0); continue; }
            }
            if (IsDialogMessageW(hwnd, &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (owner && wasEnabled) {
            EnableWindow(owner, TRUE);
            SetForegroundWindow(owner);
            SetFocus(owner);
        }
        return result == IDOK;
    }

    HWND ShowModeless(HWND own, const wchar_t* title, int w, int h)
    {
        owner = own;
        if (!Create(title, w, h, false)) return nullptr;
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
        return hwnd;
    }

    bool Create(const wchar_t* title, int w, int h, bool modal)
    {
        static bool registered = false;
        if (!registered) {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = Proc;
            wc.hInstance = g_hInst;
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = nullptr;
            wc.lpszClassName = L"TCCloneDialog";
            RegisterClassExW(&wc);
            registered = true;
        }
        RECT wr{ 0, 0, S(w), S(h) };
        DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
        AdjustWindowRectEx(&wr, style, FALSE, 0);
        int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
        int ox = 0, oy = 0, ow = 0, oh = 0;
        if (owner && IsWindow(owner) && GetWindowRect(owner, &wr)) {
            ox = wr.left; oy = wr.top; ow = wr.right - wr.left; oh = wr.bottom - wr.top;
        } else {
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &wr, 0);
            ox = wr.left; oy = wr.top; ow = wr.right - wr.left; oh = wr.bottom - wr.top;
        }
        int x = ox + (ow - ww) / 2;
        int y = oy + (oh - wh) / 2;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        hwnd = CreateWindowExW(modal ? WS_EX_DLGMODALFRAME : 0, L"TCCloneDialog", title, style,
                               x, y, ww, wh, owner, nullptr, g_hInst, this);
        return hwnd != nullptr;
    }

    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
    {
        TcDialog* self = reinterpret_cast<TcDialog*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<TcDialog*>(cs->lpCreateParams);
            self->hwnd = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
        }
        if (!self) return DefWindowProcW(h, msg, wp, lp);
        switch (msg) {
        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(h, &rc);
            FillRectClr((HDC)wp, rc, tc::kFace);
            return 1;
        }
        case WM_CREATE:
            self->OnCreate();
            return 0;
        case WM_COMMAND:
            self->OnCommand(LOWORD(wp), HIWORD(wp), (HWND)lp);
            if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
                // dialogs that do not close themselves on OK/Cancel:
                if (self->closeOnCancelCmd && IsWindow(h) && self->result == IDCANCEL && LOWORD(wp) == IDCANCEL)
                    self->Close(IDCANCEL);
            }
            return 0;
        case WM_CLOSE:
            self->result = IDCANCEL;
            DestroyWindow(h);
            return 0;
        case WM_DESTROY:
            self->OnDestroy();
            if (self->autoDelete) {
                // delete after handler returns via PostMessage trick: use flag
                // (safe here: no further member access after this in modal loop except result read by caller object)
            }
            return 0;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSCROLLBAR: {
            HDC dc = (HDC)wp;
            static std::map<COLORREF, HBRUSH> brushes;
            auto brushFor = [&](COLORREF c) {
                auto it = brushes.find(c);
                if (it != brushes.end()) return it->second;
                HBRUSH b = CreateSolidBrush(c);
                brushes[c] = b;
                return b;
            };
            if (msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) {
                SetBkColor(dc, tc::kWhite);
                SetTextColor(dc, tc::kText);
                return (LRESULT)brushFor(tc::kWhite);
            }
            SetBkColor(dc, tc::kFace);
            SetTextColor(dc, tc::kText);
            return (LRESULT)brushFor(tc::kFace);
        }
        }
        return DefWindowProcW(h, msg, wp, lp);
    }
};

// ---------------------------------------------------------------------------

struct MsgDialog : TcDialog {
    std::wstring text;
    std::vector<std::wstring> buttons;
    int defBtn = 0;
    int chosen = -1;

    bool OnCreate() override {
        for (size_t i = 0; i < buttons.size(); ++i)
            Button(0, 0, 1, 1, 100 + (int)i, buttons[i].c_str(), (int)i == defBtn);
        HICON ico = LoadIconW(nullptr, IDI_INFORMATION);
        HWND pic = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_ICON,
                                   S(12), S(12), S(32), S(32), hwnd, nullptr, g_hInst, nullptr);
        if (pic && ico) SendMessageW(pic, STM_SETICON, (WPARAM)ico, 0);
        Label(52, 12, 330, 120, text.c_str());
        // size dialog to text/button row
        int bw = 90, total = (int)buttons.size() * (bw + 8);
        int x = 400 - total;
        for (size_t i = 0; i < buttons.size(); ++i) {
            HWND b = GetDlgItem(hwnd, 100 + (int)i);
            if (b) MoveWindow(b, S(x + (int)i * (bw + 8)), S(132), S(bw), S(23), TRUE);
            if ((int)i == defBtn && b) SetFocus(b);
        }
        return true;
    }
    void OnCommand(int id, int code, HWND) override {
        (void)code;
        if (id >= 100 && id < 100 + (int)buttons.size()) {
            chosen = id - 100;
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) {
            chosen = -1;
            result = IDCANCEL;
            DestroyWindow(hwnd);
        }
    }
};

int TcMsg(HWND owner, const std::wstring& text, const wchar_t* caption,
          const std::vector<std::wstring>& buttons, int defButton)
{
    MsgDialog d;
    d.text = text;
    d.buttons = buttons;
    d.defBtn = defButton;
    d.ShowModal(owner, caption, 400, 160);
    return d.chosen;
}

// ---------------------------------------------------------------------------

struct InputDialog : TcDialog {
    std::wstring prompt;
    std::wstring value;
    bool multiline = false;
    HWND edit = nullptr;

    bool OnCreate() override {
        int w = 380;
        Label(12, 12, w - 24, multiline ? 40 : 16, prompt.c_str());
        edit = Edit(12, multiline ? 32 : 12 + 18, w - 24, multiline ? 70 : 23, 200, value.c_str(),
                    multiline ? (ES_MULTILINE | WS_VSCROLL | ES_AUTOVSCROLL) : 0);
        int by = multiline ? 112 : 44;
        Button(w - 12 - 90, by, 90, 23, IDOK, L"OK", true);
        Button(w - 12 - 90 - 98, by, 90, 23, IDCANCEL, L"Cancel");
        if (edit) { SetFocus(edit); SendMessageW(edit, EM_SETSEL, 0, -1); }
        return true;
    }
    void OnCommand(int id, int, HWND) override {
        if (id == IDOK) {
            if (edit) value = GetText(edit);
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) {
            result = IDCANCEL;
            DestroyWindow(hwnd);
        }
    }
};

bool TcInput(HWND owner, const wchar_t* caption, const wchar_t* prompt,
             std::wstring& inout, bool multiline)
{
    InputDialog d;
    d.prompt = prompt;
    d.value = inout;
    d.multiline = multiline;
    bool ok = d.ShowModal(owner, caption, 380, multiline ? 150 : 82);
    if (ok) inout = d.value;
    return ok;
}

bool TcInputMask(HWND owner, const wchar_t* caption, std::wstring& mask)
{
    return TcInput(owner, caption, L"Enter file mask (e.g. *.txt):", mask);
}

// ---------------------------------------------------------------------------

struct ProgressDialog : TcDialog {
    OperationProgress* prog = nullptr;
    HWND label = nullptr;
    HWND bar = nullptr;

    bool OnCreate() override {
        closeOnCancelCmd = false;
        label = Label(12, 12, 360, 32, L"");
        bar = Progress(12, 52, 360, 200);
        Button(300, 84, 80, 23, IDCANCEL, L"Cancel");
        return true;
    }
    void OnCommand(int id, int, HWND) override {
        if (id == IDCANCEL && prog) prog->SetCancelled(true);
    }
};

struct OperationProgress::Impl {
    ProgressDialog* dlg = nullptr;
};

bool OperationProgress::Create(HWND owner, const wchar_t* title)
{
    owner_ = owner;
    impl_ = new Impl();
    auto* d = new ProgressDialog();
    d->prog = this;
    impl_->dlg = d;
    dlg_ = d->ShowModeless(owner, title, 390, 122);
    label_ = d->label;
    bar_ = d->bar;
    if (!dlg_) { delete d; delete impl_; impl_ = nullptr; return false; }
    if (owner_) EnableWindow(owner_, FALSE);
    return true;
}

void OperationProgress::SetText(const std::wstring& text)
{
    if (label_) SetWindowTextW(label_, text.c_str());
}

void OperationProgress::SetProgress(uint64_t cur, uint64_t total)
{
    if (!bar_) return;
    int pos = 0;
    if (total) pos = (int)(cur * 1000 / total);
    if (pos > 1000) pos = 1000;
    SendMessageW(bar_, PBM_SETPOS, pos, 0);
}

void OperationProgress::Pump()
{
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) { PostQuitMessage((int)msg.wParam); break; }
        if (msg.hwnd == dlg_ && msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            cancelled_ = true;
            continue;
        }
        if (IsDialogMessageW(dlg_, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void OperationProgress::Close()
{
    if (dlg_ && IsWindow(dlg_)) DestroyWindow(dlg_);
    if (impl_ && impl_->dlg) delete impl_->dlg;
    delete impl_;
    impl_ = nullptr;
    dlg_ = label_ = bar_ = nullptr;
    if (owner_ && IsWindow(owner_)) {
        EnableWindow(owner_, TRUE);
        SetForegroundWindow(owner_);
        SetFocus(owner_);
    }
}

OperationProgress::~OperationProgress()
{
    if (impl_) Close();
}

// ---------------------------------------------------------------------------

struct PackDialog : TcDialog {
    PackOptions* o = nullptr;
    HWND arch = nullptr, sub = nullptr, sep = nullptr, mov = nullptr;
    bool OnCreate() override {
        Label(12, 12, 360, 16, L"Pack file(s) to the file:");
        arch = Edit(12, 32, 360, 23, 200, o->archive.c_str());
        sub = Check(12, 66, 360, 20, 201, L"Include subdirectories", o->subdirs);
        sep = Check(12, 90, 360, 20, 202, L"Separate archives (via directory name)", o->separate);
        mov = Check(12, 114, 360, 20, 203, L"Move (Pack & DELETE) files", o->moveAfter);
        Button(280, 146, 90, 23, IDOK, L"Pack", true);
        Button(182, 146, 90, 23, IDCANCEL, L"Cancel");
        if (arch) { SetFocus(arch); SendMessageW(arch, EM_SETSEL, 0, -1); }
        return true;
    }
    void OnCommand(int id, int, HWND) override {
        if (id == IDOK) {
            o->archive = GetText(arch);
            o->subdirs = Checked(sub);
            o->separate = Checked(sep);
            o->moveAfter = Checked(mov);
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) { result = IDCANCEL; DestroyWindow(hwnd); }
    }
};

bool ShowPackDialog(HWND owner, PackOptions& opts)
{
    PackDialog d; d.o = &opts;
    return d.ShowModal(owner, L"Pack Files", 384, 182);
}

struct UnpackDialog : TcDialog {
    UnpackOptions* o = nullptr;
    HWND tgt = nullptr, keep = nullptr, ask = nullptr;
    bool OnCreate() override {
        Label(12, 12, 360, 16, L"Unpack selected file(s) to:");
        tgt = Edit(12, 32, 300, 23, 200, o->target.c_str());
        Button(320, 32, 52, 23, 300, L"...");
        Button(320, 32 + 30, 52, 23, 301, L"");
        keep = Check(12, 88, 360, 20, 201, L"Keep paths", o->keepPaths);
        ask = Check(12, 112, 360, 20, 202, L"Ask before overwriting", o->overwriteAsk);
        Button(280, 144, 90, 23, IDOK, L"OK", true);
        Button(182, 144, 90, 23, IDCANCEL, L"Cancel");
        HWND browse = GetDlgItem(hwnd, 301);
        if (browse) ShowWindow(browse, SW_HIDE);
        if (tgt) SetFocus(tgt);
        return true;
    }
    void OnCommand(int id, int, HWND) override {
        if (id == 300) {
            wchar_t dir[MAX_PATH * 2]{};
            BROWSEINFOW bi{};
            bi.hwndOwner = hwnd;
            bi.pszDisplayName = dir;
            bi.lpszTitle = L"Select target directory";
            bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
            LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
            if (pidl) {
                SHGetPathFromIDListW(pidl, dir);
                CoTaskMemFree(pidl);
                if (tgt) SetWindowTextW(tgt, dir);
            }
            return;
        }
        if (id == IDOK) {
            o->target = GetText(tgt);
            o->keepPaths = Checked(keep);
            o->overwriteAsk = Checked(ask);
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) { result = IDCANCEL; DestroyWindow(hwnd); }
    }
};

bool ShowUnpackDialog(HWND owner, UnpackOptions& opts)
{
    UnpackDialog d; d.o = &opts;
    return d.ShowModal(owner, L"Unpack", 384, 182);
}

struct AttrDialog : TcDialog {
    AttrOptions* o = nullptr;
    HWND r = nullptr, h = nullptr, s = nullptr, a = nullptr, sub = nullptr, fil = nullptr;
    bool OnCreate() override {
        Group(12, 12, 360, 96, L"Attributes");
        r = Check(24, 36, 160, 20, 200, L"Read-only&", o->readOnly);
        h = Check(24, 60, 160, 20, 201, L"Hidden&", o->hidden);
        s = Check(24, 84, 160, 20, 202, L"System&", o->system);
        a = Check(196, 36, 160, 20, 203, L"Archive&", o->archive);
        sub = Check(12, 120, 360, 20, 204, L"Also set for subdirectories", o->subdirs);
        fil = Check(12, 144, 360, 20, 205, L"Also set for files", o->files);
        Button(280, 176, 90, 23, IDOK, L"OK", true);
        Button(182, 176, 90, 23, IDCANCEL, L"Cancel");
        return true;
    }
    void OnCommand(int id, int, HWND) override {
        if (id == IDOK) {
            o->readOnly = Checked(r); o->hidden = Checked(h); o->system = Checked(s); o->archive = Checked(a);
            o->subdirs = Checked(sub); o->files = Checked(fil);
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) { result = IDCANCEL; DestroyWindow(hwnd); }
    }
};

bool ShowAttributesDialog(HWND owner, DWORD initialAttrs, AttrOptions& opts)
{
    opts.readOnly = (initialAttrs & FILE_ATTRIBUTE_READONLY) != 0;
    opts.hidden = (initialAttrs & FILE_ATTRIBUTE_HIDDEN) != 0;
    opts.system = (initialAttrs & FILE_ATTRIBUTE_SYSTEM) != 0;
    if (!(initialAttrs & FILE_ATTRIBUTE_ARCHIVE)) opts.archive = false;
    AttrDialog d; d.o = &opts;
    return d.ShowModal(owner, L"Change Attributes", 384, 212);
}

struct SearchDialog : TcDialog {
    SearchOptions* o = nullptr;
    HWND nameE = nullptr, textE = nullptr, useT = nullptr, sz = nullptr, mn = nullptr, mx = nullptr, d1 = nullptr, d2 = nullptr;
    bool OnCreate() override {
        Label(12, 12, 120, 16, L"Find files:");
        nameE = Edit(140, 10, 260, 23, 200, o->nameMask.c_str());
        useT = Check(12, 44, 200, 20, 201, L"Contains text:", o->useText);
        textE = Edit(140, 42, 260, 23, 202, o->text.c_str());
        sz = Check(12, 76, 124, 20, 203, L"File size (bytes):", o->useSize);
        mn = Edit(140, 74, 110, 23, 204, o->minSize ? std::to_wstring(o->minSize).c_str() : L"0");
        mx = Edit(258, 74, 142, 23, 205, o->maxSize ? std::to_wstring(o->maxSize).c_str() : L"0");
        Label(12, 108, 120, 16, L"Date from:");
        d1 = Edit(140, 106, 120, 23, 206, o->dateFrom.c_str());
        Label(268, 108, 60, 16, L"to:");
        d2 = Edit(320, 106, 80, 23, 207, o->dateTo.c_str());
        Button(308, 142, 92, 23, IDOK, L"Start search", true);
        Button(210, 142, 90, 23, IDCANCEL, L"Cancel");
        if (nameE) SetFocus(nameE);
        return true;
    }
    void OnCommand(int id, int, HWND) override {
        if (id == IDOK) {
            o->nameMask = GetText(nameE);
            o->text = GetText(textE);
            o->useText = Checked(useT);
            o->useSize = Checked(sz);
            o->minSize = _wcstoui64(GetText(mn).c_str(), nullptr, 10);
            o->maxSize = _wcstoui64(GetText(mx).c_str(), nullptr, 10);
            o->dateFrom = GetText(d1);
            o->dateTo = GetText(d2);
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) { result = IDCANCEL; DestroyWindow(hwnd); }
    }
};

bool ShowSearchDialog(HWND owner, SearchOptions& opts)
{
    SearchDialog d; d.o = &opts;
    return d.ShowModal(owner, L"Start Search", 412, 178);
}

// --- Multi-rename -----------------------------------------------------------

static bool ParseCounterToken(const wchar_t* p, size_t& consumed, int& width, int& start)
{
    // p points at "[C"
    if (p[0] != L'[' || p[1] != L'C') return false;
    width = 0;
    start = 1;
    size_t i = 2;
    if (p[i] >= L'0' && p[i] <= L'9') {
        width = p[i] - L'0';
        ++i;
    }
    if (p[i] == L':') {
        ++i;
        int v = 0;
        bool any = false;
        while (p[i] >= L'0' && p[i] <= L'9') { v = v * 10 + (p[i] - L'0'); ++i; any = true; }
        if (any) start = v;
    }
    if (p[i] != L']') return false;
    consumed = i + 1;
    return true;
}

std::vector<std::wstring> MultiRenameCompute(const std::vector<std::wstring>& inputs,
                                             const MultiRenameOptions& opts)
{
    std::vector<std::wstring> out;
    int counter = 1;
    bool counterStarted = false;
    for (const auto& full : inputs) {
        std::wstring name = full;
        size_t slash = name.find_last_of(L"\\/");
        if (slash != std::wstring::npos) name = name.substr(slash + 1);
        std::wstring base = name, ext;
        size_t dot = name.find_last_of(L'.');
        if (dot != std::wstring::npos && dot > 0) {
            base = name.substr(0, dot);
            ext = name.substr(dot + 1);
        }
        std::wstring result;
        bool hasExtToken = false;
        for (size_t i = 0; i < opts.pattern.size();) {
            wchar_t ch = opts.pattern[i];
            if (ch == L'[' && i + 1 < opts.pattern.size() && opts.pattern[i + 1] == L'<') {
                size_t end = opts.pattern.find(L'>', i + 2);
                if (end != std::wstring::npos) {
                    std::wstring field = opts.pattern.substr(i + 2, end - i - 2);
                    std::wstring want = field;
                    size_t dotp = want.find_last_of(L'.');
                    if (dotp != std::wstring::npos) want = want.substr(dotp + 1);
                    bool done = false;
                    for (auto& plug : const_cast<std::vector<WdxPlugin>&>(g_plugins.Wdx())) {
                        for (int fi = 0; fi < (int)plug.fields.size(); ++fi) {
                            if (_wcsicmp(plug.fields[fi].name.c_str(), want.c_str()) == 0) {
                                std::wstring val;
                                if (g_plugins.WdxGetValueText(&plug, full, fi, 0, val)) {
                                    result += val;
                                    done = true;
                                }
                                break;
                            }
                        }
                        if (done) break;
                    }
                    i = end + 1;
                    continue;
                }
            }
            if (ch == L'[' && i + 1 < opts.pattern.size()) {
                wchar_t t = opts.pattern[i + 1];
                if (t == L'N' && opts.pattern[i + 2] == L']') { result += base; i += 3; continue; }
                if (t == L'E' && opts.pattern[i + 2] == L']') { result += ext; hasExtToken = true; i += 3; continue; }
                size_t consumed = 0;
                int width = 0, start = 1;
                if (ParseCounterToken(opts.pattern.c_str() + i, consumed, width, start)) {
                    if (!counterStarted) { counter = start; counterStarted = true; }
                    wchar_t num[64]{};
                    if (width > 0)
                        swprintf_s(num, L"%0*d", width, counter);
                    else
                        swprintf_s(num, L"%d", counter);
                    result += num;
                    ++counter;
                    i += consumed;
                    continue;
                }
            }
            result.push_back(ch);
            ++i;
        }
        bool hasDot = result.find(L'.') != std::wstring::npos;
        if (!ext.empty() && !hasExtToken && !hasDot) {
            result += L".";
            result += ext;
        }
        if (!opts.search.empty()) {
            std::wstring r;
            size_t pos = 0;
            while (true) {
                size_t f = result.find(opts.search, pos);
                if (f == std::wstring::npos) { r += result.substr(pos); break; }
                r += result.substr(pos, f - pos);
                r += opts.replace;
                pos = f + opts.search.size();
            }
            result = r;
        }
        if (opts.lowercase) result = Lower(result);
        if (opts.uppercase) {
            for (auto& c : result) c = (wchar_t)towupper(c);
        }
        out.push_back(result);
    }
    return out;
}

struct MultiRenameDialog : TcDialog {
    MultiRenameOptions* o = nullptr;
    std::vector<std::wstring> inputs;
    std::vector<std::wstring>* outputs = nullptr;
    HWND patE = nullptr, srchE = nullptr, replE = nullptr, list = nullptr;

    void RefreshPreview()
    {
        std::vector<std::wstring> outs = MultiRenameCompute(inputs, *o);
        if (outputs) *outputs = outs;
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        for (size_t i = 0; i < inputs.size(); ++i) {
            std::wstring disp = inputs[i];
            size_t slash = disp.find_last_of(L"\\/");
            if (slash != std::wstring::npos) disp = disp.substr(slash + 1);
            std::wstring line = disp + L"  ->  " + outs[i];
            SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)line.c_str());
        }
    }
    void ReadControls()
    {
        o->pattern = GetText(patE);
        o->search = GetText(srchE);
        o->replace = GetText(replE);
    }
    bool OnCreate() override {
        Label(12, 12, 200, 16, L"Rename files to:");
        patE = Edit(12, 32, 420, 23, 200, o->pattern.c_str());
        Label(12, 64, 120, 16, L"Search for:");
        srchE = Edit(140, 62, 292, 23, 201, o->search.c_str());
        Label(12, 94, 120, 16, L"Replace with:");
        replE = Edit(140, 92, 292, 23, 202, o->replace.c_str());
        Label(12, 124, 420, 16, L"Preview ([N] name, [E] ext, [C1] counter):");
        list = List(12, 144, 420, 110, 203);
        Button(332, 266, 100, 23, IDOK, L"Start!", true);
        Button(224, 266, 100, 23, IDCANCEL, L"Cancel");
        RefreshPreview();
        if (patE) SetFocus(patE);
        return true;
    }
    void OnCommand(int id, int code, HWND) override {
        if (code == EN_CHANGE && (id == 200 || id == 201 || id == 202)) {
            ReadControls();
            RefreshPreview();
        } else if (id == IDOK) {
            ReadControls();
            RefreshPreview();
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) { result = IDCANCEL; DestroyWindow(hwnd); }
    }
};

bool ShowMultiRenameDialog(HWND owner, const std::vector<std::wstring>& inputs,
                           MultiRenameOptions& opts, std::vector<std::wstring>& outputs)
{
    MultiRenameDialog d;
    d.o = &opts;
    d.inputs = inputs;
    d.outputs = &outputs;
    return d.ShowModal(owner, L"Multi-Rename Tool", 444, 302);
}

// --- Synchronize ------------------------------------------------------------

struct SyncDialog : TcDialog {
    std::vector<SyncRow>* rows = nullptr;
    SyncOptions* opts = nullptr;
    std::function<std::vector<SyncRow>(const SyncOptions&)> recompute;
    HWND list = nullptr;
    HWND cName = nullptr, cDate = nullptr, cSize = nullptr, cContent = nullptr;

    static std::wstring RowText(const SyncRow& r)
    {
        wchar_t arrow[8] = L"  ";
        if (r.dir == SyncDir::LeftToRight) wcscpy_s(arrow, L"=>");
        else if (r.dir == SyncDir::RightToLeft) wcscpy_s(arrow, L"<=");
        return std::wstring(arrow) + L"  " + r.rel + L"    " + r.info;
    }
    void FillList()
    {
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        if (!rows) return;
        for (const auto& r : *rows)
            SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)RowText(r).c_str());
    }
    bool OnCreate() override {
        cName = Check(12, 12, 160, 20, 200, L"By name", opts->byName);
        cDate = Check(180, 12, 160, 20, 201, L"By date", opts->byDate);
        cSize = Check(12, 36, 160, 20, 202, L"By size", opts->bySize);
        cContent = Check(180, 36, 160, 20, 203, L"By content", opts->byContent);
        Button(350, 12, 82, 23, 300, L"Compare");
        list = List(12, 66, 420, 150, 204);
        Label(12, 222, 420, 16, L"Double-click a row to change direction (=> left to right, <= right to left).");
        Button(320, 244, 112, 23, IDOK, L"Synchronize", true);
        Button(222, 244, 90, 23, IDCANCEL, L"Close");
        FillList();
        return true;
    }
    void OnCommand(int id, int code, HWND) override {
        if (id == 300) {
            opts->byName = Checked(cName);
            opts->byDate = Checked(cDate);
            opts->bySize = Checked(cSize);
            opts->byContent = Checked(cContent);
            if (recompute) {
                *rows = recompute(*opts);
                FillList();
            }
        } else if (id == 204 && code == LBN_DBLCLK) {
            int idx = (int)SendMessageW(list, LB_GETCURSEL, 0, 0);
            if (rows && idx >= 0 && idx < (int)rows->size()) {
                SyncRow& r = (*rows)[idx];
                if (r.dir == SyncDir::LeftToRight) r.dir = SyncDir::RightToLeft;
                else if (r.dir == SyncDir::RightToLeft) r.dir = SyncDir::None;
                else r.dir = SyncDir::LeftToRight;
                wchar_t buf[2048]{};
                wcscpy_s(buf, RowText(r).c_str());
                SendMessageW(list, LB_DELETESTRING, idx, 0);
                SendMessageW(list, LB_INSERTSTRING, idx, (LPARAM)buf);
                SendMessageW(list, LB_SETCURSEL, idx, 0);
            }
        } else if (id == IDOK) { result = IDOK; DestroyWindow(hwnd); }
        else if (id == IDCANCEL) { result = IDCANCEL; DestroyWindow(hwnd); }
    }
};

bool ShowSyncDialog(HWND owner, std::vector<SyncRow>& rows, SyncOptions& opts,
                    const std::function<std::vector<SyncRow>(const SyncOptions&)>& recompute)
{
    SyncDialog d;
    d.rows = &rows;
    d.opts = &opts;
    d.recompute = recompute;
    return d.ShowModal(owner, L"Synchronize Directories", 444, 282);
}

// --- FTP connect ------------------------------------------------------------

struct FtpDialog : TcDialog {
    FtpConnectOptions* o = nullptr;
    HWND hostE = nullptr, portE = nullptr, userE = nullptr, passE = nullptr;
    HWND anonC = nullptr, passC = nullptr, sslC = nullptr;

    bool OnCreate() override {
        Label(12, 12, 80, 16, L"Server:");
        hostE = Edit(100, 10, 332, 23, 200, o->host.c_str());
        Label(12, 42, 80, 16, L"Port:");
        portE = Edit(100, 40, 80, 23, 201, std::to_wstring(o->port).c_str());
        Label(12, 72, 80, 16, L"User name:");
        userE = Edit(100, 70, 332, 23, 202, o->user.c_str());
        Label(12, 102, 80, 16, L"Password:");
        passE = Edit(100, 100, 332, 23, 203, o->password.c_str(), ES_PASSWORD);
        anonC = Check(12, 132, 200, 20, 204, L"Anonymous login", o->anonymous);
        passC = Check(12, 156, 200, 20, 205, L"Passive mode", o->passive);
        sslC = Check(220, 156, 212, 20, 206, L"Use SSL/TLS (FTPS)", o->ssl);
        Button(332, 190, 100, 23, IDOK, L"Connect", true);
        Button(224, 190, 100, 23, IDCANCEL, L"Cancel");
        if (hostE) SetFocus(hostE);
        return true;
    }
    void OnCommand(int id, int code, HWND) override {
        (void)code;
        if (id == 204) {
            bool anon = Checked(anonC);
            EnableWindow(userE, !anon);
            EnableWindow(passE, !anon);
            if (anon) {
                SetWindowTextW(userE, L"anonymous");
                SetWindowTextW(passE, L"user@tcclone");
            }
        } else if (id == IDOK) {
            o->host = GetText(hostE);
            o->port = _wtoi(GetText(portE).c_str());
            o->user = GetText(userE);
            o->password = GetText(passE);
            o->anonymous = Checked(anonC);
            o->passive = Checked(passC);
            o->ssl = Checked(sslC);
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) { result = IDCANCEL; DestroyWindow(hwnd); }
    }
};

bool ShowFtpConnectDialog(HWND owner, FtpConnectOptions& opts)
{
    FtpDialog d; d.o = &opts;
    return d.ShowModal(owner, L"FTP Connect", 444, 226);
}

// --- Configuration ----------------------------------------------------------

struct ConfigDialog : TcDialog {
    ConfigOptions* o = nullptr;
    HWND darkC = nullptr, fontC = nullptr, hidC = nullptr, delC = nullptr, ovrC = nullptr;
    bool OnCreate() override {
        Group(12, 12, 420, 120, L"Display");
        darkC = Check(24, 36, 300, 20, 200, L"Dark mode (Dark <-> Normal)", o->dark);
        Label(24, 64, 120, 16, L"Font size:");
        fontC = Combo(150, 62, 80, 201);
        for (int s = 8; s <= 16; ++s) {
            wchar_t buf[16];
            swprintf_s(buf, L"%d", s);
            int idx = (int)SendMessageW(fontC, CB_ADDSTRING, 0, (LPARAM)buf);
            if (s == o->fontHeight) SendMessageW(fontC, CB_SETCURSEL, idx, 0);
        }
        hidC = Check(24, 92, 300, 20, 202, L"Show hidden/system files", o->showHidden);
        Group(12, 140, 420, 90, L"Operation");
        delC = Check(24, 164, 300, 20, 203, L"Confirm file deletions", o->confirmDelete);
        ovrC = Check(24, 188, 300, 20, 204, L"Confirm overwriting files", o->confirmOverwrite);
        Button(332, 244, 100, 23, IDOK, L"OK", true);
        Button(224, 244, 100, 23, IDCANCEL, L"Cancel");
        Button(12, 244, 140, 23, 300, L"Plugins...");
        return true;
    }
    void OnCommand(int id, int, HWND) override {
        if (id == 300) {
            std::wstring line;
            if (TcInput(hwnd, L"Register Plugin", L"Format: KIND|path\\to\\plugin.wcx64|ext1;ext2\r\nKIND = WCX, WFX, WLX or WDX. Empty = remove last plugin:", line)) {
                if (line.empty()) {
                    if (!g_settings.plugins.empty()) g_settings.plugins.pop_back();
                } else {
                    size_t a = line.find(L'|');
                    size_t b = a == std::wstring::npos ? a : line.find(L'|', a + 1);
                    if (a != std::wstring::npos) {
                        PluginReg pr;
                        pr.kind = line.substr(0, a);
                        if (b == std::wstring::npos) pr.path = line.substr(a + 1);
                        else { pr.path = line.substr(a + 1, b - a - 1); pr.exts = line.substr(b + 1); }
                        g_settings.plugins.push_back(pr);
                    }
                }
                SaveSettings();
                g_plugins.LoadAll(owner);
            }
            return;
        }
        if (id == IDOK) {
            o->dark = Checked(darkC);
            wchar_t buf[32]{};
            int sel = (int)SendMessageW(fontC, CB_GETCURSEL, 0, 0);
            if (sel >= 0) {
                SendMessageW(fontC, CB_GETLBTEXT, sel, (LPARAM)buf);
                o->fontHeight = _wtoi(buf);
            }
            o->showHidden = Checked(hidC);
            o->confirmDelete = Checked(delC);
            o->confirmOverwrite = Checked(ovrC);
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) { result = IDCANCEL; DestroyWindow(hwnd); }
    }
};

bool ShowConfigDialog(HWND owner, ConfigOptions& opts)
{
    ConfigDialog d; d.o = &opts;
    return d.ShowModal(owner, L"Options", 444, 282);
}

// --- Hotlist / CD tree / button bar / generic text --------------------------

struct HotlistDialog : TcDialog {
    const std::vector<std::wstring>* dirs = nullptr;
    std::wstring current;
    std::wstring* chosen = nullptr;
    HotlistAction action = HotlistAction::Close;
    HWND list = nullptr;

    bool OnCreate() override {
        Label(12, 12, 360, 16, L"Directory hotlist (Ctrl+D):");
        list = List(12, 32, 360, 150, 200);
        for (const auto& d : *dirs)
            SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)d.c_str());
        Button(280, 194, 92, 23, 300, L"Go to!", true);
        Button(182, 194, 90, 23, 301, L"Add...");
        Button(84, 194, 90, 23, 302, L"Delete");
        Button(280, 224, 92, 23, IDCANCEL, L"Close");
        return true;
    }
    std::wstring Selected()
    {
        int idx = (int)SendMessageW(list, LB_GETCURSEL, 0, 0);
        if (idx < 0) return {};
        wchar_t buf[1024]{};
        SendMessageW(list, LB_GETTEXT, idx, (LPARAM)buf);
        return buf;
    }
    void OnCommand(int id, int code, HWND) override {
        if (id == 300 || (id == 200 && code == LBN_DBLCLK)) {
            if (chosen) *chosen = Selected();
            action = HotlistAction::Go;
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == 301) {
            action = HotlistAction::Add;
            if (chosen) *chosen = current;
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == 302) {
            action = HotlistAction::Delete;
            if (chosen) *chosen = Selected();
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) {
            action = HotlistAction::Close;
            result = IDCANCEL;
            DestroyWindow(hwnd);
        }
    }
};

HotlistAction ShowHotlistDialog(HWND owner, const std::vector<std::wstring>& dirs,
                                const std::wstring& current, std::wstring& chosen)
{
    HotlistDialog d;
    d.dirs = &dirs;
    d.current = current;
    d.chosen = &chosen;
    d.ShowModal(owner, L"Directory Hotlist", 384, 262);
    return d.action;
}

struct CdTreeDialog : TcDialog {
    const std::vector<std::wstring>* dirs = nullptr;
    std::wstring* chosen = nullptr;
    HWND list = nullptr;
    bool OnCreate() override {
        Label(12, 12, 360, 16, L"Select directory (CD Tree):");
        list = List(12, 32, 380, 220, 200);
        for (const auto& d : *dirs)
            SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)d.c_str());
        Button(296, 264, 96, 23, IDOK, L"OK", true);
        Button(192, 264, 96, 23, IDCANCEL, L"Cancel");
        return true;
    }
    void OnCommand(int id, int code, HWND) override {
        if (id == IDOK || (id == 200 && code == LBN_DBLCLK)) {
            int idx = (int)SendMessageW(list, LB_GETCURSEL, 0, 0);
            if (idx >= 0 && chosen) {
                wchar_t buf[1024]{};
                SendMessageW(list, LB_GETTEXT, idx, (LPARAM)buf);
                *chosen = buf;
            }
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) { result = IDCANCEL; DestroyWindow(hwnd); }
    }
};

bool ShowCdTreeDialog(HWND owner, const std::vector<std::wstring>& dirs, std::wstring& chosen)
{
    CdTreeDialog d;
    d.dirs = &dirs;
    d.chosen = &chosen;
    return d.ShowModal(owner, L"CD Tree", 404, 302);
}

struct BarDialog : TcDialog {
    std::wstring* file = nullptr;
    HWND edit = nullptr;
    bool OnCreate() override {
        Label(12, 12, 360, 16, L"Button bar file:");
        edit = Edit(12, 32, 280, 23, 200, file->c_str());
        Button(300, 32, 80, 23, 300, L"Browse...");
        Label(12, 66, 360, 32, L"Empty = use default.bar / vertical.bar next to the executable.");
        Button(280, 108, 100, 23, IDOK, L"Load", true);
        Button(182, 108, 90, 23, IDCANCEL, L"Cancel");
        return true;
    }
    void OnCommand(int id, int, HWND) override {
        if (id == 300) {
            wchar_t fn[MAX_PATH * 2]{};
            wcscpy_s(fn, file->c_str());
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"Button bar files (*.bar)\0*.bar\0All files (*.*)\0*.*\0";
            ofn.lpstrFile = fn;
            ofn.nMaxFile = (DWORD)std::size(fn);
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
            if (GetOpenFileNameW(&ofn)) SetWindowTextW(edit, fn);
            return;
        }
        if (id == IDOK) {
            *file = GetText(edit);
            result = IDOK;
            DestroyWindow(hwnd);
        } else if (id == IDCANCEL) { result = IDCANCEL; DestroyWindow(hwnd); }
    }
};

bool ShowButtonBarDialog(HWND owner, const wchar_t* caption, std::wstring& barFile)
{
    BarDialog d;
    d.file = &barFile;
    return d.ShowModal(owner, caption, 392, 146);
}

struct TextDialog : TcDialog {
    std::wstring text;
    bool OnCreate() override {
        HWND e = Edit(12, 12, 420, 240, 200, text.c_str(), ES_MULTILINE | WS_VSCROLL | ES_AUTOVSCROLL | ES_READONLY);
        if (e) {
            HFONT mono = CreateFontW(S(11), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                     OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                     FIXED_PITCH | FF_MODERN, L"Consolas");
            if (mono) SendMessageW(e, WM_SETFONT, (WPARAM)mono, TRUE);
        }
        Button(332, 264, 100, 23, IDOK, L"Close", true);
        return true;
    }
    void OnCommand(int id, int, HWND) override {
        if (id == IDOK || id == IDCANCEL) { result = IDOK; DestroyWindow(hwnd); }
    }
};

void ShowTextDialog(HWND owner, const wchar_t* caption, const std::wstring& text)
{
    TextDialog d;
    d.text = text;
    d.ShowModal(owner, caption, 444, 302);
}

void ShowAboutDialog(HWND owner)
{
    TcMsg(owner,
          L"Total Commander UI clone\n\n"
          L"C++ (MSVC, native Win32) reimplementation of the\n"
          L"Total Commander 11.58.1 interface.\n\n"
          L"Version: TCClone (x64)\n"
          L"Evaluation: cosmetic port with full file operations,\n"
          L"archives, FTP and plugin support (WCX/WFX/WLX/WDX).",
          L"About Total Commander", { L"OK" }, 0);
}

// --- Viewer / editor --------------------------------------------------------

static std::wstring ReadFileTextWide(const std::wstring& path, bool& binary)
{
    binary = false;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    size_t want = (size_t)std::min<int64_t>(sz.QuadPart, 8 * 1024 * 1024);
    std::vector<char> data(want);
    DWORD got = 0;
    if (want) ReadFile(h, data.data(), (DWORD)want, &got, nullptr);
    CloseHandle(h);
    data.resize(got);
    size_t nul = 0;
    for (char c : data) if (c == 0) ++nul;
    binary = nul > data.size() / 100;
    UINT cp = CP_ACP;
    if (data.size() >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF)
        cp = CP_UTF8;
    if (data.size() >= 2 && (unsigned char)data[0] == 0xFF && (unsigned char)data[1] == 0xFE)
        cp = 1200;
    int n = MultiByteToWideChar(cp, 0, data.data(), (int)data.size(), nullptr, 0);
    std::wstring out(n, L'\0');
    if (n) MultiByteToWideChar(cp, 0, data.data(), (int)data.size(), out.data(), n);
    if (!out.empty() && out[0] == 0xFEFF) out.erase(out.begin());
    // normalize newlines to CRLF for EDIT
    std::wstring norm;
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i] == L'\r') continue;
        if (out[i] == L'\n') norm += L"\r\n";
        else norm.push_back(out[i]);
    }
    return norm;
}

static std::wstring HexDump(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"(cannot open file)";
    std::vector<unsigned char> data(65536);
    DWORD got = 0;
    ReadFile(h, data.data(), (DWORD)data.size(), &got, nullptr);
    CloseHandle(h);
    data.resize(got);
    std::wstring out;
    wchar_t line[128];
    for (size_t off = 0; off < data.size(); off += 16) {
        wchar_t* p = line;
        p += swprintf_s(p, line + 128 - p, L"%08X  ", (unsigned)off);
        for (int i = 0; i < 16; ++i) {
            if (off + i < data.size()) p += swprintf_s(p, line + 128 - p, L"%02X ", data[off + i]);
            else p += swprintf_s(p, line + 128 - p, L"   ");
        }
        p += swprintf_s(p, line + 128 - p, L" ");
        for (int i = 0; i < 16; ++i) {
            unsigned char c = off + i < data.size() ? data[off + i] : (unsigned char)' ';
            *p++ = (c >= 32 && c < 127) ? (wchar_t)c : L'.';
        }
        *p = 0;
        out += line;
        out += L"\r\n";
    }
    return out;
}

struct ViewerDialog : TcDialog {
    std::wstring path;
    bool binary = false;
    HWND edit = nullptr;
    HWND hexC = nullptr;
    std::wstring textCache, hexCache;

    bool OnCreate() override {
        autoDelete = true;
        textCache = ReadFileTextWide(path, binary);
        hexCache = HexDump(path);
        edit = Edit(0, 0, 640, 420, 200, binary ? hexCache.c_str() : textCache.c_str(),
                    ES_MULTILINE | WS_VSCROLL | ES_AUTOVSCROLL | ES_READONLY);
        HFONT mono = CreateFontW(S(11), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 FIXED_PITCH | FF_MODERN, L"Consolas");
        if (edit && mono) SendMessageW(edit, WM_SETFONT, (WPARAM)mono, TRUE);
        hexC = Check(12, 428, 120, 20, 300, L"Hex mode", binary);
        Button(524, 426, 104, 23, IDOK, L"Close", true);
        Label(140, 428, 100, 20, L"Text");
        return true;
    }
    void OnCommand(int id, int code, HWND) override {
        (void)code;
        if (id == 300) {
            bool hex = Checked(hexC);
            SetWindowTextW(edit, hex ? hexCache.c_str() : textCache.c_str());
        } else if (id == IDOK || id == IDCANCEL) {
            result = IDOK;
            DestroyWindow(hwnd);
        }
    }
    void OnDestroy() override { delete this; }
};

HWND ShowViewer(HWND owner, const std::wstring& path)
{
    auto* d = new ViewerDialog();
    d->path = path;
    return d->ShowModeless(owner, path.c_str(), 640, 462);
}

struct EditorDialog : TcDialog {
    std::wstring path;
    HWND edit = nullptr;
    bool OnCreate() override {
        autoDelete = true;
        bool binary = false;
        std::wstring text = ReadFileTextWide(path, binary);
        edit = Edit(0, 0, 640, 420, 200, text.c_str(), ES_MULTILINE | WS_VSCROLL | ES_AUTOVSCROLL | ES_WANTRETURN);
        HFONT mono = CreateFontW(S(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 FIXED_PITCH | FF_MODERN, L"Consolas");
        if (edit && mono) SendMessageW(edit, WM_SETFONT, (WPARAM)mono, TRUE);
        Button(420, 428, 100, 23, 300, L"Save", true);
        Button(528, 428, 100, 23, IDOK, L"Close");
        return true;
    }
    void Save()
    {
        std::wstring text = GetText(edit);
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        int n = WideCharToMultiByte(CP_ACP, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
        std::string bytes(n, '\0');
        if (n) WideCharToMultiByte(CP_ACP, 0, text.c_str(), (int)text.size(), bytes.data(), n, nullptr, nullptr);
        DWORD written = 0;
        WriteFile(h, bytes.data(), (DWORD)bytes.size(), &written, nullptr);
        CloseHandle(h);
    }
    void OnCommand(int id, int, HWND) override {
        if (id == 300) Save();
        else if (id == IDOK || id == IDCANCEL) { result = IDOK; DestroyWindow(hwnd); }
    }
    void OnDestroy() override { delete this; }
};

HWND ShowEditor(HWND owner, const std::wstring& path)
{
    auto* d = new EditorDialog();
    d->path = path;
    return d->ShowModeless(owner, path.c_str(), 640, 462);
}
