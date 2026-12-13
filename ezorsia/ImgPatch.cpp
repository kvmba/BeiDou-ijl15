#include "stdafx.h"
#include "ImgPatch.h"
#include <ole2.h>
#include <wrl/client.h>

namespace {
using Microsoft::WRL::ComPtr;
using PcCreateObject = HRESULT(__cdecl*)(const wchar_t*, REFIID, void**, IUnknown*);
using Mount = HRESULT(__stdcall*)(void*, BSTR, IUnknown*, LONG);
using GetLocalObject = HRESULT(__stdcall*)(IUnknown*, UINT, const wchar_t*, UINT*, VARIANT*);

// GMS083 NameSpace.dll: IWzNameSpace lookup at +0x24, IWzFileSystem::Init at +0x34.
struct FileSystemVTable {
    void* inherited[9];
    GetLocalObject getLocalObject;
    void* fileMethods[3];
    HRESULT(__stdcall* init)(IUnknown*, BSTR);
};

constexpr IID kFileSystemId = { 0x352d8655, 0x51e4, 0x4668, { 0x8c, 0xe4, 0x08, 0x66, 0xe2, 0xb6, 0xa5, 0xb5 } };
GetLocalObject fileLookup;

bool IsImgPath(const wchar_t* path) {
    for (auto dot = path ? wcschr(path, L'.') : nullptr; dot; dot = wcschr(dot + 1, L'.')) {
        if (_wcsnicmp(dot, L".img", 4) == 0 && (!dot[4] || dot[4] == L'/')) return true;
    }
    return false;
}

HRESULT __stdcall LookupPatch(IUnknown* self, UINT mode, const wchar_t* path, UINT* consumed, VARIANT* result) {
    // Returning a partial folder here would hide the original folder's other IMGs.
    // 0/1: item/property, 2: enumeration, 3: parent namespace.
    if (mode == 2 || (mode < 2 && !IsImgPath(path))) return STG_E_FILENOTFOUND;
    return fileLookup(self, mode, path, consumed, result);
}
}

HRESULT MountImgPatch(void* root) {
    constexpr wchar_t folder[] = L"Patch";
    wchar_t path[MAX_PATH + _countof(folder)];
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!length) return HRESULT_FROM_WIN32(GetLastError());
    if (length == MAX_PATH) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);

    // Resolve relative to the client executable even when launched from another directory.
    auto filename = path;
    for (auto p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') {
            *p = L'/';
            filename = p + 1;
        }
    }
    wmemcpy(filename, folder, _countof(folder));
    const DWORD attributes = GetFileAttributesW(path);
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) return S_FALSE;

    const auto createObject = *reinterpret_cast<PcCreateObject*>(0x00BF0CC0);
    ComPtr<IUnknown> patch;
    HRESULT hr = createObject(L"NameSpace#FileSystem", kFileSystemId,
        reinterpret_cast<void**>(patch.GetAddressOf()), nullptr);
    if (FAILED(hr)) return hr;

    auto& table = *reinterpret_cast<FileSystemVTable**>(patch.Get());
    BSTR directory = SysAllocString(path);
    if (!directory) return E_OUTOFMEMORY;
    hr = table->init(patch.Get(), directory);
    SysFreeString(directory);
    if (FAILED(hr)) return hr;

    // Keep Data's original file-system methods intact. Mount retains the patch instance.
    static FileSystemVTable patchTable;
    patchTable = *table;
    fileLookup = table->getLocalObject;
    patchTable.getLocalObject = LookupPatch;
    table = &patchTable;

    // Equal priorities are searched in insertion order; Data is mounted later.
    const auto mount = reinterpret_cast<Mount>((*static_cast<void***>(root))[6]);
    return mount(root, nullptr, patch.Get(), 0);
}
