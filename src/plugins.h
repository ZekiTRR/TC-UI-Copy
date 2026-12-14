#pragma once
#include "framework.h"
#include "dialogs.h"
#include "ftp.h"
#include "zip.h"

// ---- WCX SDK structures (wcxhead.h, Ghisler) ----
#define PK_OM_LIST     0
#define PK_OM_EXTRACT  1
#define PK_SKIP        0
#define PK_TEST        1
#define PK_EXTRACT     2
#define PK_PACK_MOVE_FILES 1
#define PK_PACK_SAVE_PATHS 2
#define PK_PACK_ENCRYPT    4
#define E_END_ARCHIVE 10

typedef int (__stdcall* tProcessDataProcA)(char* FileName, int Size);
typedef int (__stdcall* tProcessDataProcW)(WCHAR* FileName, int Size);
typedef int (__stdcall* tChangeVolProcA)(char* ArcName, int Mode);
typedef int (__stdcall* tChangeVolProcW)(WCHAR* ArcName, int Mode);

typedef struct {
    char ArcName[1024];
    char FileName[1024];
    int Flags;
    unsigned int PackSize;
    unsigned int PackSizeHigh;
    unsigned int UnpSize;
    unsigned int UnpSizeHigh;
    int HostOS;
    int FileCRC;
    int FileTime;
    int UnpVer;
    int Method;
    int FileAttr;
    char* CmtBuf;
    int CmtBufSize;
    int CmtSize;
    int CmtState;
    char Reserved[1024];
} tHeaderDataEx;

typedef struct {
    WCHAR ArcName[1024];
    WCHAR FileName[1024];
    int Flags;
    unsigned int PackSize;
    unsigned int PackSizeHigh;
    unsigned int UnpSize;
    unsigned int UnpSizeHigh;
    int HostOS;
    int FileCRC;
    int FileTime;
    int UnpVer;
    int Method;
    int FileAttr;
    char* CmtBuf;
    int CmtBufSize;
    int CmtSize;
    int CmtState;
    char Reserved[1024];
} tHeaderDataExW;

typedef struct {
    char* ArcName;
    int OpenMode;
    int OpenResult;
    char* CmtBuf;
    int CmtBufSize;
    int CmtSize;
    int CmtState;
} tOpenArchiveData;

typedef struct {
    WCHAR* ArcName;
    int OpenMode;
    int OpenResult;
    WCHAR* CmtBuf;
    int CmtBufSize;
    int CmtSize;
    int CmtState;
} tOpenArchiveDataW;

// ---- WDX field types ----
#define FT_NOMOREFIELDS 0
#define FT_NUMERIC_32 1
#define FT_NUMERIC_64 2
#define FT_NUMERIC_FLOATING 3
#define FT_DATE 4
#define FT_TIME 5
#define FT_BOOLEAN 6
#define FT_MULTIPLECHOICE 7
#define FT_STRING 8
#define FT_FULLTEXT 9
#define FT_DATETIME 10
#define FT_STRINGW 11
#define FT_FULLTEXTW 12
#define FT_COMPARECONTENT 100

// ---- WFX structures ----
typedef struct {
    DWORD SizeLow, SizeHigh;
    FILETIME LastWriteTime;
    int Attr;
} RemoteInfoStruct;

#define FS_FILE_OK 0
#define FS_FILE_EXISTS 1
#define FS_FILE_NOTFOUND 2
#define FS_FILE_READERROR 3
#define FS_FILE_WRITEERROR 4
#define FS_FILE_USERABORT 5
#define FS_FILE_NOTSUPPORTED 6
#define FS_FILE_EXISTSRESUMEALLOWED 7
#define FS_COPYFLAGS_OVERWRITE 1
#define FS_COPYFLAGS_RESUME 2
#define FS_COPYFLAGS_MOVE 4
#define FS_EXEC_OK 0
#define FS_EXEC_ERROR 1
#define FS_EXEC_YOURSELF -1

