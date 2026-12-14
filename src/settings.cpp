#include "settings.h"
#include "util.h"

Settings g_settings;

std::wstring SettingsPath()
{
    return JoinPath(ExeDir(), L"tcclone.ini");
}

static std::wstring ReadStr(const wchar_t* sec, const wchar_t* key, const wchar_t* def)
{
    wchar_t buf[4096]{};
    GetPrivateProfileStringW(sec, key, def, buf, (DWORD)std::size(buf), SettingsPath().c_str());
    return buf;
}
static int ReadInt(const wchar_t* sec, const wchar_t* key, int def)
{
    return GetPrivateProfileIntW(sec, key, def, SettingsPath().c_str());
}
static void WriteStr(const wchar_t* sec, const wchar_t* key, const std::wstring& v)
{
    WritePrivateProfileStringW(sec, key, v.c_str(), SettingsPath().c_str());
}
static void WriteInt(const wchar_t* sec, const wchar_t* key, int v)
{
    wchar_t buf[32];
    swprintf_s(buf, L"%d", v);
    WritePrivateProfileStringW(sec, key, buf, SettingsPath().c_str());
}

std::wstring SettingString(const wchar_t* section, const wchar_t* key, const wchar_t* def)
{
    return ReadStr(section, key, def);
}
int SettingInt(const wchar_t* section, const wchar_t* key, int def)
{
    return ReadInt(section, key, def);
}
void WriteSettingString(const wchar_t* section, const wchar_t* key, const std::wstring& val)
{
    WriteStr(section, key, val);
}
void WriteSettingInt(const wchar_t* section, const wchar_t* key, int val)
{
    WriteInt(section, key, val);
}

static std::vector<std::wstring> ReadList(const wchar_t* sec, const wchar_t* prefix)
{
    std::vector<std::wstring> out;
    int n = ReadInt(sec, (std::wstring(prefix) + L"count").c_str(), 0);
    for (int i = 0; i < n && i < 200; ++i) {
        wchar_t key[64];
        swprintf_s(key, L"%s%d", prefix, i);
        out.push_back(ReadStr(sec, key, L""));
    }
    return out;
}
static void WriteList(const wchar_t* sec, const wchar_t* prefix, const std::vector<std::wstring>& v)
{
    WriteInt(sec, (std::wstring(prefix) + L"count").c_str(), (int)v.size());
    for (size_t i = 0; i < v.size(); ++i) {
        wchar_t key[64];
        swprintf_s(key, L"%s%d", prefix, i);
        WriteStr(sec, key, v[i]);
    }
}

void LoadSettings()
{
    Settings s;
    s.darkMode = ReadInt(L"Display", L"DarkMode", 0) != 0;
    s.fontHeight = ReadInt(L"Display", L"FontHeight", 12);
    if (s.fontHeight < 8 || s.fontHeight > 20) s.fontHeight = 12;
    s.showHidden = ReadInt(L"Display", L"ShowHidden", 0) != 0;
    s.confirmDelete = ReadInt(L"Operation", L"ConfirmDelete", 1) != 0;
    s.confirmOverwrite = ReadInt(L"Operation", L"ConfirmOverwrite", 1) != 0;
    s.verticalPanels = ReadInt(L"Layout", L"VerticalPanels", 0) != 0;
    s.leftW = ReadInt(L"Layout", L"LeftWidth", 528);
    if (ReadInt(L"Layout", L"HasWindowRect", 0)) {
        s.hasWindowRect = true;
        s.windowRect.left = ReadInt(L"Layout", L"WinLeft", 100);
        s.windowRect.top = ReadInt(L"Layout", L"WinTop", 100);
        s.windowRect.right = ReadInt(L"Layout", L"WinRight", 1200);
        s.windowRect.bottom = ReadInt(L"Layout", L"WinBottom", 900);
    }
    s.leftPath = ReadStr(L"Panels", L"LeftPath", L"C:\\");
    s.rightPath = ReadStr(L"Panels", L"RightPath", L"D:\\");
    s.leftFilter = ReadStr(L"Panels", L"LeftFilter", L"*.*");
    s.rightFilter = ReadStr(L"Panels", L"RightFilter", L"*.*");
    s.leftView = ReadInt(L"Panels", L"LeftView", 1);
    s.rightView = ReadInt(L"Panels", L"RightView", 1);
    s.leftSort = ReadInt(L"Panels", L"LeftSort", 0);
    s.rightSort = ReadInt(L"Panels", L"RightSort", 0);
    s.leftAsc = ReadInt(L"Panels", L"LeftAsc", 1) != 0;
    s.rightAsc = ReadInt(L"Panels", L"RightAsc", 1) != 0;

    s.leftTabs = ReadList(L"LeftTabs", L"tab");
    s.rightTabs = ReadList(L"RightTabs", L"tab");
    s.leftTab = ReadInt(L"LeftTabs", L"active", 0);
    s.rightTab = ReadInt(L"RightTabs", L"active", 0);
    if (s.leftTabs.empty()) s.leftTabs = { s.leftPath };
    if (s.rightTabs.empty()) s.rightTabs = { s.rightPath };

    s.hotlist = ReadList(L"Hotlist", L"dir");

    // internal associations: key is extension without dot, e.g. txt=notepad.exe
    wchar_t buf[8192]{};
    GetPrivateProfileStringW(L"InternalAssoc", nullptr, L"", buf, (DWORD)std::size(buf), SettingsPath().c_str());
    for (wchar_t* p = buf; *p; p += wcslen(p) + 1) {
        wchar_t val[1024]{};
        GetPrivateProfileStringW(L"InternalAssoc", p, L"", val, (DWORD)std::size(val), SettingsPath().c_str());
        if (val[0]) s.internalAssoc[Lower(p)] = val;
    }

    s.ftpHost = ReadStr(L"Ftp", L"Host", L"");
    s.ftpUser = ReadStr(L"Ftp", L"User", L"");
    s.ftpPort = ReadInt(L"Ftp", L"Port", 21);
    s.ftpPassive = ReadInt(L"Ftp", L"Passive", 1) != 0;
    s.ftpAnonymous = ReadInt(L"Ftp", L"Anonymous", 0) != 0;
    s.ftpSsl = ReadInt(L"Ftp", L"Ssl", 0) != 0;

    s.buttonBarFile = ReadStr(L"Bars", L"ButtonBar", L"");
    s.buttonBar2File = ReadStr(L"Bars", L"ButtonBar2", L"");
    s.startMenuFile = ReadStr(L"Menus", L"StartMenu", L"");
    s.mainMenuFile = ReadStr(L"Menus", L"MainMenu", L"");

    int pn = ReadInt(L"Plugins", L"count", 0);
    for (int i = 0; i < pn && i < 100; ++i) {
        wchar_t key[64];
        swprintf_s(key, L"plugin%d", i);
        std::wstring line = ReadStr(L"Plugins", key, L"");
        if (line.empty()) continue;
        PluginReg pr;
        size_t a = line.find(L'|');
        size_t b = (a == std::wstring::npos) ? a : line.find(L'|', a + 1);
        if (a == std::wstring::npos) continue;
        pr.kind = line.substr(0, a);
        if (b == std::wstring::npos) {
            pr.path = line.substr(a + 1);
        } else {
            pr.path = line.substr(a + 1, b - a - 1);
            pr.exts = line.substr(b + 1);
        }
        s.plugins.push_back(pr);
    }

    g_settings = s;
}

