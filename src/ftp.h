#pragma once
#include "framework.h"

struct RemoteEntry {
    std::wstring name;
    uint64_t size = 0;
    FILETIME ft{};
    DWORD attrs = 0;
    bool dir = false;
};

class FtpSession {
public:
    bool Connect(const std::wstring& host, int port, const std::wstring& user,
                 const std::wstring& password, bool passive, bool ssl, std::wstring& error);
    void Disconnect();
    bool Connected() const { return conn_ != nullptr; }
    const std::wstring& Host() const { return host_; }
    bool List(const std::wstring& remoteDir, std::vector<RemoteEntry>& out, std::wstring& error);
    bool Download(const std::wstring& remoteFile, const std::wstring& localFile, std::wstring& error);
    bool Upload(const std::wstring& localFile, const std::wstring& remoteFile, std::wstring& error);
    bool MkDir(const std::wstring& remoteDir, std::wstring& error);
    bool DeleteFile(const std::wstring& remoteFile, std::wstring& error);
    bool RemoveDir(const std::wstring& remoteDir, std::wstring& error);
    bool Rename(const std::wstring& oldName, const std::wstring& newName, std::wstring& error);
    bool SetCurrentDir(const std::wstring& remoteDir, std::wstring& error);
    std::wstring CurrentDir(std::wstring& error);
    ~FtpSession();
private:
    void* inet_ = nullptr;
    void* conn_ = nullptr;
    std::wstring host_;
};
