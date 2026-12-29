// Run from an x86 MSVC developer prompt:
// cl /nologo /EHsc /std:c++17 tests\StorageExpansionTest.cpp /Fe:StorageExpansionTest.exe
// Memory writes and detour installation are recorded, never applied to a game.
#include <cassert>
#include <map>
#include "../ezorsia/HpMpAlert.cpp"

namespace {
std::map<DWORD, unsigned char> patches;
unsigned int writeCount = 0;
unsigned int nativePackets = 0;

void __fastcall NativeProcessPacket(void*, void*, CInPacket*) {
    ++nativePackets;
}

void AssertLimit(unsigned char limit) {
    for (DWORD address : {0x0046C5F7, 0x00470935, 0x004B16D7, 0x004BA582, 0x004BA597}) {
        assert(patches.at(address) == limit);
    }
}

void AssertInventoryLimit(unsigned char limit) {
    assert(IsInventory120Enabled() == (limit == 120));
    for (DWORD address : {0x0081DF76, 0x0081E024, 0x0081D348, 0x004B1630, 0x004B1658,
                          0x004B1680, 0x004B16A5, 0x0046C2DF, 0x00470916, 0x0047AA71,
                          0x004BA58E, 0x004B1353, 0x008F1B9A}) {
        assert(patches.at(address) == limit);
    }
    assert(patches.at(0x0081DBD1) == limit + 1);
    assert(patches.at(0x0046C411) == limit - 4);
    assert(patches.at(0x0046C4C7) == limit - 8);
    for (DWORD address : {0x0081C4CE, 0x0081E579, 0x0081CF04}) {
        unsigned int value = 0;
        for (DWORD i = 0; i < 4; ++i) value |= static_cast<unsigned int>(patches.at(address + i)) << (8 * i);
        const unsigned int original = address == 0x0081CF04 ? 495 : 428;
        assert(value == original + (limit == 120 ? 149 : 0));
    }
}

int PriceFromHook(int currentSlots) {
    constexpr size_t trunkCountIndex = 0x48C / sizeof(int);
    int shop[trunkCountIndex + 1]{};
    shop[trunkCountIndex] = currentSlots;
    int price;
    int balance;
    __asm {
        push edi // The game's call site expects EDI to change; the test caller does not.
        lea esi, shop
        mov eax, 7777
        call StorageExpansionPriceHook
        mov price, edi
        mov balance, eax
        pop edi
    }
    assert(balance == 7777);
    return price;
}

int PriceFromTooltipHook(int currentSlots) {
    int price;
    int format;
    int slots;
    DWORD stackBefore;
    DWORD stackAfter;
    __asm {
        push edi
        mov stackBefore, esp
        mov edi, currentSlots
        mov eax, 7777
        call StorageExpansionTooltipPriceHook
        pop price
        mov stackAfter, esp
        mov format, eax
        mov slots, edi
        pop edi
    }
    assert(stackBefore == stackAfter);
    assert(format == 7777);
    assert(slots == currentSlots);
    return price;
}

void AssertPriceHookInstalled(DWORD address, void (__cdecl* hook)()) {
    assert(patches.at(address) == 0xE8);
    DWORD displacement = 0;
    for (DWORD i = 0; i < sizeof(displacement); ++i) {
        displacement |= static_cast<DWORD>(patches.at(address + 1 + i)) << (i * 8);
    }
    assert(address + 5 + displacement == reinterpret_cast<DWORD>(hook));
}

void AssertPriceInstructionRestored(DWORD address, unsigned char opcode) {
    const unsigned char originalInstruction[] = {opcode, 0xA0, 0x0F, 0x00, 0x00};
    for (DWORD i = 0; i < sizeof(originalInstruction); ++i) {
        assert(patches.at(address + i) == originalInstruction[i]);
    }
}
}

void Memory::WriteByte(DWORD address, unsigned char value) {
    patches[address] = value;
    ++writeCount;
}

void Memory::WriteByteArray(DWORD address, unsigned char* values, int count) {
    for (int i = 0; i < count; ++i) {
        WriteByte(address + i, values[i]);
    }
}

