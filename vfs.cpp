#include "vfs.hpp"
#include "wchar_util.h"
#include "str_util.h"
#include "fileop.h"
#include "shlwapi.h"
#include "time_util.h"
#include "memfile.h"

class InMemReadStream : public ReadStream {
public:
    InMemReadStream(LPVOID data, size_t len) : data(data), len(len), pos(0) {}

    virtual size_t read(uint8_t* buf, size_t size) override {
        if (pos >= len) return 0;

        size_t remaining = len - pos;
        size_t to_read = remaining < size ? remaining : size;

        memcpy(buf, (const char*)data + pos, to_read);
        pos += to_read;

        return to_read;
    }

    virtual bool seek(int64_t offset, int whence) override {
        int64_t new_pos;
        switch (whence) {
        case SEEK_SET:
            new_pos = offset;
            break;
        case SEEK_CUR:
            new_pos = pos + offset;
            break;
        case SEEK_END:
            new_pos = len + offset;
            break;
        default:
            return false;
        }

        if (new_pos < 0 || new_pos >(int64_t)len) {
            return false;
        }

        pos = (size_t)new_pos;
        return true;
    }

    virtual int64_t tell() override {
        return (int64_t)pos;
    }

    virtual bool seekable() override {
        return true;
    }

    virtual bool eof() override {
        return pos >= len;
    }

    virtual bool error() override {
        return false;
    }

    virtual bool close() override {
        return true;
    }

private:
    LPVOID data;
    size_t len;
    size_t pos = 0;
};

VFS::VFS() {
    WCHAR exePath[MAX_PATH];
    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    std::wstring path = exePath;
    std::string pathStr;
    if (!wchar_util::wstr_to_str(pathStr, path, CP_UTF8)) {
        char buf[MAX_PATH];
        GetModuleFileNameA(NULL, buf, MAX_PATH);
        pathStr = buf;
    }
    base_path = fileop::dirname(pathStr);
    base_path = str_util::str_replace(base_path, "/", "\\");
}

VFS::~VFS() {
    for (auto file : handles) {
        Xp3File* f = (Xp3File*)file.first;
        f->close();
        delete f;
    }
    for (auto archive: archives) {
        delete archive;
    }
}

bool VFS::AddArchive(std::string path, bool inMem) {
    auto archive = new Xp3Archive(path.c_str());
    if (!archive->ReadIndex()) {
        delete archive;
        return false;
    }
    archives.push_front(archive);
    for (auto entry: archive->files) {
        auto name = str_util::str_replace(entry.filename, "/", "\\");
        files[name] = entry;
    }
    if (inMem) {
        inMemArchives.insert(archive);
    }
    return true;
}

bool VFS::AddArchiveFromResource(HMODULE hModule, int resourceID, bool inMem) {
    HRSRC hResInfo = FindResource(hModule, MAKEINTRESOURCE(resourceID), RT_RCDATA);
    if (!hResInfo) return false;
    HGLOBAL hResData = LoadResource(hModule, hResInfo);
    if (!hResData) return false;
    LPVOID lpResData = LockResource(hResData);
    if (!lpResData) return false;
    DWORD dwSize = SizeofResource(hModule, hResInfo);
    if (!dwSize) return false;
    auto re = new InMemReadStream(lpResData, dwSize);
    auto archive = new Xp3Archive(re);
    if (!archive->ReadIndex()) {
        delete archive;
        return false;
    }
    archives.push_front(archive);
    auto len = archive->files.size();
    for (size_t i = 0; i < len; i++) {
        auto entry = archive->files[i];
        auto name = str_util::str_replace(entry.filename, "/", "\\");
        files[name] = entry;
    }
    if (inMem) {
        inMemArchives.insert(archive);
    }
    return true;
}

void VFS::AddArchiveWithErrorMsg(std::string path, bool inMem) {
    if (!AddArchive(path, inMem)) {
        std::wstring wpath;
        if (!wchar_util::str_to_wstr(wpath, path, CP_UTF8)) {
            MessageBoxW(NULL, L"无法打开资源文件。请检查资源文件是否完整", L"错误", MB_ICONERROR);
            ExitProcess(1);
            return;
        }
        std::wstring wmsg = L"无法打开 " + wpath + L"。请检查文件是否存在";
        MessageBoxW(NULL, wmsg.c_str(), L"错误", MB_ICONERROR);
        ExitProcess(1);
        return;
    }
}

void VFS::AddArchiveFromResourceWithErrorMsg(HMODULE hModule, int resourceID, bool inMem) {
    if (!AddArchiveFromResource(hModule, resourceID, inMem)) {
        MessageBoxW(NULL, L"无法打开内置的资源文件。", L"错误", MB_ICONERROR);
        ExitProcess(1);
        return;
    }
}

