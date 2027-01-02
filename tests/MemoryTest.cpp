// x86 MSVC: cl /nologo /EHsc /O2 tests\MemoryTest.cpp ezorsia\Memory.cpp detours\detours.lib
#include "../ezorsia/stdafx.h"
#include <cassert>
#include <cstring>

using Method = int(__stdcall*)();
static Method original;
static int __stdcall First() { return 1; }
static int __stdcall Second() { return 2; }
static int __stdcall Hook() { return original() + 10; }

int main() {
    auto page = static_cast<BYTE*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    assert(page);
    auto table = reinterpret_cast<DWORD*>(page);
    table[0] = table[1] = reinterpret_cast<DWORD>(First);
    table[2] = reinterpret_cast<DWORD>(Second);
    DWORD old;
    assert(VirtualProtect(page, 4096, PAGE_READONLY, &old));

    DWORD *shared = table, *sameMethod = table + 1, *other = table + 2;
    assert(Memory::HookSharedMethod(&table, 0, original, Hook));
    assert(Memory::HookSharedMethod(&shared, 0, original, Hook));
    assert(Memory::HookSharedMethod(&sameMethod, 0, original, Hook));
    assert(!Memory::HookSharedMethod(&other, 0, original, Hook));
    assert(original == First && reinterpret_cast<Method>(*shared)() == 11);
    assert(*sameMethod == *shared && reinterpret_cast<Method>(*other)() == 2);

    DWORD site = reinterpret_cast<DWORD>(page + 16);
    Memory::CodeCave(page, site, 7);
    const BYTE jump[] = {0xE9, 0xEB, 0xFF, 0xFF, 0xFF, 0x90, 0x90};
    assert(memcmp(page + 16, jump, sizeof(jump)) == 0 && page[23] == 0);
    MEMORY_BASIC_INFORMATION info;
    assert(VirtualQuery(page, &info, sizeof(info)) == sizeof(info) && info.Protect == PAGE_READONLY);

    assert(VirtualFree(page, 4096, MEM_DECOMMIT));
    try {
        Memory::CodeCave(page, site, 7);
        assert(false);
    } catch (const std::system_error& error) {
        assert(error.code().value() != 0);
    }
    assert(VirtualFree(page, 0, MEM_RELEASE));
}
