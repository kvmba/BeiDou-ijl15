#include "stdafx.h"
#include "HpMpAlert.h"
#include <cstddef>
#include <cstring>
namespace {
constexpr DWORD kSaveGlobalAddr = 0x0049C8E7;
constexpr DWORD kUIStatusBarPtr = 0x00BEBF9C;
constexpr DWORD kHpAlertOffset = 0x80;
constexpr DWORD kMpAlertOffset = 0x84;
constexpr DWORD kClientSocketPtr = 0x00BE7914;
constexpr DWORD kProcessPacketAddr = 0x004965F1;
constexpr WORD kOpcodeSetHpMpAlert = 0x1000;
constexpr WORD kOpcodeStorageSlotLimit = 0x1001;
constexpr WORD kOpcodeInventorySlotLimit = 0x1002;
constexpr unsigned char kMaxStorageSlots = 124;
static unsigned char s_storageSlotLimit = 0;
constexpr unsigned char kDefaultInventorySlots = 96;
constexpr unsigned char kExpandedInventorySlots = 120;
static unsigned char s_inventorySlotLimit = kDefaultInventorySlots;

#ifdef _M_IX86
constexpr DWORD kStoragePriceInstruction = 0x0046C59B;        // mov edi, 4000
constexpr DWORD kStorageTooltipPriceInstruction = 0x004B143F; // push 4000

static int __cdecl GetStorageExpansionPrice(int currentSlots) {
    constexpr int slotsPerPurchase = 4;
    constexpr int basePriceSlotLimit = 48;
    const int extraSlots = currentSlots + slotsPerPurchase - basePriceSlotLimit;
    const int extraSteps = extraSlots > 0 ? (extraSlots + slotsPerPurchase - 1) / slotsPerPurchase : 0;
    return 4000 + extraSteps * 1000;
}

// ESI is CCashShop*, and EAX already holds the first balance. The original
// balance checks and confirmation message both use the price in EDI.
static __declspec(naked) void StorageExpansionPriceHook() {
    __asm {
        push eax
        push ecx
        push edx
        push dword ptr [esi + 48Ch] // CCashShop::m_nTrunkCount
        call GetStorageExpansionPrice
        add esp, 4
        mov edi, eax
        pop edx
        pop ecx
        pop eax
        ret
    }
}

// OnChildNotify has the current slot count in EDI and the format string in EAX.
// Return with the price on the stack, just as the replaced push did.
static __declspec(naked) void StorageExpansionTooltipPriceHook() {
    __asm {
        push dword ptr [esp] // Copy the return address before reusing its slot.
        push eax
        push ecx
        push edx
        pushfd
        push edi
        call GetStorageExpansionPrice
        add esp, 4
        popfd
        mov [esp + 16], eax // Original return slot becomes the price argument.
        pop edx
        pop ecx
        pop eax
        ret
    }
}

static void PatchStoragePriceInstruction(DWORD address, unsigned char originalOpcode,
                                         void (__cdecl* hook)(), bool enable) {
    unsigned char instruction[] = {originalOpcode, 0xA0, 0x0F, 0x00, 0x00};
    if (enable) {
        instruction[0] = 0xE8; // call rel32, exactly the size of the original instruction
        const DWORD displacement = reinterpret_cast<DWORD>(hook) - (address + sizeof(instruction));
        std::memcpy(instruction + 1, &displacement, sizeof(displacement));
    }
    Memory::WriteByteArray(address, instruction, sizeof(instruction));
}
#endif

static void ApplyStorageSlotLimit(unsigned char limit) {
    if (limit < 4 || limit > kMaxStorageSlots || limit == s_storageSlotLimit) {
        return;
    }
    // GMS083 comparison immediates; keep the original instructions and branches.
    const DWORD addresses[] = {
        0x0046C5F7, // CCashShop::OnIncTrunkCount
        0x00470935, // CCashShop::OnBuySlotInc
        0x004B16D7, // CCSWnd_Inventory::EnableExTrunkButton
        0x004BA582, // Unknown capacity must remain unpurchasable.
        0x004BA597  // CCSWnd_List::ResetSlotIncComm
    };
    for (DWORD address : addresses) {
        Memory::WriteByte(address, limit);
    }
    FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
    s_storageSlotLimit = limit;
}

// The host sends this before SET_FIELD, including when returning to four groups.
static void ApplyInventorySlotLimit(unsigned char limit) {
    if (limit == s_inventorySlotLimit || (limit != kDefaultInventorySlots && limit != kExpandedInventorySlots)) {
        return;
    }
    const int extraWidth = limit == kExpandedInventorySlots ? 149 : 0;
    Memory::WriteInt(0x0081C4CE, 428 + extraWidth); // CUIItem constructor: width and close button
    Memory::WriteInt(0x0081E579, 428 + extraWidth); // Toggle
    Memory::WriteInt(0x0081CF04, 495 + extraWidth); // BtCashshop
    Memory::WriteByte(0x0081DBD1, limit + 1);      // exclusive hit-test bound
    constexpr DWORD limits[] = {
        0x0081DF76, 0x0081E024, 0x0081D348,             // locked slots and OnTabChanged
        0x004B1630, 0x004B1658, 0x004B1680, 0x004B16A5, // EnableExButton
        0x0046C2DF, 0x00470916, 0x0047AA71, 0x004BA58E, // purchases and responses
        0x004B1353, 0x008F1B9A                          // button and commodity tooltips
    };
    for (DWORD address : limits) {
        Memory::WriteByte(address, limit);
    }
    Memory::WriteByte(0x0046C411, limit - 4); // job advancement warnings
    Memory::WriteByte(0x0046C4C7, limit - 8);
    FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
    s_inventorySlotLimit = limit;
}

struct COutPacket {
    int Loopback;
    union {
        unsigned char* Data;
        void* Unk;
        unsigned short* Header;
    };
    unsigned long Size;
    unsigned int Offset;
    int EncryptedByShanda;
};
struct CInPacket {
    int Loopback;
    int State;
    void* Data;
    unsigned short Size;
    unsigned short RawSeq;
    unsigned short DataLen;
    unsigned short Unknown;
    unsigned int Offset;
};
static_assert(sizeof(CInPacket) == 0x18 && offsetof(CInPacket, Size) == 0x0C
    && offsetof(CInPacket, Offset) == 0x14, "CInPacket must match the GMS083 x86 layout");
using SendPacket_t = void(__fastcall*)(void* pThis, void* edx, COutPacket* packet);
static SendPacket_t g_SendPacket = reinterpret_cast<SendPacket_t>(0x0049637B);
static bool TryReadDword(DWORD address, DWORD& out) {
    __try {
        out = *reinterpret_cast<DWORD*>(address);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0;
        return false;
    }
}
static unsigned char ClampAlert(int value) {
    if (value < 0) return 0;
    if (value > 20) return 20;
    return static_cast<unsigned char>(value);
}
static void SendHpMpAlertFromStatusBar() {
    DWORD statusBar = 0;
    if (!TryReadDword(kUIStatusBarPtr, statusBar) || statusBar == 0) {
        return;
    }
    DWORD hpRaw = 0;
    DWORD mpRaw = 0;
    if (!TryReadDword(statusBar + kHpAlertOffset, hpRaw)) {
        return;
    }
    if (!TryReadDword(statusBar + kMpAlertOffset, mpRaw)) {
        return;
    }
    const unsigned char hpAlert = ClampAlert(static_cast<int>(hpRaw));
    const unsigned char mpAlert = ClampAlert(static_cast<int>(mpRaw));
    DWORD socketPtr = 0;
    if (!TryReadDword(kClientSocketPtr, socketPtr) || socketPtr == 0) {
        return;
    }
    unsigned char payload[4] = {
        static_cast<unsigned char>(kOpcodeSetHpMpAlert & 0xFF),
        static_cast<unsigned char>((kOpcodeSetHpMpAlert >> 8) & 0xFF),
        hpAlert,
        mpAlert
    };
    COutPacket packet{};
    packet.Loopback = 0;
    packet.Data = payload;
    packet.Size = sizeof(payload);
    packet.Offset = 0;
    packet.EncryptedByShanda = 0;
    g_SendPacket(reinterpret_cast<void*>(socketPtr), nullptr, &packet);
}
static void ApplyHpMpAlertToStatusBar(unsigned char hpAlert, unsigned char mpAlert) {
    DWORD statusBar = 0;
    if (!TryReadDword(kUIStatusBarPtr, statusBar) || statusBar == 0) {
        return;
    }
    Memory::WriteInt(statusBar + kHpAlertOffset, hpAlert);
    Memory::WriteInt(statusBar + kMpAlertOffset, mpAlert);
}
static void HandleHpMpAlertPacket(CInPacket* packet) {
    if (packet == nullptr) {
        return;
    }
    __try {
        if (packet->Data == nullptr || packet->Size < 8) {
            return;
        }
        const unsigned char* data = reinterpret_cast<const unsigned char*>(packet->Data);
        const unsigned short opcode = *reinterpret_cast<const unsigned short*>(data + 4);
        if (opcode != kOpcodeSetHpMpAlert) {
            return;
        }
        // First two bytes are HP/MP alert thresholds; append more settings after if needed.
        const unsigned char hpAlert = ClampAlert(static_cast<int>(data[6]));
        const unsigned char mpAlert = ClampAlert(static_cast<int>(data[7]));
        ApplyHpMpAlertToStatusBar(hpAlert, mpAlert);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
}
using SaveGlobal_t = void(__fastcall*)(void* pThis, void* edx);
static SaveGlobal_t s_SaveGlobal = reinterpret_cast<SaveGlobal_t>(kSaveGlobalAddr);
static void __fastcall SaveGlobal_Hook(void* pThis, void* edx) {
    s_SaveGlobal(pThis, edx);
    SendHpMpAlertFromStatusBar();
}
using ProcessPacket_t = void(__fastcall*)(void* pThis, void* edx, CInPacket* packet);
static ProcessPacket_t s_ProcessPacket = reinterpret_cast<ProcessPacket_t>(kProcessPacketAddr);
static void __fastcall ProcessPacket_Hook(void* pThis, void* edx, CInPacket* packet) {
    if (packet->Data != nullptr && packet->Size >= 6) {
        const auto* data = static_cast<const unsigned char*>(packet->Data);
        const WORD opcode = *reinterpret_cast<const WORD*>(data + 4);
        if (opcode == kOpcodeInventorySlotLimit) {
            if (packet->Size == 7) {
                ApplyInventorySlotLimit(data[6]);
            }
            return;
        }
        if (opcode == kOpcodeStorageSlotLimit) {
            if (packet->Size >= 7) {
                ApplyStorageSlotLimit(data[6]);
            }
            return; // Do not pass our configuration opcode to the native dispatcher.
        }
    }
    HandleHpMpAlertPacket(packet);
    s_ProcessPacket(pThis, edx, packet);
}
} // namespace
bool IsInventory120Enabled() {
    return s_inventorySlotLimit == kExpandedInventorySlots;
}
void HookSaveGlobal(bool enable) {
    Memory::SetHook(enable, reinterpret_cast<void**>(&s_SaveGlobal), SaveGlobal_Hook);
}
void HookHpMpAlertRecv(bool enable) {
    ApplyStorageSlotLimit(48);
    ApplyInventorySlotLimit(kDefaultInventorySlots);
    // Validate successful responses against the supported ceiling, not a lowered
    // purchase limit. The original new-count > old-count check stays intact.
    Memory::WriteByte(0x0047AB5D, enable ? kMaxStorageSlots : 48);
#ifdef _M_IX86
    PatchStoragePriceInstruction(kStoragePriceInstruction, 0xBF, &StorageExpansionPriceHook, enable);
    PatchStoragePriceInstruction(kStorageTooltipPriceInstruction, 0x68, &StorageExpansionTooltipPriceHook, enable);
#endif
    FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
    Memory::SetHook(enable, reinterpret_cast<void**>(&s_ProcessPacket), ProcessPacket_Hook);
}