bool VFS::ContainsFile(std::string path) {
    path = str_util::str_replace(path, "/", "\\");
    if (fileop::isabs(path)) {
        path = fileop::relpath(path, base_path);
    }
    return files.find(path) != files.end();
}

bool VFS::ContainsFile(std::wstring path) {
    std::string str;
    if (!wchar_util::wstr_to_str(str, path, CP_UTF8)) {
        return false;
    }
    return ContainsFile(str);
}

bool VFS::ContainsHandle(HANDLE hFile) {
    return handles.find(hFile) != handles.end() || IsInMemHandle(hFile);
}

HANDLE VFS::CreateFileW(std::wstring path) {
    std::string str;
    if (!wchar_util::wstr_to_str(str, path, CP_UTF8)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    str = fileop::relpath(str, base_path);
    str = str_util::str_replace(str, "/", "\\");
    auto c = files.find(str);
    if (c == files.end()) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    Xp3Archive* archive = nullptr;
    FileEntry index = (*c).second;
    for (auto a : archives) {
        for (auto& entry: a->files) {
            if (entry.filename == index.filename) {
                archive = a;
                index = entry;
                break;
            }
        }
    }
    if (!archive) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    Xp3File* file = archive->OpenFile(index);
    if (IsInMemArchive(archive)) {
        auto size = index.original_size;
        uint8_t* mem = new uint8_t[size];
        bool ok = file->readall(mem, size);
        if (!ok) {
            SetLastError(ERROR_FILE_NOT_FOUND);
            delete[] mem;
            file->close();
            delete file;
            return INVALID_HANDLE_VALUE;
        }
        file->close();
        delete file;
        auto memfile = new_memfile((const char*)mem, size);
        delete[] mem;
        if (!memfile) {
            SetLastError(ERROR_OUTOFMEMORY);
            return INVALID_HANDLE_VALUE;
        }
        inMemHandles[(HANDLE)memfile] = str;
        return (HANDLE)memfile;
    } else {
        handles[(HANDLE)file] = str;
    }
    return (HANDLE)file;
}

bool VFS::ReadFile(HANDLE hFile, LPVOID lpBuffer, DWORD nNumberOfBytesToRead, LPDWORD lpNumberOfBytesRead) {
    if (!ContainsHandle(hFile)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return false;
    }
    if (IsInMemHandle(hFile)) {
        MemFile* file = (MemFile*)hFile;
        auto readed = memfile_read(file, (char*)lpBuffer, nNumberOfBytesToRead);
        if (readed == 0) {
            SetLastError(ERROR_HANDLE_EOF);
            return false;
        }
        if (readed == -1) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return false;
        }
        if (lpNumberOfBytesRead) {
            *lpNumberOfBytesRead = readed;
        }
        return true;
    }
    Xp3File* file = (Xp3File*)hFile;
    size_t n = file->read((uint8_t*)lpBuffer, nNumberOfBytesToRead);
    if (n == 0) {
        SetLastError(file->eof() ? ERROR_HANDLE_EOF : ERROR_HANDLE_NO_LONGER_VALID);
        return false;
    }
    if (lpNumberOfBytesRead) {
        *lpNumberOfBytesRead = n;
    }
    return true;
}

void VFS::CloseHandle(HANDLE hFile) {
    if (!ContainsHandle(hFile)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return;
    }
    if (IsInMemHandle(hFile)) {
        MemFile* file = (MemFile*)hFile;
        free_memfile(file);
        inMemHandles.erase(hFile);
        return;
    }
    Xp3File* file = (Xp3File*)hFile;
    file->close();
    handles.erase(hFile);
    delete file;
}

DWORD VFS::GetFileSize(HANDLE hFile, LPDWORD lpFileSizeHigh) {
    auto f = handles.find(hFile);
    if (f == handles.end()) {
        f = inMemHandles.find(hFile);
        if (f == inMemHandles.end()) {
            SetLastError(ERROR_INVALID_HANDLE);
            return INVALID_FILE_SIZE;
        }
    }
    auto data = *f;
    auto name = data.second;
    auto size = files[name].original_size;
    if (lpFileSizeHigh) {
        *lpFileSizeHigh = size >> 32;
    }
    return size;
}

BOOL VFS::GetFileSizeEx(HANDLE hFile, PLARGE_INTEGER lpFileSize) {
    auto f = handles.find(hFile);
    if (f == handles.end()) {
        f = inMemHandles.find(hFile);
        if (f == inMemHandles.end()) {
            SetLastError(ERROR_INVALID_HANDLE);
            return FALSE;
        }
    }
    auto data = *f;
    auto name = data.second;
    auto size = files[name].original_size;
    lpFileSize->QuadPart = size;
    return TRUE;
}

