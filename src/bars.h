#pragma once
#include "framework.h"

class ButtonBar {
public:
    bool Create(HWND parent, bool vertical);
    void Load(const std::wstring& file);
    void Layout(int x, int y, int w, int h);
    void SetActiveCommand(const std::wstring& cmd);
    void SetOrientation(bool vertical);
    void Reload();
    const std::wstring& File() const { return file_; }
    void Refresh() { if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE); }
    HWND Hwnd() const { return hwnd_; }
    void SetNotify(std::function<void(const std::wstring&)> cb) { notify_ = std::move(cb); }
private:
    struct Item {
        bool sep = false;
        std::wstring cmd;
        std::wstring label;
        std::wstring tip;
        HICON icon = nullptr;
        RECT rc{};
    };
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT Handle(HWND, UINT, WPARAM, LPARAM);
    void Paint(HWND);
    void UpdateTools();
    int HitTest(int x, int y) const;
    void Parse(const std::wstring& file);

    HWND hwnd_ = nullptr;
    HWND tip_ = nullptr;
    bool toolsAdded_ = false;
    bool vertical_ = false;
    std::wstring file_;
    int curW_ = 0, curH_ = 0;
    int hot_ = -1;
    int pressed_ = -1;
    std::wstring activeCmd_;
    std::vector<Item> items_;
    std::function<void(const std::wstring&)> notify_;
};