typedef int (__stdcall* tProgressProcA)(int PluginNr, char* SourceName, char* TargetName, int PercentDone);
typedef int (__stdcall* tProgressProcW)(int PluginNr, WCHAR* SourceName, WCHAR* TargetName, int PercentDone);
typedef void (__stdcall* tLogProcA)(int PluginNr, int MsgType, char* LogString);
typedef void (__stdcall* tLogProcW)(int PluginNr, int MsgType, WCHAR* LogString);
typedef BOOL (__stdcall* tRequestProcA)(int PluginNr, int RequestType, char* CustomTitle, char* CustomText, char* ReturnedText, int maxlen);
typedef BOOL (__stdcall* tRequestProcW)(int PluginNr, int RequestType, WCHAR* CustomTitle, WCHAR* CustomText, WCHAR* ReturnedText, int maxlen);
typedef int (__stdcall* tCryptProcA)(int PluginNr, int CryptoNr, int Mode, char* ConnectionName, char* Password, int maxlen);
typedef int (__stdcall* tCryptProcW)(int PluginNr, int CryptoNr, int Mode, WCHAR* ConnectionName, WCHAR* Password, int maxlen);

struct WcxPlugin {
    HMODULE mod = nullptr;
    std::wstring path;
    std::vector<std::wstring> exts;  // lowercase, no dot
    bool unicode = false;
    HANDLE(__stdcall* OpenArchiveW)(tOpenArchiveDataW*) = nullptr;
    int (__stdcall* ReadHeaderExW)(HANDLE, tHeaderDataExW*) = nullptr;
    int (__stdcall* ProcessFileW)(HANDLE, int, WCHAR*, WCHAR*) = nullptr;
    int (__stdcall* PackFilesW)(WCHAR*, WCHAR*, WCHAR*, WCHAR*, int) = nullptr;
    int (__stdcall* DeleteFilesW)(WCHAR*, WCHAR*) = nullptr;
    BOOL (__stdcall* CanYouHandleThisFileW)(WCHAR*) = nullptr;
    void (__stdcall* SetProcessDataProcW)(HANDLE, tProcessDataProcW) = nullptr;
    void (__stdcall* SetChangeVolProcW)(HANDLE, tChangeVolProcW) = nullptr;
    HANDLE(__stdcall* OpenArchiveA)(tOpenArchiveData*) = nullptr;
    int (__stdcall* ReadHeaderExA)(HANDLE, tHeaderDataEx*) = nullptr;
    int (__stdcall* ProcessFileA)(HANDLE, int, char*, char*) = nullptr;
    int (__stdcall* PackFilesA)(char*, char*, char*, char*, int) = nullptr;
    int (__stdcall* DeleteFilesA)(char*, char*) = nullptr;
    BOOL (__stdcall* CanYouHandleThisFileA)(char*) = nullptr;
    void (__stdcall* SetProcessDataProcA)(HANDLE, tProcessDataProcA) = nullptr;
    void (__stdcall* SetChangeVolProcA)(HANDLE, tChangeVolProcA) = nullptr;
    int (__stdcall* CloseArchive)(HANDLE) = nullptr;
    int (__stdcall* GetPackerCaps)() = nullptr;
    void (__stdcall* ConfigurePacker)(HWND) = nullptr;
};

struct WlxPlugin {
    HMODULE mod = nullptr;
    std::wstring path;
    HWND(__stdcall* ListLoadA)(HWND, char*, int) = nullptr;
    HWND(__stdcall* ListLoadW)(HWND, WCHAR*, int) = nullptr;
    void (__stdcall* ListCloseWindow)(HWND) = nullptr;
    void (__stdcall* ListGetDetectStringA)(char*, int) = nullptr;
    void (__stdcall* ListGetDetectStringW)(WCHAR*, int) = nullptr;
    std::wstring detect;
};

struct WdxField {
    std::wstring name;
    std::wstring units;
    int type = 0;
};
struct WdxPlugin {
    HMODULE mod = nullptr;
    std::wstring path;
    std::vector<WdxField> fields;
    int (__stdcall* ContentGetValueA)(char*, int, int, void*, int, int) = nullptr;
    int (__stdcall* ContentGetValueW)(WCHAR*, int, int, void*, int, int) = nullptr;
};