DWORD VFS::SetFilePointer(HANDLE hFile, LONG lDistanceToMove, PLONG lpDistanceToMoveHigh, DWORD dwMoveMethod) {
    if (!ContainsHandle(hFile)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return INVALID_SET_FILE_POINTER;
    }
    if (IsInMemHandle(hFile)) {
        MemFile* file = (MemFile*)hFile;
        if (!file) {
            SetLastError(ERROR_INVALID_HANDLE);
            return INVALID_SET_FILE_POINTER;
        }
        int64_t offset = lDistanceToMove;
        if (lpDistanceToMoveHigh) {
            offset |= ((int64_t)*lpDistanceToMoveHigh) << 32;
        }
        int code = memfile_seek(file, offset, dwMoveMethod);
        if (code == -1) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return INVALID_SET_FILE_POINTER;
        }
        int64_t n = memfile_tell(file);
        if (n == -1) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return INVALID_SET_FILE_POINTER;
        }
        if (lpDistanceToMoveHigh) {
            *lpDistanceToMoveHigh = n >> 32;
        }
        return n;
    }
    Xp3File* file = (Xp3File*)hFile;
    if (!file) {
        SetLastError(ERROR_INVALID_HANDLE);
        return INVALID_SET_FILE_POINTER;
    }
    int64_t offset = lDistanceToMove;
    if (lpDistanceToMoveHigh) {
        offset |= ((int64_t)*lpDistanceToMoveHigh) << 32;
    }
    auto code = file->seek(offset, dwMoveMethod);
    if (!code) {
        SetLastError(ERROR_INVALID_ACCESS);
        return INVALID_SET_FILE_POINTER;
    }
    auto n = file->tell();
    if (n == -1) {
        SetLastError(ERROR_INVALID_ACCESS);
        return INVALID_SET_FILE_POINTER;
    }
    if (lpDistanceToMoveHigh) {
        *lpDistanceToMoveHigh = n >> 32;
    }
    return n;
}

BOOL VFS::SetFilePointerEx(HANDLE hFile, LARGE_INTEGER liDistanceToMove, PLARGE_INTEGER lpNewFilePointer, DWORD dwMoveMethod) {
    if (!ContainsHandle(hFile)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (IsInMemHandle(hFile)) {
        MemFile* file = (MemFile*)hFile;
        if (!file) {
            SetLastError(ERROR_INVALID_HANDLE);
            return FALSE;
        }
        int64_t offset = liDistanceToMove.QuadPart;
        int code = memfile_seek(file, offset, dwMoveMethod);
        if (code == -1) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        int64_t n = memfile_tell(file);
        if (n == -1) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        if (lpNewFilePointer) {
            lpNewFilePointer->QuadPart = n;
        }
        return TRUE;
    }
    Xp3File* file = (Xp3File*)hFile;
    if (!file) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    int64_t offset = liDistanceToMove.QuadPart;
    auto code = file->seek(offset, dwMoveMethod);
    if (!code) {
        SetLastError(ERROR_INVALID_ACCESS);
        return FALSE;
    }
    auto n = file->tell();
    if (n == -1) {
        SetLastError(ERROR_INVALID_ACCESS);
        return FALSE;
    }
    if (lpNewFilePointer) {
        lpNewFilePointer->QuadPart = n;
    }
    return TRUE;
}

std::string VFS::GetBasePath() {
    return base_path;
}

BOOL VFS::GetFileAttributesExW(LPCWSTR lpFileName, GET_FILEEX_INFO_LEVELS fInfoLevelId, LPVOID lpFileInformation) {
    std::string path;
    if (!wchar_util::wstr_to_str(path, lpFileName, CP_UTF8)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    path = str_util::str_replace(path, "/", "\\");
    if (fileop::isabs(path)) {
        path = fileop::relpath(path, base_path);
    }
    auto c = files.find(path);
    if (c == files.end()) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return FALSE;
    }
    auto st = (*c).second;
    if (fInfoLevelId == GetFileExInfoStandard) {
        if (!lpFileInformation) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        WIN32_FILE_ATTRIBUTE_DATA data;
        data.dwFileAttributes = FILE_ATTRIBUTE_READONLY;
        data.ftCreationTime = data.ftLastWriteTime;
        data.ftLastAccessTime = data.ftLastWriteTime;
        data.nFileSizeHigh = st.original_size >> 32;
        data.nFileSizeLow = st.original_size & 0xFFFFFFFF;
        memcpy(lpFileInformation, &data, sizeof(data));
        return TRUE;
    }
    return FALSE;
}

bool VFS::IsInMemArchive(Xp3Archive* archive) {
    return inMemArchives.find(archive) != inMemArchives.end();
}

bool VFS::IsInMemHandle(HANDLE hFile) {
    return inMemHandles.find(hFile) != inMemHandles.end();
}
