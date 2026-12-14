#pragma once
#include "framework.h"

struct PluginReg {
    std::wstring kind;   // WCX, WFX, WLX, WDX
    std::wstring path;
    std::wstring exts;   // semicolon-separated extensions (may be empty)
    bool detect = true;
};

struct Settings {
    bool darkMode = false;
    int fontHeight = 12;  // points-ish design value at 96 dpi (lfHeight = -S(fontHeight))
    bool showHidden = false;
    bool confirmDelete = true;
    bool confirmOverwrite = true;
    bool playSoundsViaBeep = false;
    bool verticalPanels = false;
    int leftW = 528;
    bool hasWindowRect = false;
    RECT windowRect{};

    std::wstring leftPath = L"C:\\";
    std::wstring rightPath = L"D:\\";
    std::wstring leftFilter = L"*.*";
    std::wstring rightFilter = L"*.*";
    int leftView = 1, rightView = 1;
    int leftSort = 0, rightSort = 0;
    bool leftAsc = true, rightAsc = true;

    std::vector<std::wstring> leftTabs, rightTabs;
    int leftTab = 0, rightTab = 0;

    std::vector<std::wstring> hotlist;
    std::map<std::wstring, std::wstring> internalAssoc;  // ".txt" -> program

    std::wstring ftpHost;
    std::wstring ftpUser;
    int ftpPort = 21;
    bool ftpPassive = true;
    bool ftpAnonymous = false;
    bool ftpSsl = false;

    std::wstring buttonBarFile;
    std::wstring buttonBar2File;
    std::wstring startMenuFile;
    std::wstring mainMenuFile;

    std::vector<PluginReg> plugins;
};

extern Settings g_settings;

std::wstring SettingsPath();
void LoadSettings();
void SaveSettings();
std::wstring SettingString(const wchar_t* section, const wchar_t* key, const wchar_t* def);
int SettingInt(const wchar_t* section, const wchar_t* key, int def);
void WriteSettingString(const wchar_t* section, const wchar_t* key, const std::wstring& val);
void WriteSettingInt(const wchar_t* section, const wchar_t* key, int val);
