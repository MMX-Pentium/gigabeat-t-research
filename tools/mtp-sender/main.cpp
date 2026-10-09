#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <portabledeviceapi.h>
#include <portabledevice.h>
#include <WpdMtpExtensions.h>
#include <wrl/client.h>
#include <bcrypt.h>
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

struct Failure : std::runtime_error {
    HRESULT code;
    Failure(const std::string& message, HRESULT hr = E_FAIL) : std::runtime_error(message), code(hr) {}
};
void check(HRESULT hr, const char* operation) { if (FAILED(hr)) throw Failure(operation, hr); }
std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    if (!n) throw Failure("Invalid Unicode text", HRESULT_FROM_WIN32(GetLastError()));
    std::string result(n, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), (int)text.size(), result.data(), n, nullptr, nullptr);
    return result;
}
std::string quote(const std::string& s) {
    std::ostringstream out; out << '"';
    for (unsigned char c : s) {
        switch (c) {
        case '"': out << "\\\""; break; case '\\': out << "\\\\"; break;
        case '\n': out << "\\n"; break; case '\r': out << "\\r"; break; case '\t': out << "\\t"; break;
        default: if (c < 32) out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << (int)c << std::dec;
                 else out << (char)c;
        }
    }
    out << '"'; return out.str();
}
std::string q(const std::wstring& s) { return quote(utf8(s)); }
std::string hexhr(HRESULT hr) { std::ostringstream s; s << "0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << (unsigned long)hr; return s.str(); }
std::wstring guidtext(const GUID& guid) { wchar_t s[40]{}; StringFromGUID2(guid, s, 40); return s; }
std::ofstream logfile;
bool jsonOutput = false;
void emit(const std::string& line, const std::string& human = "") {
    std::cout << (jsonOutput ? line : human) << '\n';
    if (logfile.is_open()) { logfile << line << '\n'; logfile.flush(); }
}
std::atomic_bool cancelled{false};
BOOL WINAPI consoleHandler(DWORD event) { if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT) { cancelled = true; return TRUE; } return FALSE; }
void cancellation() { if (cancelled) throw Failure("Transfer interrupted", HRESULT_FROM_WIN32(ERROR_CANCELLED)); }

template<class T> ComPtr<T> create(REFCLSID clsid) {
    ComPtr<T> object; check(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&object)), "CoCreateInstance"); return object;
}
struct Apartment {
    Apartment() { check(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "CoInitializeEx"); }
    ~Apartment() { CoUninitialize(); }
};
struct Memory {
    PWSTR value = nullptr;
    ~Memory() { CoTaskMemFree(value); }
};
struct File {
    HANDLE handle = INVALID_HANDLE_VALUE;
    explicit File(const fs::path& path) {
        handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (handle == INVALID_HANDLE_VALUE) throw Failure("Open local file", HRESULT_FROM_WIN32(GetLastError()));
    }
    ~File() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    ULONGLONG size() {
        LARGE_INTEGER n{}; if (!GetFileSizeEx(handle, &n)) throw Failure("GetFileSizeEx", HRESULT_FROM_WIN32(GetLastError()));
        if (GetFileType(handle) != FILE_TYPE_DISK) throw Failure("Input must be a regular file", E_INVALIDARG);
        return n.QuadPart;
    }
    DWORD read(BYTE* data, DWORD n) {
        DWORD got{}; if (!ReadFile(handle, data, n, &got, nullptr)) throw Failure("Read local file", HRESULT_FROM_WIN32(GetLastError())); return got;
    }
    void rewind() { LARGE_INTEGER zero{}; if (!SetFilePointerEx(handle, zero, nullptr, FILE_BEGIN)) throw Failure("Rewind local file", HRESULT_FROM_WIN32(GetLastError())); }
};
struct Hash {
    BCRYPT_ALG_HANDLE algorithm{}; BCRYPT_HASH_HANDLE hash{};
    Hash() {
        check((HRESULT)BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0), "BCryptOpenAlgorithmProvider");
        auto status = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);
        if (status < 0) { BCryptCloseAlgorithmProvider(algorithm, 0); algorithm = nullptr; check((HRESULT)status, "BCryptCreateHash"); }
    }
    ~Hash() { if (hash) BCryptDestroyHash(hash); if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0); }
    void add(const BYTE* b, ULONG n) { check((HRESULT)BCryptHashData(hash, const_cast<PUCHAR>(b), n, 0), "BCryptHashData"); }
    std::string finish() { BYTE digest[32]; check((HRESULT)BCryptFinishHash(hash, digest, 32, 0), "BCryptFinishHash"); std::ostringstream s; for (BYTE b : digest) s << std::hex << std::setw(2) << std::setfill('0') << (int)b; return s.str(); }
};
std::string hashfile(File& f) { Hash h; std::vector<BYTE> b(65536); DWORD n; while ((n = f.read(b.data(), (DWORD)b.size()))) { cancellation(); h.add(b.data(), n); } f.rewind(); return h.finish(); }