void SaveSettings()
{
    const Settings& s = g_settings;
    WriteInt(L"Display", L"DarkMode", s.darkMode ? 1 : 0);
    WriteInt(L"Display", L"FontHeight", s.fontHeight);
    WriteInt(L"Display", L"ShowHidden", s.showHidden ? 1 : 0);
    WriteInt(L"Operation", L"ConfirmDelete", s.confirmDelete ? 1 : 0);
    WriteInt(L"Operation", L"ConfirmOverwrite", s.confirmOverwrite ? 1 : 0);
    WriteInt(L"Layout", L"VerticalPanels", s.verticalPanels ? 1 : 0);
    WriteInt(L"Layout", L"LeftWidth", s.leftW);
    WriteInt(L"Layout", L"HasWindowRect", s.hasWindowRect ? 1 : 0);
    if (s.hasWindowRect) {
        WriteInt(L"Layout", L"WinLeft", s.windowRect.left);
        WriteInt(L"Layout", L"WinTop", s.windowRect.top);
        WriteInt(L"Layout", L"WinRight", s.windowRect.right);
        WriteInt(L"Layout", L"WinBottom", s.windowRect.bottom);
    }
    WriteStr(L"Panels", L"LeftPath", s.leftPath);
    WriteStr(L"Panels", L"RightPath", s.rightPath);
    WriteStr(L"Panels", L"LeftFilter", s.leftFilter);
    WriteStr(L"Panels", L"RightFilter", s.rightFilter);
    WriteInt(L"Panels", L"LeftView", s.leftView);
    WriteInt(L"Panels", L"RightView", s.rightView);
    WriteInt(L"Panels", L"LeftSort", s.leftSort);
    WriteInt(L"Panels", L"RightSort", s.rightSort);
    WriteInt(L"Panels", L"LeftAsc", s.leftAsc ? 1 : 0);
    WriteInt(L"Panels", L"RightAsc", s.rightAsc ? 1 : 0);

    WriteList(L"LeftTabs", L"tab", s.leftTabs);
    WriteList(L"RightTabs", L"tab", s.rightTabs);
    WriteInt(L"LeftTabs", L"active", s.leftTab);
    WriteInt(L"RightTabs", L"active", s.rightTab);
    WriteList(L"Hotlist", L"dir", s.hotlist);

    for (const auto& [ext, prog] : s.internalAssoc)
        WriteStr(L"InternalAssoc", ext.c_str(), prog);

    WriteStr(L"Ftp", L"Host", s.ftpHost);
    WriteStr(L"Ftp", L"User", s.ftpUser);
    WriteInt(L"Ftp", L"Port", s.ftpPort);
    WriteInt(L"Ftp", L"Passive", s.ftpPassive ? 1 : 0);
    WriteInt(L"Ftp", L"Anonymous", s.ftpAnonymous ? 1 : 0);
    WriteInt(L"Ftp", L"Ssl", s.ftpSsl ? 1 : 0);

    WriteStr(L"Bars", L"ButtonBar", s.buttonBarFile);
    WriteStr(L"Bars", L"ButtonBar2", s.buttonBar2File);
    WriteStr(L"Menus", L"StartMenu", s.startMenuFile);
    WriteStr(L"Menus", L"MainMenu", s.mainMenuFile);

    WriteInt(L"Plugins", L"count", (int)s.plugins.size());
    for (size_t i = 0; i < s.plugins.size(); ++i) {
        wchar_t key[64];
        swprintf_s(key, L"plugin%d", i);
        std::wstring line = s.plugins[i].kind + L"|" + s.plugins[i].path + L"|" + s.plugins[i].exts;
        WriteStr(L"Plugins", key, line);
    }
}
