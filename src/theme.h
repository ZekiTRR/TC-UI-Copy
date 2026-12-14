#pragma once
#include "framework.h"

namespace tc {
// Palette sampled from Total Commander 11.58.1 (light theme, 96 dpi).
// Variables (not constexpr) so the dark theme can swap them at runtime.
inline COLORREF kWhite        = RGB(255, 255, 255);
inline COLORREF kFace         = RGB(240, 240, 240);
inline COLORREF kFaceLight    = RGB(245, 245, 245);
inline COLORREF kBorder       = RGB(160, 160, 160);
inline COLORREF kBorderLight  = RGB(229, 229, 229);
inline COLORREF kBorderMid    = RGB(200, 200, 200);
inline COLORREF kText         = RGB(0, 0, 0);
inline COLORREF kTextDisabled = RGB(128, 128, 128);
inline COLORREF kTabActive    = RGB(191, 205, 219);
inline COLORREF kTabInactive  = RGB(153, 180, 209);
inline COLORREF kHeaderSort   = RGB(188, 220, 244);
inline COLORREF kSelection    = RGB(0, 102, 182);
inline COLORREF kSelectionTxt = RGB(255, 255, 255);
inline COLORREF kHot          = RGB(204, 232, 255);
inline COLORREF kHotBorder    = RGB(153, 200, 232);
inline COLORREF kAccent       = RGB(0, 120, 212);
inline COLORREF kInactiveSel  = RGB(204, 204, 204);
inline COLORREF kMarkedBg     = RGB(204, 232, 255);
inline bool kDark = false;

// Layout constants (96 dpi design grid).
inline constexpr int kToolbarH   = 32;
inline constexpr int kPanelHdrH  = 26;
inline constexpr int kTabH       = 19;
inline constexpr int kColHdrH    = 21;
inline constexpr int kRowH       = 19;
inline constexpr int kStatusH    = 20;
inline constexpr int kCmdH       = 27;
inline constexpr int kKeybarH    = 26;
inline constexpr int kSplitW     = 3;
inline constexpr int kVBarW      = 32;

inline void ApplyTheme(bool dark)
{
    kDark = dark;
    if (dark) {
        kWhite        = RGB(37, 37, 38);
        kFace         = RGB(43, 43, 43);
        kFaceLight    = RGB(50, 50, 50);
        kBorder       = RGB(95, 95, 95);
        kBorderLight  = RGB(70, 70, 70);
        kBorderMid    = RGB(80, 80, 80);
        kText         = RGB(235, 235, 235);
        kTextDisabled = RGB(140, 140, 140);
        kTabActive    = RGB(70, 95, 125);
        kTabInactive  = RGB(55, 70, 90);
        kHeaderSort   = RGB(45, 85, 120);
        kSelection    = RGB(0, 120, 212);
        kSelectionTxt = RGB(255, 255, 255);
        kHot          = RGB(60, 90, 130);
        kHotBorder    = RGB(90, 140, 190);
        kAccent       = RGB(0, 150, 255);
        kInactiveSel  = RGB(70, 70, 70);
        kMarkedBg     = RGB(60, 90, 130);
    } else {
        kWhite        = RGB(255, 255, 255);
        kFace         = RGB(240, 240, 240);
        kFaceLight    = RGB(245, 245, 245);
        kBorder       = RGB(160, 160, 160);
        kBorderLight  = RGB(229, 229, 229);
        kBorderMid    = RGB(200, 200, 200);
        kText         = RGB(0, 0, 0);
        kTextDisabled = RGB(128, 128, 128);
        kTabActive    = RGB(191, 205, 219);
        kTabInactive  = RGB(153, 180, 209);
        kHeaderSort   = RGB(188, 220, 244);
        kSelection    = RGB(0, 102, 182);
        kSelectionTxt = RGB(255, 255, 255);
        kHot          = RGB(204, 232, 255);
        kHotBorder    = RGB(153, 200, 232);
        kAccent       = RGB(0, 120, 212);
        kInactiveSel  = RGB(204, 204, 204);
        kMarkedBg     = RGB(204, 232, 255);
    }
}
}
