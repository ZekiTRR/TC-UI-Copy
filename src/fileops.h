#pragma once
#include "framework.h"
#include "dialogs.h"

bool MaskMatches(const std::wstring& name, const std::wstring& mask);
std::wstring NormalizeDir(const std::wstring& p);
bool MakeDirs(const std::wstring& dir);
std::vector<std::wstring> CollectRecursive(const std::wstring& root, bool includeDirs);
void CalcOccupied(const std::vector<std::wstring>& sources, uint64_t& bytes, int& files, int& dirs);

bool CopyOrMoveFiles(HWND owner, const std::vector<std::wstring>& sources,
                     const std::wstring& destDir, bool move);
bool DeletePaths(HWND owner, const std::vector<std::wstring>& sources);
bool MakeFolderInteractive(HWND owner, const std::wstring& parent, std::wstring& created);
bool RenameToPath(HWND owner, const std::wstring& src, const std::wstring& dest);
bool ApplyAttributesInteractive(HWND owner, const std::vector<std::wstring>& sources);
bool CalcOccupiedDialog(HWND owner, const std::vector<std::wstring>& sources);

bool PackSelected(HWND owner, const std::vector<std::wstring>& sources, const std::wstring& sourceDir);
bool UnpackSelected(HWND owner, const std::vector<std::wstring>& archives, const std::wstring& defaultTarget);
bool SplitFileInteractive(HWND owner, const std::wstring& path);
bool CombineFilesInteractive(HWND owner, const std::wstring& firstPart);
bool EncodeFileInteractive(HWND owner, const std::wstring& path, bool decode);
bool CreateChecksumInteractive(HWND owner, const std::vector<std::wstring>& sources, const std::wstring& sourceDir);
bool VerifyChecksumInteractive(HWND owner, const std::wstring& checksumFile);

struct SearchHit {
    std::wstring full;
    std::wstring name;
    uint64_t size = 0;
    FILETIME ft{};
    bool dir = false;
};
std::vector<SearchHit> SearchRecursive(HWND owner, const std::wstring& root, const SearchOptions& opts);

std::vector<SyncRow> ComputeSync(const std::wstring& leftDir, const std::wstring& rightDir, const SyncOptions& opts);
bool ApplySync(HWND owner, const std::wstring& leftDir, const std::wstring& rightDir,
               const std::vector<SyncRow>& rows);
bool CompareContentDialog(HWND owner, const std::wstring& a, const std::wstring& b);

std::map<std::wstring, std::wstring> LoadComments(const std::wstring& dir);
void SaveComment(const std::wstring& dir, const std::wstring& name, const std::wstring& comment);
