#pragma once
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <algorithm>
#include <functional>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <iterator>
#include <fstream>
#include <sstream>

extern HINSTANCE g_hInst;
extern int g_dpi;
extern HFONT g_fontUI;
extern HFONT g_fontUIBold;
extern HBRUSH g_brFace;
extern HBRUSH g_brWhite;

inline int S(int v) { return MulDiv(v, g_dpi, 96); }

std::wstring ExeDir();
std::wstring FindTcFile(const wchar_t* name);
std::wstring FormatThousands(uint64_t v);
std::wstring Lower(std::wstring s);
std::wstring JoinPath(const std::wstring& dir, const std::wstring& name);
void InitFonts();
void FillRectClr(HDC dc, const RECT& rc, COLORREF clr);
void FrameRectClr(HDC dc, const RECT& rc, COLORREF clr);
void DrawTextClr(HDC dc, const std::wstring& s, RECT rc, HFONT font, COLORREF clr, UINT fmt);
SIZE MeasureText(HDC dc, const std::wstring& s, HFONT font);