struct Args {
    std::wstring command;
    std::map<std::wstring, std::wstring> values;
    bool dry = false, verify = false;
    std::wstring get(const std::wstring& key, const std::wstring& fallback = L"") const {
        auto i = values.find(key); return i == values.end() ? fallback : i->second;
    }
    std::wstring required(const std::wstring& key) const { auto v = get(key); if (v.empty()) throw Failure("Required option: " + utf8(key), E_INVALIDARG); return v; }
};
Args parse(int argc, wchar_t** argv) {
    Args a; a.command = argc < 2 ? L"help" : argv[1];
    if (a.command == L"--help" || a.command == L"-h") a.command = L"help";
    const std::map<std::wstring, std::vector<std::wstring>> allowed{
        {L"help", {}}, {L"devices", {L"--log"}},
        {L"ls", {L"--device", L"--parent", L"--log"}},
        {L"inspect", {L"--device", L"--object", L"--log"}},
        {L"scan", {L"--device", L"--from", L"--to", L"--prefix", L"--count", L"--name", L"--dry-run", L"--log"}},
        {L"tree", {L"--device", L"--parent", L"--depth", L"--limit", L"--name", L"--dry-run", L"--log"}},
        {L"download", {L"--device", L"--object", L"--output", L"--log"}},
        {L"send-cescript", {L"--device", L"--parent", L"--exe", L"--script", L"--name", L"--dry-run", L"--verify", L"--log"}},
        {L"send", {L"--device", L"--parent", L"--file", L"--name", L"--format", L"--log", L"--dry-run", L"--verify"}}
    };
    auto cmd = allowed.find(a.command); if (cmd == allowed.end()) throw Failure("Unknown command", E_INVALIDARG);
    for (int i = 2; i < argc; ++i) {
        std::wstring key = argv[i];
        if (key != L"--json" && std::find(cmd->second.begin(), cmd->second.end(), key) == cmd->second.end()) throw Failure("Unknown option: " + utf8(key), E_INVALIDARG);
        if (a.values.count(key)) throw Failure("Duplicate option: " + utf8(key), E_INVALIDARG);
        if (key == L"--dry-run" || key == L"--verify" || key == L"--json") { a.values[key] = L"true"; if (key == L"--dry-run") a.dry = true; else if (key == L"--verify") a.verify = true; }
        else { if (++i == argc || std::wstring(argv[i]).empty() || std::wstring(argv[i]).rfind(L"--", 0) == 0) throw Failure("Missing option value: " + utf8(key), E_INVALIDARG); a.values[key] = argv[i]; }
    }
    return a;
}
GUID format(const std::wstring& text) {
    if (text == L"generic" || text == L"unspecified") return WPD_OBJECT_FORMAT_UNSPECIFIED;
    if (text == L"firmware") return GUID{0xb8020000, 0xae6c, 0x4804, {0x98,0xba,0xc5,0x7b,0x46,0x96,0x5f,0xe7}};
    if (!text.empty() && text.front() == L'{') { GUID g{}; check(CLSIDFromString(text.c_str(), &g), "Parse format GUID"); return g; }
    if (text.empty() || text.front() == L'-' || text.front() == L'+') throw Failure("Invalid MTP format code", E_INVALIDARG);
    size_t end{}; unsigned long n{};
    try { n = std::stoul(text, &end, text.rfind(L"0x",0) == 0 || text.rfind(L"0X",0) == 0 ? 16 : 10); }
    catch (...) { throw Failure("Invalid MTP format code", E_INVALIDARG); }
    if (end != text.size() || n > 0xffff) throw Failure("MTP format code must be 0..65535", E_INVALIDARG);
    return GUID{(ULONG)(n << 16), 0xae6c, 0x4804, {0x98,0xba,0xc5,0x7b,0x46,0x96,0x5f,0xe7}};
}
void filename(const std::wstring& s) {
    if (s.empty() || s == L"." || s == L".." || s.size() > 254) throw Failure("Filename must contain 1..254 UTF-16 units", E_INVALIDARG);
    for (wchar_t c : s) if (c < 32 || std::wstring(L"\\/:*?\"<>|").find(c) != std::wstring::npos) throw Failure("Filename must not contain a path or reserved characters", E_INVALIDARG);
    if (s.back() == L'.' || s.back() == L' ') throw Failure("Filename must not end with a dot or space", E_INVALIDARG);
    std::wstring stem = s.substr(0,s.find(L'.'));
    std::transform(stem.begin(),stem.end(),stem.begin(),[](wchar_t c){return (wchar_t)towupper(c);});
    if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" ||
        (stem.size() == 4 && (stem.substr(0,3) == L"COM" || stem.substr(0,3) == L"LPT") && stem[3] >= L'1' && stem[3] <= L'9'))
        throw Failure("Reserved DOS filename", E_INVALIDARG);
    utf8(s); // rejects unpaired UTF-16 surrogates
}

