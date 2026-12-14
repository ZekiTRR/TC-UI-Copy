#include "bars.h"
#include "theme.h"
#include "util.h"
#include <commctrl.h>

static bool IsWcIcons(const std::wstring& s)
{
    return Lower(s).find(L"wcmicons.dll") != std::wstring::npos;
}

static std::wstring TrimW(std::wstring s)
{
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return {};
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

static std::wstring WidenAnsi(const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), out.data(), n);
    return out;
}

static const std::map<std::wstring, std::wstring>& LoadCommandDescriptions()
{
    static std::map<std::wstring, std::wstring> cache;
    static bool loaded = false;
    if (loaded) return cache;
    loaded = true;
    std::wstring path = FindTcFile(L"TOTALCMD.INC");
    if (path.empty()) return cache;
    std::ifstream f(path, std::ios::binary);
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '[' || line[0] == ';') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string name = line.substr(0, eq);
        std::string rest = line.substr(eq + 1);
        size_t semi = rest.find(';');
        std::string desc = (semi == std::string::npos) ? std::string{} : rest.substr(semi + 1);
        std::wstring wname = Lower(WidenAnsi(name));
        std::wstring wdesc = TrimW(WidenAnsi(desc));
        size_t colon = wdesc.find(L": ");
        if (colon != std::wstring::npos && colon < 16)
            wdesc = TrimW(wdesc.substr(colon + 2));
        if (!wname.empty() && !wdesc.empty())
            cache[wname] = wdesc;
    }
    return cache;
}

static int CommandIcon(const std::wstring& cmd)
{
    static const std::map<std::wstring, int> map = {
        {L"cm_Rereadsource", 0},
        {L"cm_SrcShort", 3},
        {L"cm_SrcLong", 4},
        {L"cm_SrcThumbs", 26},
        {L"cm_SwitchSeparateTree", 51},
        {L"cm_DirBranch", 50},
        {L"cm_ExchangeSelection", 11},
        {L"cm_GotoPreviousDir", 18},
        {L"cm_GotoNextDir", 19},
        {L"cm_PackFiles", 30},
        {L"cm_UnpackFiles", 31},
        {L"cm_FtpConnect", 16},
        {L"cm_FtpNew", 17},
        {L"cm_SearchFor", 47},
        {L"cm_MultiRenameFiles", 46},
        {L"cm_FileSync", 48},
        {L"cm_CopyFullNamesToClip", 45},
        {L"cm_List", 27},
        {L"cm_Edit", 28},
        {L"cm_Copy", 62},
        {L"cm_RenMov", 63},
        {L"cm_MkDir", 29},
    };
    auto it = map.find(cmd);
    return it == map.end() ? -1 : it->second;
}

