#include "stdafx.h"
#include "SwindleNotice.h"

#include <cstdint>
#include <cstring>
#include <cwchar>

#if defined(_M_IX86)
namespace {

struct WarningTranslation {
    const wchar_t* original;
    const wchar_t* translated;
};

// Etc/Swindle.img: Korean entries in groups 2 through 5, in resource order.
constexpr WarningTranslation kWarnings[] = {
    {
        L"[공지]운영자는 결코 유저에게 개인정보나 아이템 등을 요구하지 않습니다. 운영자를 사칭하는 사기 행위에 주의하시기 바랍니다.",
        L"[公告] 管理员绝不会向玩家索要个人信息或游戏道具。请警惕冒充管理员的诈骗行为。",
    },
    {
        L"[공지]운영자를 사칭하거나 운영정책에 위반되는 행위를 할 경우 제재될 수 있습니다.",
        L"[公告] 冒充管理员或违反游戏运营规则，可能受到处罚。",
    },
    {
        L"[공지]주민등록번호나 전화번호, 계좌번호 등은 타인이 악용할 수 있으므로, 개인정보 유출에 주의하시기 바랍니다.",
        L"[公告] 身份证号码、电话号码、银行账号等信息可能被他人滥用，请注意保护个人信息。",
    },
    {
        L"[공지]전화번호나 계좌번호 등이 유출될 경우 타인이 악용할 수 있으므로, 개인 신상정보를 묻는 사기 행위에 주의하시기 바랍니다.",
        L"[公告] 电话号码、银行账号等信息泄露后可能被他人滥用。请警惕以索取个人信息为目的的诈骗。",
    },
    {
        L"[공지]주민등록번호나 전화번호 등 타인의 신상을 유출해 악용할 경우 제재될 수 있습니다.",
        L"[公告] 泄露并滥用他人的身份证号码、电话号码等个人信息，可能受到处罚。",
    },
    {
        L"[공지]타인이 메신저를 이용해 컴퓨터를 원격 제어할 경우, 컴퓨터에 악성 (해킹) 프로그램이 설치될 수 있으니 주의하시기 바랍니다.",
        L"[公告] 他人通过即时通讯软件远程控制你的电脑时，可能安装恶意程序。请提高警惕。",
    },
    {
        L"[공지]메신저를 이용해 타인의 컴퓨터를 원격 제어하여 악성 프로그램을 설치할 경우 제재될 수 있습니다.",
        L"[公告] 通过即时通讯软件远程控制他人的电脑并安装恶意程序，可能受到处罚。",
    },
    {
        L"[공지]메소나 아이템, 불법프로그램 등을 판매한다고 하며 현금 거래를 유도하는 사기 행위에 주의하시기 바랍니다.",
        L"[公告] 请警惕以出售金币、游戏道具或非法程序为名，诱导玩家进行现金交易的诈骗。",
    },
    {
        L"[공지]현금거래에서 발생하는 피해는 보상이나 복구 처리를 받으실 수 없습니다.",
        L"[公告] 现金交易造成的损失不予补偿或恢复。",
    },
    {
        L"[공지]메소나 아이템, 아이디, 불법프로그램 등을 현금으로 매매하거나 이를 시도하는 경우 제재될 수 있습니다.",
        L"[公告] 用现金买卖金币、游戏道具、账号或非法程序，或试图进行这类交易，均可能受到处罚。",
    },
};

// 083: only redirect the call that converts the selected warning to ZXString<char>.
constexpr std::uintptr_t kWarningAssignCallRva = 0x003A0FAE;
constexpr std::uintptr_t kAssignWideRva = 0x00067BF5;
using AssignWide = void(__thiscall*)(void* destination, const wchar_t* text, int length);
AssignWide g_assignWide = nullptr;

void __fastcall AssignSwindleWarning(void* destination, void*, const wchar_t* text, int length) {
    if (text != nullptr && length == -1) {
        for (const auto& warning : kWarnings) {
            if (std::wcscmp(text, warning.original) == 0) {
                text = warning.translated;
                break;
            }
        }
    }
    g_assignWide(destination, text, length);
}

}
#endif

bool HookSwindleNoticeChinese() {
#if defined(_M_IX86)
    const auto imageBase = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    auto* callSite = reinterpret_cast<unsigned char*>(imageBase + kWarningAssignCallRva);
    const HANDLE process = GetCurrentProcess();

    // Verify the argument pushes, original relative call, and next instruction.
    constexpr unsigned char expected[] = {0x6A, 0xFF, 0x50, 0xE8, 0x42, 0x6C, 0xCC, 0xFF, 0x8D, 0x45, 0x8C};
    unsigned char actual[sizeof(expected)];
    if (!ReadProcessMemory(process, callSite - 3, actual, sizeof(actual), nullptr) ||
        std::memcmp(actual, expected, sizeof(expected)) != 0) {
        return false;
    }

    unsigned char replacement[] = {0xE8, 0, 0, 0, 0};
    const auto relativeTarget = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&AssignSwindleWarning) -
        (imageBase + kWarningAssignCallRva + sizeof(replacement)));
    std::memcpy(replacement + 1, &relativeTarget, sizeof(relativeTarget));

    DWORD oldProtect;
    if (!VirtualProtect(callSite, sizeof(replacement), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        return false;
    }
    g_assignWide = reinterpret_cast<AssignWide>(imageBase + kAssignWideRva);
    std::memcpy(callSite, replacement, sizeof(replacement));
    DWORD unused;
    VirtualProtect(callSite, sizeof(replacement), oldProtect, &unused);
    FlushInstructionCache(process, callSite, sizeof(replacement));
    return true;
#else
    return false;
#endif
}
