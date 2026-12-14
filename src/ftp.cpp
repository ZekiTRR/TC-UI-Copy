#include "ftp.h"
#include <wininet.h>

static std::wstring WinInetError(const wchar_t* what)
{
    DWORD e = GetLastError();
    wchar_t buf[128];
    swprintf_s(buf, L"%s failed (WinINet error %lu)", what, (unsigned long)e);
    return buf;
}

static std::wstring ToSlash(std::wstring s)
{
    for (auto& c : s) if (c == L'\\') c = L'/';
    return s;
}
static std::wstring EnsureSlash(const std::wstring& s)
{
    if (s.empty()) return L"/";
    wchar_t last = s.back();
    return (last == L'/') ? s : s + L"/";
}

bool FtpSession::Connect(const std::wstring& host, int port, const std::wstring& user,
                         const std::wstring& password, bool passive, bool ssl, std::wstring& error)
{
    Disconnect();
    host_ = host;
    inet_ = InternetOpenW(L"TCClone FTP", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (!inet_) { error = WinInetError(L"InternetOpen"); return false; }
    DWORD flags = INTERNET_FLAG_NO_CACHE_WRITE;
    if (passive) flags |= INTERNET_FLAG_PASSIVE;
    if (ssl) flags |= INTERNET_FLAG_SECURE;
    DWORD accessFlag = INTERNET_SERVICE_FTP;
    conn_ = InternetConnectW((HINTERNET)inet_, host.c_str(), (INTERNET_PORT)port,
                             user.c_str(), password.c_str(), accessFlag, flags, 0);
    if (!conn_) {
        error = WinInetError(L"FTP connect");
        InternetCloseHandle((HINTERNET)inet_);
        inet_ = nullptr;
        return false;
    }
    return true;
}

void FtpSession::Disconnect()
{
    if (conn_) { InternetCloseHandle((HINTERNET)conn_); conn_ = nullptr; }
    if (inet_) { InternetCloseHandle((HINTERNET)inet_); inet_ = nullptr; }
}

FtpSession::~FtpSession() { Disconnect(); }

bool FtpSession::List(const std::wstring& remoteDir, std::vector<RemoteEntry>& out, std::wstring& error)
{
    out.clear();
    if (!conn_) { error = L"Not connected"; return false; }
    std::wstring dir = ToSlash(remoteDir);
    if (dir.empty()) dir = L"/";
    std::wstring pattern = EnsureSlash(dir) + L"*";
    WIN32_FIND_DATAW fd{};
    HINTERNET h = FtpFindFirstFileW((HINTERNET)conn_, pattern.c_str(), &fd, 0, 0);
    if (!h) {
        DWORD e = GetLastError();
        if (e == ERROR_NO_MORE_FILES) return true;  // empty dir
        error = WinInetError(L"FTP list");
        return false;
    }
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        RemoteEntry re;
        re.name = fd.cFileName;
        re.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        re.ft = fd.ftLastWriteTime;
        re.attrs = fd.dwFileAttributes;
        re.dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        out.push_back(re);
    } while (InternetFindNextFileW(h, &fd));
    InternetCloseHandle(h);
    return true;
}

bool FtpSession::Download(const std::wstring& remoteFile, const std::wstring& localFile, std::wstring& error)
{
    if (!conn_) { error = L"Not connected"; return false; }
    if (FtpGetFileW((HINTERNET)conn_, ToSlash(remoteFile).c_str(), localFile.c_str(), FALSE,
                    FILE_ATTRIBUTE_NORMAL, FTP_TRANSFER_TYPE_BINARY | INTERNET_FLAG_RELOAD, 0))
        return true;
    error = WinInetError(L"FTP download");
    return false;
}

bool FtpSession::Upload(const std::wstring& localFile, const std::wstring& remoteFile, std::wstring& error)
{
    if (!conn_) { error = L"Not connected"; return false; }
    if (FtpPutFileW((HINTERNET)conn_, localFile.c_str(), ToSlash(remoteFile).c_str(),
                    FTP_TRANSFER_TYPE_BINARY, 0))
        return true;
    error = WinInetError(L"FTP upload");
    return false;
}

bool FtpSession::MkDir(const std::wstring& remoteDir, std::wstring& error)
{
    if (!conn_) { error = L"Not connected"; return false; }
    if (FtpCreateDirectoryW((HINTERNET)conn_, ToSlash(remoteDir).c_str())) return true;
    error = WinInetError(L"FTP mkdir");
    return false;
}

bool FtpSession::DeleteFile(const std::wstring& remoteFile, std::wstring& error)
{
    if (!conn_) { error = L"Not connected"; return false; }
    if (FtpDeleteFileW((HINTERNET)conn_, ToSlash(remoteFile).c_str())) return true;
    error = WinInetError(L"FTP delete");
    return false;
}

bool FtpSession::RemoveDir(const std::wstring& remoteDir, std::wstring& error)
{
    if (!conn_) { error = L"Not connected"; return false; }
    if (FtpRemoveDirectoryW((HINTERNET)conn_, ToSlash(remoteDir).c_str())) return true;
    error = WinInetError(L"FTP rmdir");
    return false;
}

bool FtpSession::Rename(const std::wstring& oldName, const std::wstring& newName, std::wstring& error)
{
    if (!conn_) { error = L"Not connected"; return false; }
    if (FtpRenameFileW((HINTERNET)conn_, ToSlash(oldName).c_str(), ToSlash(newName).c_str())) return true;
    error = WinInetError(L"FTP rename");
    return false;
}

bool FtpSession::SetCurrentDir(const std::wstring& remoteDir, std::wstring& error)
{
    if (!conn_) { error = L"Not connected"; return false; }
    if (FtpSetCurrentDirectoryW((HINTERNET)conn_, ToSlash(remoteDir).c_str())) return true;
    error = WinInetError(L"FTP cd");
    return false;
}

std::wstring FtpSession::CurrentDir(std::wstring& error)
{
    wchar_t buf[4096]{};
    DWORD len = (DWORD)std::size(buf);
    if (conn_ && FtpGetCurrentDirectoryW((HINTERNET)conn_, buf, &len))
        return buf;
    error = WinInetError(L"FTP pwd");
    return {};
}
