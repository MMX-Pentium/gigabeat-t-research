// No COM device is created here. Exercise production write and download loops with IStream doubles.
#define wmain mtp_sender_entry
#include "main.cpp"
#undef wmain
#include <iterator>

struct TestStream : IStream {
    enum Mode { Partial, Zero, TooMany, Fails } mode = Partial;
    std::vector<BYTE> bytes;
    ULONG calls = 0;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE Read(void*,ULONG,ULONG*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Write(const void* data,ULONG count,ULONG* written) override {
        ++calls;
        if (mode == Zero) { *written=0; return S_OK; }
        if (mode == TooMany) { *written=count+1; return S_OK; }
        if (mode == Fails && calls == 2) return E_ACCESSDENIED;
        *written = std::min(count,(ULONG)3);
        const BYTE* first = (const BYTE*)data; bytes.insert(bytes.end(),first,first+*written); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER,DWORD,ULARGE_INTEGER*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CopyTo(IStream*,ULARGE_INTEGER,ULARGE_INTEGER*,ULARGE_INTEGER*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Commit(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Revert() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER,ULARGE_INTEGER,DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER,ULARGE_INTEGER,DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Stat(STATSTG*,DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Clone(IStream**) override { return E_NOTIMPL; }
};
void expect(bool condition,const char* message) { if (!condition) throw std::runtime_error(message); }
void rejected(TestStream& stream,const std::vector<BYTE>& data,HRESULT expected) {
    try { writeAll(&stream,data.data(),(ULONG)data.size()); } catch (const Failure& f) { expect(f.code == expected,"wrong HRESULT"); return; }
    throw std::runtime_error("write should fail");
}
struct DownloadStream : TestStream {
    enum ReadMode { Chunks, FinalPartial, ReadFails, InvalidCount, CancelDuring } readMode = Chunks;
    std::vector<BYTE> source;
    size_t position = 0;
    ULONG readCalls = 0;
    HRESULT STDMETHODCALLTYPE Read(void* buffer, ULONG count, ULONG* got) override {
        ++readCalls; *got = 0;
        if (readMode == ReadFails && readCalls == 2) return E_ACCESSDENIED;
        if (readMode == InvalidCount) { *got = count + 1; return S_OK; }
        if (readMode == CancelDuring && readCalls == 2) cancelled = true;
        *got = (ULONG)std::min(source.size() - position, (size_t)std::min(count, (ULONG)3));
        if (*got) std::copy_n(source.data() + position, *got, (BYTE*)buffer); position += *got;
        if (!*got || (readMode == FinalPartial && position == source.size())) return S_FALSE;
        return S_OK;
    }
};
struct DownloadTestDirectory {
    fs::path path;
    DownloadTestDirectory() {
        // Every test owns a fresh directory under the executable's build directory.
        std::vector<wchar_t> module(32768);
        DWORD length = GetModuleFileNameW(nullptr, module.data(), (DWORD)module.size());
        if (!length || length == module.size()) throw std::runtime_error("cannot locate test executable");
        GUID unique{}; check(CoCreateGuid(&unique), "Create test directory ID");
        path = fs::path(std::wstring(module.data(), length)).parent_path() / (L"download-tests-" + guidtext(unique));
        expect(fs::create_directory(path), "cannot create unique download test directory");
    }
    ~DownloadTestDirectory() {
        // No recursive deletion: only this test's direct child files are removed.
        std::error_code error;
        for (fs::directory_iterator i(path, error), end; !error && i != end; i.increment(error)) {
            std::error_code ignored; fs::remove(i->path(), ignored);
        }
        fs::remove(path, error);
    }
    void noPartial() const {
        for (const auto& entry : fs::directory_iterator(path))
            expect(entry.path().filename().wstring().rfind(L".mtp-download-", 0) != 0, "incomplete download file was not cleaned up");
    }
};
std::vector<BYTE> localBytes(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    expect(input.is_open(), "downloaded local file missing");
    return std::vector<BYTE>(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}
void downloadRejected(DownloadStream& stream, const fs::path& path,
                      std::optional<ULONGLONG> size, HRESULT expected, const DownloadTestDirectory& directory) {
    bool didFail = false;
    try { streamToFile(&stream, path, size); }
    catch (const Failure& failure) { cancelled = false; didFail = true; expect(failure.code == expected, "wrong download failure HRESULT"); }
    cancelled = false;
    expect(didFail, "download should fail");
    expect(!fs::exists(path), "failed download published a destination file");
    directory.noPartial();
}
void downloadTests() {
    DownloadTestDirectory directory;
    const std::vector<BYTE> source{0,1,2,0xff,4,5,6,7,8,9};
    Hash expectedHash; expectedHash.add(source.data(), (ULONG)source.size()); auto digest = expectedHash.finish();
    DownloadStream partial; partial.source = source;
    auto partialPath = directory.path / L"partial.bin";
    auto result = streamToFile(&partial, partialPath, source.size(), 1);
    expect(result.first == source.size() && result.second == digest && localBytes(partialPath) == source,
           "partial reads corrupt download or hash");
    expect(partial.readCalls == 5, "partial download did not read through EOF");
    directory.noPartial();
    DownloadStream finalPartial; finalPartial.source = source; finalPartial.readMode = DownloadStream::FinalPartial;
    auto finalPath = directory.path / L"sfalse.bin";
    result = streamToFile(&finalPartial, finalPath);
    expect(result.first == source.size() && result.second == digest && localBytes(finalPath) == source,
           "S_FALSE with data lost download bytes");
    DownloadStream empty;
    auto emptyPath = directory.path / L"empty.bin";
    result = streamToFile(&empty, emptyPath, 0);
    expect(result.first == 0 && localBytes(emptyPath).empty() &&
           result.second == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "empty download failed");
    DownloadStream failed; failed.source = source; failed.readMode = DownloadStream::ReadFails;
    downloadRejected(failed, directory.path / L"failed.bin", source.size(), E_ACCESSDENIED, directory);
    expect(failed.readCalls == 2 && failed.position == 3, "failed download retried read");
    DownloadStream tooLarge; tooLarge.source = source;
    downloadRejected(tooLarge, directory.path / L"too-large.bin", 2, STG_E_READFAULT, directory);
    DownloadStream invalid; invalid.readMode = DownloadStream::InvalidCount;
    downloadRejected(invalid, directory.path / L"invalid.bin", std::nullopt, STG_E_READFAULT, directory);
    DownloadStream shortStream; shortStream.source = source;
    downloadRejected(shortStream, directory.path / L"short.bin", source.size() + 1, STG_E_READFAULT, directory);
    DownloadStream existing; existing.source = {9,9,9};
    bool refused = false;
    try { streamToFile(&existing, partialPath); }
    catch (const Failure& failure) { refused = true; expect(failure.code == HRESULT_FROM_WIN32(ERROR_FILE_EXISTS), "wrong existing-file failure"); }
    expect(refused && existing.readCalls == 0 && localBytes(partialPath) == source, "existing output overwritten or device stream read");
    directory.noPartial();
    DownloadStream preCancelled; preCancelled.source = source; cancelled = true;
    downloadRejected(preCancelled, directory.path / L"cancel-before.bin", source.size(), HRESULT_FROM_WIN32(ERROR_CANCELLED), directory);
    expect(!preCancelled.readCalls, "cancelled download read device stream");
    DownloadStream during; during.source = source; during.readMode = DownloadStream::CancelDuring;
    downloadRejected(during, directory.path / L"cancel-during.bin", source.size(), HRESULT_FROM_WIN32(ERROR_CANCELLED), directory);
    expect(during.readCalls == 2, "mid-download cancellation was ignored");
    bool nullRefused = false;
    auto nullPath = directory.path / L"null.bin";
    try { streamToFile(nullptr, nullPath); }
    catch (const Failure& failure) { nullRefused = true; expect(failure.code == E_POINTER, "wrong null stream failure"); }
    expect(nullRefused && !fs::exists(nullPath), "null stream download was not rejected safely");
    directory.noPartial();
}
int wmain() {
    try {
        std::vector<BYTE> source{0,1,2,0xff,4,5,6,7,8,9};
        TestStream partial; writeAll(&partial,source.data(),(ULONG)source.size());
        expect(partial.calls==4 && partial.bytes==source,"partial writes corrupt data");
        TestStream empty; writeAll(&empty,source.data(),0); expect(!empty.calls,"zero-length write calls device");
        TestStream zero; zero.mode=TestStream::Zero; rejected(zero,source,STG_E_WRITEFAULT);
        TestStream excessive; excessive.mode=TestStream::TooMany; rejected(excessive,source,STG_E_WRITEFAULT);
        TestStream failure; failure.mode=TestStream::Fails; rejected(failure,source,E_ACCESSDENIED);
        expect(failure.calls==2 && failure.bytes.size()==3,"write failure retries or duplicates data");
        TestStream interrupted; cancelled=true; rejected(interrupted,source,HRESULT_FROM_WIN32(ERROR_CANCELLED)); cancelled=false;
        expect(!interrupted.calls,"cancellation wrote data");
        expect(bufferSize(0)==65536 && bufferSize(1)==4096 && bufferSize(0xffffffff)==1024*1024,"unbounded driver buffer");
        Hash hash; const BYTE abc[]{'a','b','c'}; hash.add(abc,3);
        expect(hash.finish()=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","SHA256 implementation wrong");
        downloadTests();
        std::cout << "19 transfer tests passed (no device access)\n"; return 0;
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