struct DeviceInfo { std::wstring id, name; };
std::vector<DeviceInfo> devices() {
    auto manager = create<IPortableDeviceManager>(CLSID_PortableDeviceManager);
    check(manager->RefreshDeviceList(), "RefreshDeviceList");
    DWORD count{}; check(manager->GetDevices(nullptr, &count), "GetDevices count");
    std::vector<PWSTR> ids(count, nullptr); std::vector<DeviceInfo> output;
    if (!count) return output;
    HRESULT hr = manager->GetDevices(ids.data(), &count);
    if (hr == S_FALSE) { for (auto s : ids) CoTaskMemFree(s); throw Failure("Device list changed; retry devices", HRESULT_FROM_WIN32(ERROR_MORE_DATA)); }
    if (FAILED(hr)) { for (auto s : ids) CoTaskMemFree(s); check(hr, "GetDevices (device list changed; retry)"); }
    try {
        for (DWORD i = 0; i < count; ++i) {
            if (!ids[i]) continue;
            std::wstring name; DWORD chars{};
            if (SUCCEEDED(manager->GetDeviceFriendlyName(ids[i], nullptr, &chars)) && chars) {
                std::vector<wchar_t> buffer(chars);
                if (SUCCEEDED(manager->GetDeviceFriendlyName(ids[i], buffer.data(), &chars))) name = buffer.data();
            }
            output.push_back({ids[i],name});
        }
    } catch (...) { for (auto s : ids) CoTaskMemFree(s); throw; }
    for (auto s : ids) CoTaskMemFree(s);
    return output;
}
std::wstring selectDevice(const std::wstring& selector) {
    auto all = devices(); if (all.empty()) throw Failure("No WPD devices connected", HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
    bool numeric = !selector.empty() && std::all_of(selector.begin(), selector.end(), [](wchar_t c){return c>=L'0' && c<=L'9';});
    if (numeric) {
        size_t index; try { index = std::stoull(selector); } catch (...) { throw Failure("Invalid device index", E_INVALIDARG); }
        if (index >= all.size()) throw Failure("Device index out of range", E_INVALIDARG); return all[index].id;
    }
    for (const auto& d : all) if (d.id == selector) return d.id;
    throw Failure("Device ID not found; run devices again", HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
}
std::wstring stringvalue(IPortableDeviceValues* values, REFPROPERTYKEY key) {
    Memory s; if (FAILED(values->GetStringValue(key, &s.value))) return L""; return s.value ? s.value : L"";
}
struct Object { std::wstring id, parent, name, original; GUID type{}, format{}; ULONGLONG size{}; bool hasSize = false; };
struct Device {
    ComPtr<IPortableDevice> portable;
    ComPtr<IPortableDeviceContent> content;
    ComPtr<IPortableDeviceProperties> properties;
    explicit Device(const std::wstring& id, bool write) {
        auto info = create<IPortableDeviceValues>(CLSID_PortableDeviceValues);
        check(info->SetStringValue(WPD_CLIENT_NAME, L"Gigabeat MTP Sender"), "Client name");
        check(info->SetUnsignedIntegerValue(WPD_CLIENT_MAJOR_VERSION, 1), "Client version");
        check(info->SetUnsignedIntegerValue(WPD_CLIENT_MINOR_VERSION, 1), "Client version");
        check(info->SetUnsignedIntegerValue(WPD_CLIENT_REVISION, 0), "Client version");
        check(info->SetUnsignedIntegerValue(WPD_CLIENT_DESIRED_ACCESS, write ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ), "Client access");
        portable = create<IPortableDevice>(CLSID_PortableDeviceFTM);
        check(portable->Open(id.c_str(), info.Get()), "Open WPD device");
        check(portable->Content(&content), "Content"); check(content->Properties(&properties), "Properties");
    }
    ~Device() { if (portable) portable->Close(); }
    Object object(const std::wstring& id) {
        auto keys = create<IPortableDeviceKeyCollection>(CLSID_PortableDeviceKeyCollection);
        for (const auto& k : {WPD_OBJECT_ID,WPD_OBJECT_PARENT_ID,WPD_OBJECT_NAME,WPD_OBJECT_ORIGINAL_FILE_NAME,WPD_OBJECT_CONTENT_TYPE,WPD_OBJECT_FORMAT,WPD_OBJECT_SIZE}) check(keys->Add(k), "Add object key");
        ComPtr<IPortableDeviceValues> values; check(properties->GetValues(id.c_str(), keys.Get(), &values), "Get object properties");
        Object o; o.id = stringvalue(values.Get(), WPD_OBJECT_ID);
        if (o.id.empty()) throw Failure("Object does not exist or cannot be read", HRESULT_FROM_WIN32(ERROR_NOT_FOUND));
        o.parent = stringvalue(values.Get(), WPD_OBJECT_PARENT_ID); o.name = stringvalue(values.Get(), WPD_OBJECT_NAME);
        o.original = stringvalue(values.Get(), WPD_OBJECT_ORIGINAL_FILE_NAME);
        values->GetGuidValue(WPD_OBJECT_CONTENT_TYPE, &o.type); values->GetGuidValue(WPD_OBJECT_FORMAT, &o.format);
        o.hasSize = SUCCEEDED(values->GetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE, &o.size)); return o;
    }
    std::vector<Object> children(const std::wstring& parent) {
        ComPtr<IEnumPortableDeviceObjectIDs> enumeration;
        check(content->EnumObjects(0, parent.c_str(), nullptr, &enumeration), "EnumObjects");
        std::vector<Object> result;
        for (;;) {
            cancellation(); Memory id; DWORD got{}; HRESULT hr = enumeration->Next(1, &id.value, &got);
            check(hr, "EnumObjects.Next"); if (!got) break;
            if (!id.value) throw Failure("Device returned a null object ID");
            result.push_back(object(id.value));
        }
        return result;
    }
    // Property query that reports "not present" instead of throwing, for handle probing.
    bool tryObject(const std::wstring& id, Object& result) {
        result = Object{};
        auto keys = create<IPortableDeviceKeyCollection>(CLSID_PortableDeviceKeyCollection);
        for (const auto& k : {WPD_OBJECT_ID,WPD_OBJECT_PARENT_ID,WPD_OBJECT_NAME,WPD_OBJECT_ORIGINAL_FILE_NAME,WPD_OBJECT_CONTENT_TYPE,WPD_OBJECT_FORMAT,WPD_OBJECT_SIZE}) {
            if (FAILED(keys->Add(k))) return false;
        }
        ComPtr<IPortableDeviceValues> values;
        if (FAILED(properties->GetValues(id.c_str(), keys.Get(), &values)) || !values) return false;
        result.id = stringvalue(values.Get(), WPD_OBJECT_ID);
        if (result.id.empty()) return false;
        result.parent = stringvalue(values.Get(), WPD_OBJECT_PARENT_ID);
        result.name = stringvalue(values.Get(), WPD_OBJECT_NAME);
        result.original = stringvalue(values.Get(), WPD_OBJECT_ORIGINAL_FILE_NAME);
        values->GetGuidValue(WPD_OBJECT_CONTENT_TYPE, &result.type);
        values->GetGuidValue(WPD_OBJECT_FORMAT, &result.format);
        result.hasSize = SUCCEEDED(values->GetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE, &result.size));
        return true;
    }
};
std::string objectjson(const Object& o) {
    return "{\"id\":"+q(o.id)+",\"parent\":"+q(o.parent)+",\"name\":"+q(o.name)+",\"filename\":"+q(o.original)+",\"content_type\":"+q(guidtext(o.type))+",\"format\":"+q(guidtext(o.format))+",\"size\":"+(o.hasSize?std::to_string(o.size):"null")+"}";
}
std::string display(std::wstring text) {
    for (auto& c : text) if (c < 32 || c == 127) c = L' ';
    return utf8(text);
}
std::string objecthuman(const Object& o, bool detail = false) {
    std::string kind = o.type == WPD_CONTENT_TYPE_FOLDER ? "フォルダー" :
        o.type == WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT ? "機能・ストレージ" : "ファイル";
    std::string result = "["+kind+"] "+display(o.original.empty()?o.name:o.original)+"\n  ID: "+display(o.id);
    if (o.hasSize) result += "\n  サイズ: "+std::to_string(o.size)+" バイト";
    if (detail) result += "\n  親ID: "+display(o.parent)+"\n  形式: "+utf8(guidtext(o.format))+"\n  コンテンツ種別: "+utf8(guidtext(o.type));
    return result;
}
unsigned long long parseNumber(const std::wstring& text, const wchar_t* option) {
    if (text.empty()) throw Failure("Missing value for " + utf8(option), E_INVALIDARG);
    size_t end{}; unsigned long long value{};
    try { value = std::stoull(text, &end, (text.rfind(L"0x",0) == 0 || text.rfind(L"0X",0) == 0) ? 16 : 10); }
    catch (...) { throw Failure("Invalid number for " + utf8(option) + ": " + utf8(text), E_INVALIDARG); }
    if (end != text.size()) throw Failure("Invalid number for " + utf8(option) + ": " + utf8(text), E_INVALIDARG);
    return value;
}
std::string hexText(unsigned long long value) {
    std::ostringstream s; s << std::hex << std::uppercase << value; return s.str();
}
// The WPD MTP driver names objects "o<handle in hex>"; probing those IDs asks the
// device about handles that its own enumeration does not return.
std::wstring handleId(unsigned long long value) { wchar_t buffer[32]{}; swprintf_s(buffer, L"o%llX", value); return buffer; }
struct HandleRange { unsigned long long from{}, to{}; };
HandleRange handleRange(const Args& a) {
    HandleRange range;
    std::wstring prefix = a.get(L"--prefix");
    if (!prefix.empty()) {
        range.from = parseNumber(prefix, L"--prefix");
        unsigned long long count = a.get(L"--count").empty() ? 256ull : parseNumber(a.get(L"--count"), L"--count");
        if (!count) throw Failure("--count must be at least 1", E_INVALIDARG);
        range.to = range.from + count - 1;
    } else {
        std::wstring from = a.get(L"--from"), to = a.get(L"--to");
        if (from.empty()) throw Failure("Option --from or --prefix is required", E_INVALIDARG);
        if (!a.get(L"--count").empty()) throw Failure("Option --count requires --prefix", E_INVALIDARG);
        range.from = parseNumber(from, L"--from");
        range.to = to.empty() ? range.from : parseNumber(to, L"--to");
    }
    if (range.from > range.to || range.to > 0xffffffffull)
        throw Failure("Handle range must satisfy 0 <= from <= to <= 0xFFFFFFFF", E_INVALIDARG);
    return range;
}
void scanHandles(const Args& a, Device* device) {
    HandleRange range = handleRange(a); std::wstring filter = a.get(L"--name");
    if (!device) {
        emit("{\"event\":\"plan\",\"dry_run\":true,\"from\":"+std::to_string(range.from)+",\"to\":"+std::to_string(range.to)+",\"name_filter\":"+q(filter)+"}",
             "走査予定（ドライラン・端末に接続しません）\n  ID: o"+hexText(range.from)+" .. o"+hexText(range.to)+
             "\n  件数: "+std::to_string(range.to-range.from+1)+"\n  名前の絞り込み: "+(filter.empty()?"なし":display(filter)));
        return;
    }
    unsigned long long scanned = 0, found = 0, empty = 0;
    const unsigned long long total = range.to - range.from + 1;
    for (unsigned long long handle = range.from; handle <= range.to; ++handle) {
        cancellation();
        ++scanned;
        Object object;
        if (device->tryObject(handleId(handle), object)) {
            std::wstring name = object.original.empty() ? object.name : object.original;
            // The device also answers for handles it cannot describe; report those briefly.
            if (name.empty() && object.parent.empty()) {
                ++empty;
                if (filter.empty()) emit("{\"event\":\"empty\",\"id\":"+q(object.id)+"}", "空の応答: "+display(object.id));
                continue;
            }
            ++found;
            if (filter.empty() || name.find(filter) != std::wstring::npos)
                emit("{\"event\":\"object\",\"object\":"+objectjson(object)+"}", objecthuman(object,true));
        }
        if ((scanned % 512) == 0) std::cerr << "scanned " << scanned << "/" << total << ", hits " << found << std::endl;
    }
    emit("{\"event\":\"scan\",\"from\":"+std::to_string(range.from)+",\"to\":"+std::to_string(range.to)+
         ",\"scanned\":"+std::to_string(scanned)+",\"found\":"+std::to_string(found)+",\"empty\":"+std::to_string(empty)+"}",
         "走査完了: "+std::to_string(scanned)+" 件を確認、"+std::to_string(found)+" 件が有効、"+std::to_string(empty)+" 件は空の応答");
}
struct TreeState { unsigned long long listed{}, limit{}; std::wstring filter; };
void treeWalk(Device& device, const std::wstring& parent, const std::wstring& prefix, int depth, TreeState& state) {
    std::vector<Object> children;
    try { children = device.children(parent); } catch (const Failure&) { return; }
    for (const Object& child : children) {
        cancellation();
        if (++state.listed > state.limit) throw Failure("Entry limit reached; raise --limit", HRESULT_FROM_WIN32(ERROR_MORE_DATA));
        std::wstring name = child.original.empty() ? child.name : child.original;
        std::wstring path = prefix.empty() ? name : prefix + L"\\" + name;
        bool folder = child.type == WPD_CONTENT_TYPE_FOLDER;
        if (state.filter.empty() || path.find(state.filter) != std::wstring::npos)
            emit("{\"event\":\"entry\",\"path\":"+q(path)+",\"folder\":"+(folder?"true":"false")+",\"object\":"+objectjson(child)+"}",
                 std::string(folder?"[D] ":"[F] ")+display(path)+(child.hasSize?"  "+std::to_string(child.size)+" バイト":"")+"  ("+display(child.id)+")");
        if (folder && depth > 1) treeWalk(device, child.id, path, depth-1, state);
    }
}
void treeObjects(const Args& a, Device* device) {
    std::wstring parent = a.get(L"--parent", L"DEVICE");
    int depth = (int)parseNumber(a.get(L"--depth", L"3"), L"--depth");
    if (depth < 1 || depth > 32) throw Failure("--depth must be 1..32", E_INVALIDARG);
    unsigned long long limit = parseNumber(a.get(L"--limit", L"2000"), L"--limit");
    if (!limit) throw Failure("--limit must be at least 1", E_INVALIDARG);
    std::wstring filter = a.get(L"--name");
    if (!device) {
        emit("{\"event\":\"plan\",\"dry_run\":true,\"parent\":"+q(parent)+",\"depth\":"+std::to_string(depth)+",\"limit\":"+std::to_string(limit)+"}",
             "一覧予定（ドライラン・端末に接続しません）\n  親ID: "+display(parent)+"\n  深さ: "+std::to_string(depth)+
             "\n  上限: "+std::to_string(limit)+"\n  名前の絞り込み: "+(filter.empty()?"なし":display(filter)));
        return;
    }
    Object root = device->object(parent);
    TreeState state; state.limit = limit; state.filter = filter;
    treeWalk(*device, parent, root.original.empty() ? root.name : root.original, depth, state);
    emit("{\"event\":\"tree\",\"parent\":"+q(parent)+",\"entries\":"+std::to_string(state.listed)+"}",
         "一覧完了: "+std::to_string(state.listed)+" 件");
}
DWORD bufferSize(DWORD n) { return n ? std::clamp(n, (DWORD)4096, (DWORD)(1024*1024)) : 65536; }
void writeAll(IStream* stream, const BYTE* buffer, ULONG count) {
    ULONG offset = 0;
    while (offset < count) {
        cancellation(); ULONG written{};
        check(stream->Write(buffer+offset,count-offset,&written), "Write MTP data");
        if (!written || written > count-offset) throw Failure("Invalid/zero-byte stream write", STG_E_WRITEFAULT);
        offset += written;
    }
}
std::pair<ULONGLONG,std::string> readback(Device& device, const std::wstring& id) {
    ComPtr<IPortableDeviceResources> resources; check(device.content->Transfer(&resources), "Transfer resources");
    ComPtr<IStream> stream; DWORD optimal{}; check(resources->GetStream(id.c_str(), WPD_RESOURCE_DEFAULT, STGM_READ, &optimal, &stream), "Open read-back stream");
    std::vector<BYTE> buffer(bufferSize(optimal)); Hash hash; ULONGLONG total{};
    for (;;) {
        cancellation(); ULONG got{}; HRESULT hr = stream->Read(buffer.data(), (ULONG)buffer.size(), &got); check(hr, "Read-back");
        if (got > buffer.size()) throw Failure("Invalid read-back byte count", STG_E_READFAULT);
        if (got) { hash.add(buffer.data(), got); total += got; } if (!got) break;
    }
    return {total,hash.finish()};
}
#include "download.h"

