#include "stdafx.h"
#include "Memory.h"
#include "detours.h"

bool Memory::SetHook(bool attach, void** ptrTarget, void* ptrDetour)
{
    if (DetourTransactionBegin() != NO_ERROR)
        return false;

    auto change = attach ? DetourAttach : DetourDetach;
    if (DetourUpdateThread(GetCurrentThread()) != NO_ERROR || change(ptrTarget, ptrDetour) != NO_ERROR) {
        DetourTransactionAbort();
        return false;
    }
    return DetourTransactionCommit() == NO_ERROR;
}

// GMS083 maps .text, .rdata and .rsrc without write access. Protect the whole
// instruction range before the first write, including jumps with NOP padding.
template<typename Write>
static void WriteProtected(DWORD address, size_t size, Write write)
{
    auto dest = reinterpret_cast<unsigned char*>(address);
    DWORD oldProtect;
    if (!VirtualProtect(dest, size, PAGE_EXECUTE_READWRITE, &oldProtect))
        throw std::system_error(GetLastError(), std::system_category(), "VirtualProtect");
    write(dest);
    DWORD unused;
    if (!VirtualProtect(dest, size, oldProtect, &unused))
        throw std::system_error(GetLastError(), std::system_category(), "VirtualProtect restore");
}

static void WriteBytes(DWORD address, const void* source, size_t size)
{
    WriteProtected(address, size, [=](unsigned char* dest) { memcpy(dest, source, size); });
}

void Memory::FillBytes(DWORD address, unsigned char value, int count)
{
    if (count > 0)
        WriteProtected(address, count, [=](unsigned char* dest) { memset(dest, value, count); });
}

void Memory::WriteString(DWORD address, const char* text)
{
    WriteBytes(address, text, strlen(text));
}

void Memory::WriteByte(DWORD address, unsigned char value)
{
    WriteBytes(address, &value, sizeof(value));
}

void Memory::WriteShort(DWORD address, unsigned short value)
{
    WriteBytes(address, &value, sizeof(value));
}

void Memory::WriteInt(DWORD address, unsigned int value)
{
    WriteBytes(address, &value, sizeof(value));
}

void Memory::WriteDouble(DWORD address, double value)
{
    WriteBytes(address, &value, sizeof(value));
}

void Memory::WriteByteArray(DWORD address, unsigned char* bytes, int size)
{
    WriteBytes(address, bytes, size);
}

void Memory::CodeCave(void* target, DWORD address, int length)
{
    const DWORD displacement = reinterpret_cast<DWORD>(target) - address - 5;
    WriteProtected(address, length, [=](unsigned char* dest) {
        dest[0] = 0xE9;
        memcpy(dest + 1, &displacement, sizeof(displacement));
        if (length > 5) memset(dest + 5, 0x90, length - 5);
    });
}
