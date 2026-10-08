#pragma once
#include <optional>

// Keep downloads local: WPD is opened read-only and only Read is used on its stream.
struct DownloadFile {
    fs::path temporary;
    HANDLE handle = INVALID_HANDLE_VALUE;
    bool published = false;
    explicit DownloadFile(const fs::path& destination) {
        for (unsigned attempt = 0; attempt < 16; ++attempt) {
            GUID unique{}; check(CoCreateGuid(&unique), "Create download temporary filename");
            temporary = destination.parent_path() / (L".mtp-download-" + guidtext(unique) + L".partial");
            handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                 FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (handle != INVALID_HANDLE_VALUE) return;
            DWORD error = GetLastError();
            if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
                throw Failure("Create local download file", HRESULT_FROM_WIN32(error));
        }
        throw Failure("Cannot allocate unique download temporary filename", HRESULT_FROM_WIN32(ERROR_FILE_EXISTS));
    }
    DownloadFile(const DownloadFile&) = delete;
    DownloadFile& operator=(const DownloadFile&) = delete;
    ~DownloadFile() {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
        if (!published && !temporary.empty()) DeleteFileW(temporary.c_str());
    }
    void write(const BYTE* bytes, DWORD count) {
        DWORD offset = 0;
        while (offset < count) {
            cancellation(); DWORD written{};
            if (!WriteFile(handle, bytes + offset, count - offset, &written, nullptr))
                throw Failure("Write local download file", HRESULT_FROM_WIN32(GetLastError()));
            if (!written || written > count - offset) throw Failure("Invalid local download write count", STG_E_WRITEFAULT);
            offset += written;
        }
    }
    void publish(const fs::path& destination) {
        cancellation();
        if (!FlushFileBuffers(handle)) throw Failure("Flush local download file", HRESULT_FROM_WIN32(GetLastError()));
        HANDLE closing = handle; handle = INVALID_HANDLE_VALUE;
        if (!CloseHandle(closing)) throw Failure("Close local download file", HRESULT_FROM_WIN32(GetLastError()));
        cancellation();
        // No MOVEFILE_REPLACE_EXISTING: an existing destination is never overwritten, even after a race.
        if (!MoveFileExW(temporary.c_str(), destination.c_str(), 0))
            throw Failure("Publish local download (destination must not exist)", HRESULT_FROM_WIN32(GetLastError()));
        published = true;
    }
};

fs::path downloadDestination(const fs::path& requested) {
    fs::path destination = fs::absolute(requested).lexically_normal();
    filename(destination.filename().wstring()); // Reject DOS devices, alternate data streams and path-only names.
    DWORD attributes = GetFileAttributesW(destination.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES)
        throw Failure("Download output already exists; choose a new filename", HRESULT_FROM_WIN32(ERROR_FILE_EXISTS));
    DWORD error = GetLastError();
    if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
        throw Failure("Check download output", HRESULT_FROM_WIN32(error));
    attributes = GetFileAttributesW(destination.parent_path().c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        throw Failure("Download output directory does not exist", HRESULT_FROM_WIN32(GetLastError()));
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY))
        throw Failure("Download output parent is not a directory", E_INVALIDARG);
    return destination;
}

std::pair<ULONGLONG, std::string> streamToFile(
    IStream* stream, const fs::path& requested,
    std::optional<ULONGLONG> advertisedSize = std::nullopt, DWORD optimal = 0) {
    if (!stream) throw Failure("Null download stream", E_POINTER);
    fs::path destination = downloadDestination(requested);
    DownloadFile output(destination);
    std::vector<BYTE> buffer(bufferSize(optimal)); Hash hash; ULONGLONG total{};
    ULONGLONG lastProgress = GetTickCount64();
    for (;;) {
        cancellation(); ULONG got{};
        HRESULT hr = stream->Read(buffer.data(), (ULONG)buffer.size(), &got);
        check(hr, "Read device download stream");
        if (got > buffer.size()) throw Failure("Invalid download read byte count", STG_E_READFAULT);
        if (!got) break;
        if (total > MAXULONGLONG - got) throw Failure("Download byte count overflow", STG_E_READFAULT);
        if (advertisedSize && (total > *advertisedSize || got > *advertisedSize - total))
            throw Failure("Download exceeds advertised object size", STG_E_READFAULT);
        output.write(buffer.data(), got); hash.add(buffer.data(), got); total += got;
        ULONGLONG now = GetTickCount64();
        if (now - lastProgress >= 500) {
            emit("{\"event\":\"download_progress\",\"bytes\":" + std::to_string(total) +
                 ",\"total\":" + (advertisedSize ? std::to_string(*advertisedSize) : "null") + "}",
                 "受信中: " + std::to_string(total) + (advertisedSize ? " / " + std::to_string(*advertisedSize) : "") + " バイト");
            lastProgress = now;
        }
    }
    if (advertisedSize && total != *advertisedSize)
        throw Failure("Downloaded size does not match advertised object size", STG_E_READFAULT);
    auto digest = hash.finish();
    output.publish(destination);
    return {total, digest};
}

void download(const Args& a) {
    auto selector = a.required(L"--device"); auto objectId = a.required(L"--object");
    fs::path destination = downloadDestination(a.required(L"--output"));
    Apartment apartment; auto id = selectDevice(selector); Device device(id, false);
    auto object = device.object(objectId);
    if (object.type == WPD_CONTENT_TYPE_FOLDER || object.type == WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT)
        throw Failure("Download requires a file object, not a folder or storage object", E_INVALIDARG);
    ComPtr<IPortableDeviceResources> resources;
    check(device.content->Transfer(&resources), "Transfer download resources");
    ComPtr<IStream> stream; DWORD optimal{};
    check(resources->GetStream(objectId.c_str(), WPD_RESOURCE_DEFAULT, STGM_READ, &optimal, &stream), "Open device download stream");
    emit("{\"event\":\"download_plan\",\"device_selector\":" + q(selector) + ",\"object_id\":" + q(objectId) +
         ",\"output\":" + q(destination.wstring()) + ",\"size\":" + (object.hasSize ? std::to_string(object.size) : "null") + "}",
         "ダウンロード開始\n  オブジェクト ID: " + utf8(objectId) + "\n  保存先: " + utf8(destination.wstring()) +
         "\n  サイズ: " + (object.hasSize ? std::to_string(object.size) + " バイト" : "不明"));
    auto result = streamToFile(stream.Get(), destination, object.hasSize ? std::optional<ULONGLONG>(object.size) : std::nullopt, optimal);
    emit("{\"event\":\"downloaded\",\"object_id\":" + q(objectId) + ",\"output\":" + q(destination.wstring()) +
         ",\"size\":" + std::to_string(result.first) + ",\"sha256\":" + quote(result.second) + "}",
         "ダウンロード完了\n  保存先: " + utf8(destination.wstring()) + "\n  サイズ: " + std::to_string(result.first) +
         " バイト\n  SHA-256: " + result.second);
}