struct WfxPlugin {
    HMODULE mod = nullptr;
    std::wstring path;
    int nr = 0;
    std::wstring defRoot;
    HANDLE(__stdcall* FsFindFirstW)(WCHAR*, WIN32_FIND_DATAW*) = nullptr;
    BOOL (__stdcall* FsFindNextW)(HANDLE, WIN32_FIND_DATAW*) = nullptr;
    int (__stdcall* FsFindClose)(HANDLE) = nullptr;
    int (__stdcall* FsGetFileW)(WCHAR*, WCHAR*, int, RemoteInfoStruct*) = nullptr;
    int (__stdcall* FsPutFileW)(WCHAR*, WCHAR*, int) = nullptr;
    BOOL (__stdcall* FsDeleteFileW)(WCHAR*) = nullptr;
    BOOL (__stdcall* FsRemoveDirW)(WCHAR*) = nullptr;
    BOOL (__stdcall* FsMkDirW)(WCHAR*) = nullptr;
    int (__stdcall* FsRenMovFileW)(WCHAR*, WCHAR*, BOOL, BOOL, RemoteInfoStruct*) = nullptr;
    int (__stdcall* FsExecuteFileW)(HWND, WCHAR*, WCHAR*) = nullptr;
    void (__stdcall* FsGetDefRootNameW)(WCHAR*, int) = nullptr;
    void (__stdcall* FsGetDefRootNameA)(char*, int) = nullptr;
    HANDLE(__stdcall* FsFindFirstA)(char*, WIN32_FIND_DATAA*) = nullptr;
    BOOL (__stdcall* FsFindNextA)(HANDLE, WIN32_FIND_DATAA*) = nullptr;
    int (__stdcall* FsGetFileA)(char*, char*, int, RemoteInfoStruct*) = nullptr;
    int (__stdcall* FsPutFileA)(char*, char*, int) = nullptr;
    BOOL (__stdcall* FsDeleteFileA)(char*) = nullptr;
    BOOL (__stdcall* FsRemoveDirA)(char*) = nullptr;
    BOOL (__stdcall* FsMkDirA)(char*) = nullptr;
    int (__stdcall* FsRenMovFileA)(char*, char*, BOOL, BOOL, RemoteInfoStruct*) = nullptr;
    int (__stdcall* FsExecuteFileA)(HWND, char*, char*) = nullptr;
};

class WfxSession {
public:
    WfxPlugin* plugin = nullptr;
    bool List(const std::wstring& remoteDir, std::vector<RemoteEntry>& out);
    bool Download(const RemoteEntry& entry, const std::wstring& remoteFull, const std::wstring& localFile);
    bool Upload(const std::wstring& localFile, const std::wstring& remoteFull);
    bool Delete(const std::wstring& remoteFull, bool dir);
    bool MkDir(const std::wstring& remoteFull);
    bool Rename(const std::wstring& oldFull, const std::wstring& newFull, bool move, const RemoteEntry* info = nullptr);
    int Execute(const std::wstring& remoteFull, const std::wstring& verb);
};

class Plugins {
public:
    void LoadAll(HWND mainHwnd);
    const std::vector<WcxPlugin>& Wcx() const { return wcx_; }
    const std::vector<WlxPlugin>& Wlx() const { return wlx_; }
    const std::vector<WdxPlugin>& Wdx() const { return wdx_; }
    const std::vector<WfxPlugin>& Wfx() const { return wfx_; }

    WcxPlugin* FindWcx(const std::wstring& archivePath);
    bool WcxList(WcxPlugin* p, const std::wstring& archive, std::vector<ZipEntry>& out);
    bool WcxExtract(WcxPlugin* p, const std::wstring& archive, const std::wstring& destDir,
                    const std::vector<std::wstring>& wantedLower, OperationProgress* prog);
    bool WcxTest(WcxPlugin* p, const std::wstring& archive, std::wstring& report);
    bool WcxPack(WcxPlugin* p, const std::wstring& archive, const std::wstring& srcDir,
                 const std::vector<std::wstring>& names, bool savePaths, bool moveFiles, OperationProgress* prog);
    bool WcxDelete(WcxPlugin* p, const std::wstring& archive, const std::vector<std::wstring>& names);

    HWND ShowLister(HWND owner, const std::wstring& filePath);  // nullptr if no plugin handles
    bool WlxDetect(const WlxPlugin& p, const std::wstring& filePath, bool force);

    bool WdxGetValueText(WdxPlugin* p, const std::wstring& file, int fieldIndex, int unitIndex, std::wstring& out);

private:
    std::vector<WcxPlugin> wcx_;
    std::vector<WlxPlugin> wlx_;
    std::vector<WdxPlugin> wdx_;
    std::vector<WfxPlugin> wfx_;
    HWND mainHwnd_ = nullptr;
};

extern Plugins g_plugins;