void Memory::WriteInt(DWORD address, unsigned int value) {
    assert(address == 0x0081C4CE || address == 0x0081E579 || address == 0x0081CF04);
    for (DWORD i = 0; i < 4; ++i) WriteByte(address + i, static_cast<unsigned char>(value >> (8 * i)));
}

bool Memory::SetHook(bool, void**, void*) {
    return true;
}

int main() {
    const int priceCases[][2] = {{4, 4000}, {44, 4000}, {45, 5000}, {48, 5000}, {52, 6000}, {120, 23000}};
    for (const auto& [slots, expectedPrice] : priceCases) {
        assert(PriceFromHook(slots) == expectedPrice);
        assert(PriceFromTooltipHook(slots) == expectedPrice);
    }

    HookHpMpAlertRecv(true);
    assert(!IsInventory120Enabled());
    AssertLimit(48);
    assert(patches.at(0x0047AB5D) == 124);
    AssertPriceHookInstalled(0x0046C59B, &StorageExpansionPriceHook);
    AssertPriceHookInstalled(0x004B143F, &StorageExpansionTooltipPriceHook);
    s_ProcessPacket = NativeProcessPacket;

    unsigned char data[] = {0, 0, 0, 0, 0x01, 0x10, 124};
    CInPacket packet{};
    packet.Data = data;
    packet.Size = sizeof(data);
    packet.RawSeq = 0xFFFF;
    packet.DataLen = sizeof(data) - 4;
    packet.Offset = 4;

    for (unsigned char limit : {4, 48, 96, 124}) {
        data[6] = limit;
        ProcessPacket_Hook(nullptr, nullptr, &packet);
        AssertLimit(limit);
        assert(patches.at(0x0047AB5D) == 124);
        assert(nativePackets == 0);
    }

    const unsigned int previousWrites = writeCount;
    for (unsigned char invalid : {0, 3, 125, 128, 255}) {
        data[6] = invalid;
        ProcessPacket_Hook(nullptr, nullptr, &packet);
        AssertLimit(124);
        assert(writeCount == previousWrites);
    }
    data[6] = 124;
    ProcessPacket_Hook(nullptr, nullptr, &packet);
    assert(writeCount == previousWrites);

    packet.Size = 6; // A high sequence number must not inflate this 16-bit length.
    data[6] = 48; // Outside the declared packet: this value must not be applied.
    ProcessPacket_Hook(nullptr, nullptr, &packet);
    assert(nativePackets == 0);
    assert(writeCount == previousWrites);

    packet.Size = sizeof(data);
    data[4] = 0x03; // Unrelated opcodes must still reach the original dispatcher.
    ProcessPacket_Hook(nullptr, nullptr, &packet);
    assert(nativePackets == 1);

    // A partial opcode must not be mistaken for the custom configuration opcode.
    packet.Size = 5;
    data[4] = 0x01;
    ProcessPacket_Hook(nullptr, nullptr, &packet);
    assert(nativePackets == 2);
    assert(writeCount == previousWrites);

    data[4] = 0x02;
    data[6] = 120;
    packet.Size = 6;
    ProcessPacket_Hook(nullptr, nullptr, &packet);
    assert(writeCount == previousWrites);
    packet.Size = sizeof(data);
    for (unsigned char invalid : {0, 95, 96, 97, 119, 121, 255}) {
        data[6] = invalid;
        ProcessPacket_Hook(nullptr, nullptr, &packet);
        assert(writeCount == previousWrites);
    }
    for (unsigned char limit : {120, 96, 120}) {
        data[6] = limit;
        ProcessPacket_Hook(nullptr, nullptr, &packet);
        AssertInventoryLimit(limit);
        AssertLimit(124);
        const auto writes = writeCount;
        ProcessPacket_Hook(nullptr, nullptr, &packet);
        assert(writeCount == writes);
        assert(nativePackets == 2);
    }
    HookHpMpAlertRecv(false);
    AssertInventoryLimit(96);
    AssertLimit(48);
    assert(patches.at(0x0047AB5D) == 48);
    AssertPriceInstructionRestored(0x0046C59B, 0xBF);
    AssertPriceInstructionRestored(0x004B143F, 0x68);
    std::cout << "Inventory and storage expansion client checks passed\n";
    return 0;
}
