// No COM device is created here. Exercise the production write loop with IStream doubles.
#define wmain mtp_sender_entry
#include "main.cpp"
#undef wmain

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
        std::cout << "8 transfer tests passed (no device access)\n"; return 0;
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
