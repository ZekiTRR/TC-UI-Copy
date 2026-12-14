#pragma once
#include "framework.h"

class IconLib {
public:
    bool Load();
    void SetDark(bool dark);
    bool Dark() const { return dark_; }
    bool Loaded() const { return mod_ != nullptr || !assetDir_.empty(); }
    HICON Get(int index, int size = 16);
    int Count() const { return mod_ ? (int)ids_.size() : assetCount_; }
private:
    bool LoadDark(bool dark);
    bool dark_ = false;
    HMODULE mod_ = nullptr;
    std::wstring assetDir_;
    int assetCount_ = 0;
    std::vector<int> ids_;
    std::map<std::pair<int,int>, HICON> cache_;
};

extern IconLib g_icons;

HICON LoadFileIcon(const std::wstring& path, int index = 0, int size = 16);
HICON LoadAppIcon(int size);