void send(const Args& a, Device* session = nullptr, const std::wstring& sessionId = L"") {
    fs::path path = fs::absolute(a.required(L"--file"));
    std::wstring name = a.get(L"--name",path.filename().wstring()); filename(name);
    GUID selectedFormat = format(a.get(L"--format",L"generic"));
    auto parent = a.required(L"--parent"); auto selector = a.required(L"--device");
    File input(path); ULONGLONG size = input.size(); auto digest = hashfile(input);
    emit("{\"event\":\"plan\",\"dry_run\":"+std::string(a.dry?"true":"false")+",\"device_selector\":"+q(selector)+",\"parent\":"+q(parent)+",\"file\":"+q(path.wstring())+",\"name\":"+q(name)+",\"size\":"+std::to_string(size)+",\"sha256\":"+quote(digest)+",\"format\":"+q(guidtext(selectedFormat))+",\"content_type\":"+q(guidtext(WPD_CONTENT_TYPE_GENERIC_FILE))+",\"verify\":"+(a.verify?"true":"false")+"}", std::string(a.dry?"送信予定（ドライラン・端末に接続しません）":"送信予定")+"\n  ファイル: "+display(path.wstring())+"\n  送信名: "+display(name)+"\n  機器: "+display(selector)+" / 親ID: "+display(parent)+"\n  サイズ: "+std::to_string(size)+" バイト\n  形式: "+utf8(guidtext(selectedFormat))+"\n  SHA-256: "+digest);
    if (a.dry) return; // no COM initialization or device access
    std::unique_ptr<Apartment> apartment;
    std::unique_ptr<Device> ownedDevice;
    std::wstring id = sessionId;
    if (!session) { apartment = std::make_unique<Apartment>(); id = selectDevice(selector); ownedDevice = std::make_unique<Device>(id,true); session = ownedDevice.get(); }
    Device& device = *session;
    auto target = device.object(parent);
    if (target.type != WPD_CONTENT_TYPE_FOLDER && target.type != WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT) throw Failure("Parent must be a folder or storage functional object", E_INVALIDARG);
    for (const auto& child : device.children(parent)) {
        const auto& existingName = child.original.empty() ? child.name : child.original;
        if (CompareStringOrdinal(existingName.c_str(), -1, name.c_str(), -1, TRUE) == CSTR_EQUAL) throw Failure("Same-name object already exists; choose another name (no automatic deletion)", HRESULT_FROM_WIN32(ERROR_FILE_EXISTS));
    }
    auto values = create<IPortableDeviceValues>(CLSID_PortableDeviceValues);
    check(values->SetStringValue(WPD_OBJECT_PARENT_ID,parent.c_str()), "Set parent");
    check(values->SetStringValue(WPD_OBJECT_NAME,name.c_str()), "Set name");
    check(values->SetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME,name.c_str()), "Set filename");
    check(values->SetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE,size), "Set size");
    check(values->SetGuidValue(WPD_OBJECT_CONTENT_TYPE,WPD_CONTENT_TYPE_GENERIC_FILE), "Set content type");
    check(values->SetGuidValue(WPD_OBJECT_FORMAT,selectedFormat), "Set format");
    ComPtr<IStream> stream; DWORD optimal{};
    check(device.content->CreateObjectWithPropertiesAndData(values.Get(), &stream, &optimal, nullptr), "CreateObjectWithPropertiesAndData (format/parent may be unsupported)");
    bool committed = false, commitAttempted = false;
    try {
        ComPtr<IPortableDeviceDataStream> data; check(stream.As(&data), "Query data stream");
        std::vector<BYTE> buffer(bufferSize(optimal)); Hash transferred; ULONGLONG total{}; ULONGLONG lastProgress{};
        for (;;) {
            cancellation(); DWORD got = input.read(buffer.data(), (DWORD)buffer.size()); if (!got) break;
            if (total + got > size) throw Failure("Local file grew while sending");
            transferred.add(buffer.data(),got);
            writeAll(stream.Get(),buffer.data(),got);
            total += got;
            if (total-lastProgress >= 1024*1024 || total == size) { emit("{\"event\":\"progress\",\"bytes\":"+std::to_string(total)+",\"total\":"+std::to_string(size)+"}", "送信中: "+std::to_string(total)+" / "+std::to_string(size)+" バイト"); lastProgress = total; }
        }
        if (total != size || transferred.finish() != digest) throw Failure("Local content changed; transfer not committed");
        cancellation(); commitAttempted = true;
        check(stream->Commit(STGC_DEFAULT), "Commit MTP transfer (device state may be uncertain)"); committed = true;
        Memory objectID; HRESULT hr = data->GetObjectID(&objectID.value);
        if (FAILED(hr) || !objectID.value || !*objectID.value) {
            emit("{\"event\":\"committed\",\"device\":"+q(id)+",\"object_id\":null,\"size\":"+std::to_string(total)+",\"sha256\":"+quote(digest)+"}", "送信完了: "+std::to_string(total)+" バイト\n  SHA-256: "+digest + "\n  オブジェクトIDを取得できませんでした。");
            throw Failure("Commit succeeded but no object ID; file may already be present", FAILED(hr)?hr:E_FAIL);
        }
        std::wstring created = objectID.value;
        emit("{\"event\":\"committed\",\"device\":"+q(id)+",\"object_id\":"+q(created)+",\"size\":"+std::to_string(total)+",\"sha256\":"+quote(digest)+"}", "送信完了: "+std::to_string(total)+" バイト\n  SHA-256: "+digest + "\n  オブジェクトID: "+display(created));
        if (a.verify) {
            auto actual = readback(device,created);
            bool match = actual.first == size && actual.second == digest;
            emit("{\"event\":\"verified\",\"object_id\":"+q(created)+",\"match\":"+(match?"true":"false")+",\"size\":"+std::to_string(actual.first)+",\"sha256\":"+quote(actual.second)+"}", std::string("読み戻し照合: ")+(match?"一致":"不一致")+"\n  SHA-256: "+actual.second);
            if (!match) throw Failure("Read-back differs; committed file remains on device", HRESULT_FROM_WIN32(ERROR_CRC));
        }
    } catch (...) {
        if (commitAttempted && !committed) emit("{\"event\":\"commit_uncertain\",\"note\":\"Commit failed; file may already be present. Inspect before retrying\"}", "確定処理に失敗しました。端末の状態は不明です。再試行前に一覧を確認してください。");
        if (!committed) { HRESULT revert = stream->Revert(); emit("{\"event\":\"revert\",\"hresult\":"+quote(hexhr(revert))+"}", "取消を試みました: "+hexhr(revert)); }
        else emit("{\"event\":\"post_commit_error\",\"note\":\"File was committed; inspect before retrying\"}", "確定後の処理に失敗しました。転送済みファイルは端末に残っています。");
        throw;
    }
}
void sendCEScript(const Args& a) {
    auto selector = a.required(L"--device"); a.required(L"--parent");
    auto executable = a.required(L"--exe"); auto script = a.required(L"--script");
    auto executableName = a.get(L"--name",L"CodexProbe.exe"); filename(executableName);
    // Check both sources before staging either of them.
    { File file(executable); if (!file.size()) throw Failure("Empty CE executable", E_INVALIDARG); }
    { File file(script); if (!file.size()) throw Failure("Empty CEScript", E_INVALIDARG); }
    Args exeArgs = a; exeArgs.values[L"--file"] = executable; exeArgs.values[L"--name"] = executableName; exeArgs.values[L"--format"] = L"firmware";
    Args scriptArgs = a; scriptArgs.values[L"--file"] = script; scriptArgs.values[L"--name"] = L"CEScript"; scriptArgs.values[L"--format"] = L"firmware";
    if (a.dry) {
        send(exeArgs); send(scriptArgs);
        emit("{\"event\":\"firmware_finalize_plan\",\"opcode\":37380,\"dry_run\":true,\"may_reboot_device\":true}",
             "最終処理の予定: 両ファイル送信後に専用操作0x9204を発行。配送経路によって再起動します（ドライランのため実行しません）。");
        return;
    }
    Apartment apartment; auto id = selectDevice(selector);
    std::wstring lower = id; std::transform(lower.begin(),lower.end(),lower.begin(),[](wchar_t c){return (wchar_t)towlower(c);});
    if (lower.find(L"vid_0930&pid_001d") == std::wstring::npos) throw Failure("send-cescript is restricted to gigabeat T VID0930/PID001D", E_INVALIDARG);
    Device device(id,true);
    send(exeArgs,&device,id); send(scriptArgs,&device,id);
    auto command = create<IPortableDeviceValues>(CLSID_PortableDeviceValues);
    auto parameters = create<IPortableDevicePropVariantCollection>(CLSID_PortableDevicePropVariantCollection);
    auto key = WPD_COMMAND_MTP_EXT_EXECUTE_COMMAND_WITHOUT_DATA_PHASE;
    check(command->SetGuidValue(WPD_PROPERTY_COMMON_COMMAND_CATEGORY,key.fmtid), "Set vendor command category");
    check(command->SetUnsignedIntegerValue(WPD_PROPERTY_COMMON_COMMAND_ID,key.pid), "Set vendor command ID");
    check(command->SetUnsignedIntegerValue(WPD_PROPERTY_MTP_EXT_OPERATION_CODE,0x9204), "Set firmware finalize opcode");
    check(command->SetIPortableDevicePropVariantCollectionValue(WPD_PROPERTY_MTP_EXT_OPERATION_PARAMS,parameters.Get()), "Set empty vendor parameters");
    emit("{\"event\":\"firmware_finalize_started\",\"opcode\":37380,\"may_reboot_device\":true}",
         "2ファイルの転送を確定済み。専用操作0x9204を発行します（配送経路によって端末が再起動する場合があります）。");
    ComPtr<IPortableDeviceValues> result;
    HRESULT hr = device.portable->SendCommand(0,command.Get(),&result);
    if (FAILED(hr)) {
        emit("{\"event\":\"firmware_finalize_uncertain\",\"hresult\":"+quote(hexhr(hr))+"}",
             "確定操作の応答を取得できませんでした: "+hexhr(hr)+"\n再起動による切断の可能性があります。配送・実行成功は端末の表示で確認してください。");
        throw Failure("Firmware finalize response unavailable; do not blindly retry",hr);
    }
    if (!result) throw Failure("Missing firmware finalize result");
    HRESULT commandHR{}; check(result->GetErrorValue(WPD_PROPERTY_COMMON_HRESULT,&commandHR), "Get vendor command HRESULT");
    check(commandHR,"Firmware finalize driver result (device may have rebooted)");
    DWORD response{}; check(result->GetUnsignedIntegerValue(WPD_PROPERTY_MTP_EXT_RESPONSE_CODE,&response), "Get MTP finalize response");
    emit("{\"event\":\"firmware_finalize_response\",\"response_code\":"+std::to_string(response)+"}",
         "確定操作のMTP応答: "+hexhr((HRESULT)response)+"\nこの応答だけでは配送・実行成功を判定できません。起動時の端末表示で確認してください。");
    if (response != 0x2001) throw Failure("Firmware finalize MTP error; reboot may have occurred",E_FAIL);
}
void help() {
    std::cout << "Gigabeat MTP Sender 1.1（Windows用）\n\n"
        "  mtp-send devices [--log FILE]\n"
        "  mtp-send ls --device INDEX|PNP_ID [--parent OBJECT_ID] [--log FILE]\n"
        "  mtp-send inspect --device INDEX|PNP_ID --object OBJECT_ID [--log FILE]\n"
        "  mtp-send scan --device INDEX|PNP_ID (--from HEX [--to HEX] | --prefix HEX [--count N])\n"
        "      [--name SUBSTRING] [--dry-run] [--log FILE]\n"
        "  mtp-send tree --device INDEX|PNP_ID [--parent OBJECT_ID] [--depth N] [--limit N]\n"
        "      [--name SUBSTRING] [--dry-run] [--log FILE]\n"
        "  mtp-send send --device INDEX|PNP_ID --parent OBJECT_ID --file FILE\n"
        "      [--name NAME] [--format generic|firmware|0xNNNN|{GUID}]\n"
        "      [--dry-run] [--verify] [--log FILE]\n"
        "  mtp-send download --device INDEX|PNP_ID --object OBJECT_ID --output FILE\n\n"
        "scan: 端末が公開しないオブジェクトIDも含めて問い合わせる\n"
        "tree: 子オブジェクトを深さ優先でたどる\n"
        "  mtp-send send-cescript --device INDEX|PNP_ID --parent OBJECT_ID\n"
        "      --exe FILE --script FILE [--name EXE_NAME] [--dry-run] [--verify] [--log FILE]\n"
        "      ※T専用: EXE→CEScriptを同じセッションで送り、0x9204を発行します。\n"
        "        配送経路によって自動再起動の有無が異なります。\n\n"
        "devices: 接続機器 / ls: ファイル一覧 / inspect: 詳細\n"
        "send: PC→端末 / download: 端末→PC（既存ファイルは上書きしません）\n"
        "通常は日本語表示。--json を付けると機械向けJSON Linesを出力します。\n"
        "--log FILE は表示形式に関わらずJSON Linesを追記します。\n"
        "既定形式: generic (0x3000)、Firmware: 0xB802。\n"
        "lsの起点はDEVICE。送信先や取得元には一覧のIDを指定します。\n"
        "--dry-run はローカル検査のみで、端末に接続しません。\n";
}
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8); SetConsoleCtrlHandler(consoleHandler,TRUE);
    for (int i=2;i<argc;++i) if (std::wstring(argv[i]) == L"--json") jsonOutput = true;
    try {
        Args a = parse(argc,argv);
        auto log = a.get(L"--log");
        if (!log.empty() && (a.command == L"send" || a.command == L"send-cescript")) {
            std::vector<fs::path> inputs;
            if (a.command == L"send") inputs.emplace_back(a.required(L"--file"));
            else { inputs.emplace_back(a.required(L"--exe")); inputs.emplace_back(a.required(L"--script")); }
            for (const auto& input : inputs) if (fs::exists(input) && fs::exists(fs::path(log)) && fs::equivalent(input,fs::path(log)))
                throw Failure("Log file must not be the input file", E_INVALIDARG);
        }
        if (a.command == L"download") {
            a.required(L"--device"); a.required(L"--object"); auto output = a.required(L"--output");
            auto outputPath = fs::absolute(fs::path(output)).lexically_normal().wstring();
            auto logPath = log.empty()?L"":fs::absolute(fs::path(log)).lexically_normal().wstring();
            if (!log.empty() && (CompareStringOrdinal(logPath.c_str(),-1,outputPath.c_str(),-1,TRUE) == CSTR_EQUAL ||
                (fs::exists(output) && fs::exists(log) && fs::equivalent(output,log))))
                throw Failure("Log file must not be the download output", E_INVALIDARG);
            downloadDestination(output); // fail locally before opening a log or contacting a device
        }
        if (!log.empty()) { logfile.open(fs::path(log),std::ios::app|std::ios::binary); if (!logfile) throw Failure("Cannot open log file"); }
        if (a.command == L"help") { help(); return 0; }
        if (a.command == L"send") { send(a); return 0; }
        if (a.command == L"send-cescript") { sendCEScript(a); return 0; }
        if (a.command == L"download") { download(a); return 0; }
        if (a.command != L"devices") a.required(L"--device");
        if (a.command == L"inspect") a.required(L"--object");
        if (a.dry && (a.command == L"scan" || a.command == L"tree")) {
            // A dry run must not enumerate or open a device session.
            if (a.command == L"scan") scanHandles(a, nullptr); else treeObjects(a, nullptr);
            return 0;
        }
        Apartment apartment;
        if (a.command == L"devices") {
            auto all = devices(); std::string json = "{\"event\":\"devices\",\"devices\":[";
            for (size_t i = 0; i < all.size(); ++i) { if (i) json += ','; json += "{\"index\":"+std::to_string(i)+",\"id\":"+q(all[i].id)+",\"name\":"+q(all[i].name)+"}"; }
            std::string human = "接続機器: "+std::to_string(all.size())+" 台";
            for (size_t i=0;i<all.size();++i) human += "\n\n["+std::to_string(i)+"] "+display(all[i].name)+"\n  ID: "+display(all[i].id);
            emit(json+"]}",human); return 0;
        }
        auto id = selectDevice(a.required(L"--device")); Device device(id,false);
        if (a.command == L"inspect") {
            auto object = device.object(a.required(L"--object"));
            emit("{\"event\":\"object\",\"object\":"+objectjson(object)+"}",objecthuman(object,true));
        }
        else if (a.command == L"scan") scanHandles(a, &device);
        else if (a.command == L"tree") treeObjects(a, &device);
        else {
            auto parent = a.get(L"--parent",L"DEVICE"); device.object(parent); auto children = device.children(parent);
            std::string json = "{\"event\":\"objects\",\"device\":"+q(id)+",\"parent\":"+q(parent)+",\"objects\":[";
            std::string human = "ファイル一覧（親ID: "+display(parent)+"）: "+std::to_string(children.size())+" 件";
            for (size_t i=0;i<children.size();++i) { if (i) json+=','; json+=objectjson(children[i]); human += "\n\n"+objecthuman(children[i]); }
            emit(json+"]}",human);
        }
        return 0;
    } catch (const Failure& e) {
        emit("{\"event\":\"error\",\"message\":"+quote(e.what())+",\"hresult\":"+quote(hexhr(e.code))+"}", "エラー: "+std::string(e.what())+"\n  HRESULT: "+hexhr(e.code));
        return e.code == E_INVALIDARG ? 2 : 1;
    } catch (const std::exception& e) { emit("{\"event\":\"error\",\"message\":"+quote(e.what())+"}", "エラー: "+std::string(e.what())); return 1; }
}