void ButtonBar::SetActiveCommand(const std::wstring& cmd)
{
    activeCmd_ = cmd;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

bool ButtonBar::Create(HWND parent, bool vertical)
{
    vertical_ = vertical;
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = Proc;
        wc.hInstance = g_hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = L"TCCloneButtonBar";
        RegisterClassExW(&wc);
        registered = true;
    }
    hwnd_ = CreateWindowExW(0, L"TCCloneButtonBar", nullptr,
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, 0, 0, parent, nullptr, g_hInst, this);
    if (hwnd_) {
        tip_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
            WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, hwnd_, nullptr, g_hInst, nullptr);
        if (tip_)
            SetWindowPos(tip_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    return hwnd_ != nullptr;
}

void ButtonBar::Parse(const std::wstring& file)
{
    items_.clear();
    wchar_t buf[1024]{};
    GetPrivateProfileStringW(L"Buttonbar", L"Buttoncount", L"0", buf, 1024, file.c_str());
    int count = _wtoi(buf);
    for (int i = 1; i <= count; ++i) {
        wchar_t key[64];
        wchar_t button[1024]{}, cmd[1024]{}, menu[1024]{};
        swprintf_s(key, L"button%d", i);
        GetPrivateProfileStringW(L"Buttonbar", key, L"", button, 1024, file.c_str());
        swprintf_s(key, L"cmd%d", i);
        GetPrivateProfileStringW(L"Buttonbar", key, L"", cmd, 1024, file.c_str());
        swprintf_s(key, L"menu%d", i);
        GetPrivateProfileStringW(L"Buttonbar", key, L"", menu, 1024, file.c_str());

        Item item;
        item.cmd = cmd;
        item.label = menu;
        if (wcscmp(cmd, L"-2") == 0 || (button[0] == 0 && cmd[0] == 0)) {
            item.sep = true;
            items_.push_back(std::move(item));
            continue;
        }
        int index = -1;
        std::wstring icon = button;
        size_t comma = icon.find(L',');
        if (comma != std::wstring::npos) {
            index = _wtoi(icon.c_str() + comma + 1);
            icon = icon.substr(0, comma);
        }
        if (IsWcIcons(icon)) {
            if (index < 0) index = CommandIcon(cmd);
            if (index >= 0) item.icon = g_icons.Get(index, 16);
        } else if (!icon.empty()) {
            item.icon = LoadFileIcon(icon, index < 0 ? 0 : index, 16);
        }
        if (!item.label.empty()) {
            item.tip = item.label;
        } else if (!item.cmd.empty()) {
            const auto& desc = LoadCommandDescriptions();
            auto it = desc.find(Lower(item.cmd));
            item.tip = (it != desc.end()) ? it->second : item.cmd;
        }
        items_.push_back(std::move(item));
    }
}

void ButtonBar::Load(const std::wstring& file)
{
    file_ = file;
    if (tip_ && hwnd_) {
        for (int i = 0; i < (int)items_.size(); ++i) {
            if (items_[i].sep) continue;
            TOOLINFOW ti{};
            ti.cbSize = sizeof(ti);
            ti.hwnd = hwnd_;
            ti.uId = (UINT_PTR)(i + 1);
            SendMessageW(tip_, TTM_DELTOOLW, 0, (LPARAM)&ti);
        }
    }
    toolsAdded_ = false;
    Parse(file);
    if (hwnd_) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        curW_ = rc.right; curH_ = rc.bottom;
        int pos = 0;
        for (auto& it : items_) {
            if (vertical_) {
                it.rc = { 0, pos, rc.right, pos + S(32) };
                pos += S(32);
            } else {
                int w = it.sep ? S(10) : S(29);
                it.rc = { pos, 0, pos + w, rc.bottom };
                pos += w;
            }
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    UpdateTools();
}

void ButtonBar::SetOrientation(bool vertical)
{
    vertical_ = vertical;
    if (curW_ > 0) Layout(0, 0, curW_, curH_);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void ButtonBar::Reload()
{
    if (!file_.empty()) Load(file_);
    else if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void ButtonBar::UpdateTools()
{
    if (!tip_ || !hwnd_) return;
    for (int i = 0; i < (int)items_.size(); ++i) {
        if (items_[i].sep) continue;
        TOOLINFOW ti{};
        ti.cbSize = sizeof(ti);
        ti.uFlags = TTF_SUBCLASS;
        ti.hwnd = hwnd_;
        ti.uId = (UINT_PTR)(i + 1);
        ti.rect = items_[i].rc;
        ti.lpszText = const_cast<wchar_t*>(items_[i].tip.c_str());
        if (!toolsAdded_)
            SendMessageW(tip_, TTM_ADDTOOLW, 0, (LPARAM)&ti);
        else
            SendMessageW(tip_, TTM_NEWTOOLRECTW, 0, (LPARAM)&ti);
    }
    toolsAdded_ = true;
}

void ButtonBar::Layout(int x, int y, int w, int h)
{
    if (!hwnd_) return;
    MoveWindow(hwnd_, x, y, w, h, TRUE);
    curW_ = w; curH_ = h;
    int pos = 0;
    for (auto& it : items_) {
        if (vertical_) {
            it.rc = { 0, pos, w, pos + S(32) };
            pos += S(32);
        } else {
            int bw = it.sep ? S(10) : S(29);
            it.rc = { pos, 0, pos + bw, h };
            pos += bw;
        }
    }
    UpdateTools();
}

int ButtonBar::HitTest(int x, int y) const
{
    for (int i = 0; i < (int)items_.size(); ++i) {
        const RECT& r = items_[i].rc;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom)
            return i;
    }
    return -1;
}

void ButtonBar::Paint(HWND hwnd)
{
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc{};
    GetClientRect(hwnd, &rc);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HBITMAP oldBmp = (HBITMAP)SelectObject(mem, bmp);

    FillRectClr(mem, rc, vertical_ ? tc::kFace : tc::kWhite);

    for (int i = 0; i < (int)items_.size(); ++i) {
        const Item& it = items_[i];
        RECT r = it.rc;
        if (it.sep) {
            if (!vertical_) {
                int x = (r.left + r.right) / 2;
                RECT l{ x, S(6), x + 1, rc.bottom - S(6) };
                FillRectClr(mem, l, tc::kBorder);
                l.left++; l.right++;
                FillRectClr(mem, l, tc::kWhite);
            }
            continue;
        }
        bool toggled = !activeCmd_.empty() && _wcsicmp(it.cmd.c_str(), activeCmd_.c_str()) == 0;
        if (toggled || i == pressed_) {
            FillRectClr(mem, r, tc::kHot);
            FrameRectClr(mem, r, tc::kHotBorder);
        } else if (i == hot_) {
            FillRectClr(mem, r, tc::kHot);
            FrameRectClr(mem, r, tc::kHotBorder);
        }
        if (it.icon) {
            int ix = r.left + (r.right - r.left - S(16)) / 2;
            int iy = r.top + (r.bottom - r.top - S(16)) / 2;
            DrawIconEx(mem, ix, iy, it.icon, S(16), S(16), 0, nullptr, DI_NORMAL);
        } else if (!it.label.empty()) {
            DrawTextClr(mem, it.label, r, g_fontUI, tc::kText,
                        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    }

    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    if (!vertical_) {
        RECT line{ 0, rc.bottom - 1, rc.right, rc.bottom };
        FillRectClr(dc, line, tc::kBorder);
    }
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

LRESULT CALLBACK ButtonBar::Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    ButtonBar* self = reinterpret_cast<ButtonBar*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<ButtonBar*>(cs->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
    }
    if (self) return self->Handle(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT ButtonBar::Handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        int hit = HitTest(x, y);
        if (hit != hot_) {
            hot_ = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (hot_ != -1) { hot_ = -1; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_LBUTTONDOWN: {
        int hit = HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (hit >= 0 && !items_[hit].sep) {
            pressed_ = hit;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        if (pressed_ >= 0) {
            int hit = HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            int prev = pressed_;
            pressed_ = -1;
            ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
            if (hit == prev && !items_[hit].cmd.empty() && notify_)
                notify_(items_[hit].cmd);
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (pressed_ >= 0) { pressed_ = -1; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
