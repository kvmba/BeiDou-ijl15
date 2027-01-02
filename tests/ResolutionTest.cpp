// x86 MSVC: cl /nologo /EHsc /O2 tests\ResolutionTest.cpp user32.lib
// Check GMS083 client patches without loading a game client.
#include <cassert>
#include <map>
#include "../ezorsia/Client.cpp"

static std::map<DWORD, DWORD> writes;

bool Memory::SetHook(bool, void**, void*) { return true; }
void Memory::WriteDouble(DWORD, double) {}
void Memory::WriteString(DWORD, const char*) {}
void Memory::WriteInt(DWORD address, unsigned int value) { writes[address] = value; }
void Memory::WriteByte(DWORD address, unsigned char value) { writes[address] = value; }
void Memory::WriteByteArray(DWORD address, unsigned char* data, int size) {
    for (int i = 0; i < size; ++i)
        writes[address + i] = data[i];
}
void Memory::FillBytes(DWORD, unsigned char, int) {}
void Memory::CodeCave(void* target, DWORD address, int length) {
    assert(length >= 5);
    if (target == reinterpret_cast<void*>(PrepareQuickslotAllocation)) {
        assert(address == 0x009FA0DF && address + length == quickslotAllocCall);
        writes[address] = length;
    }
}

static int Value(DWORD address) { return static_cast<int>(writes.at(address)); }

static void CheckServerAddress() {
    const char ip[] = "255.255.255.255";
    static_assert(sizeof(ip) == sizeof(Client::serverAddress), "GMS083 IPv4 slot");
    memcpy(Client::serverAddress, ip, sizeof(ip));
    Client::UpdateGameStartup();
    for (int i = 0; i < 48; ++i)
        assert(Value(0x00AFE084 + i) == ip[i % 16]);
    assert(!writes.count(0x00AFE083) && !writes.count(0x00AFE0B4));
}

static void CheckInputHooks() {
    writes.clear();
    Client::MoreHook();
    assert(writes.at(0x00AFC988) == reinterpret_cast<DWORD>(&OnNoticeActivate));
    assert(!writes.count(0x009E337E) && !writes.count(0x009E3264)); // shared activation/focus
    DWORD manager[0x8C / 4]{};
    assert(CanRestoreFieldFocus(manager));
    for (int offset : { 0x74, 0x80, 0x88 }) { // outer modal, active window, focused control
        manager[offset / 4] = 1;
        assert(!CanRestoreFieldFocus(manager));
        manager[offset / 4] = 0;
    }

    int oldEdit, newEdit;
    imeOwner = &newEdit;
    ReleaseEditIme(&oldEdit);
    assert(imeOwner == &newEdit);
    imeOwner = nullptr;
    for (int mode : { 0, 1 }) {
        writes.clear();
        Client::imeType = mode;
        Client::Chinese();
        for (DWORD branch : { 0x008D549B, 0x0093721A, 0x00531EDD }) {
            assert(Value(branch) == 0xEB);
            assert(!writes.count(branch + 1)); // retain native loop exit displacement
        }
    }
}

static void CheckImeWidth(DWORD address, int width) {
    BYTE code[16];
    for (int i = 0; i < _countof(code); ++i)
        code[i] = static_cast<BYTE>(Value(address + i));
    assert(!writes.count(address + sizeof(code)));
    int available;
    memcpy(&available, code + 1, sizeof(available));
    assert(code[0] == 0xB8 && available == width - 7);
    assert(code[11] == 0x7E && 13 + code[12] == sizeof(code)); // jle to original layout
}

static void CheckStatusBar(int height, int offset) {
    assert(nStatusBarY == height - 578);
    const int top = 499 + offset;
    assert(writes.at(0x00B3BAA4) == reinterpret_cast<DWORD>(&HitTestStatusBar));
    assert(Value(0x008D1794) == height + 1 + offset);
    assert(Value(0x008DF784) == Value(0x008D1794));
    assert(Value(0x008D179B) == 815 && Value(0x008DF7F9) == 815);
    for (DWORD width : { 0x008D155D, 0x008D182F, 0x008D1AC1 })
        assert(Value(width) == 466);
    assert(Value(0x008DE8AC) == (std::min)(top, 427));
    assert(!IsStatusBarArea(700, 450, true));  // NPC in the old slot area
    assert(!IsStatusBarArea(814, 506, true));
    assert(!IsStatusBarArea(900, top - 1, true));
    assert(!IsStatusBarArea(900, 550, false));
    assert(!IsStatusBarArea(1281, top + 5, true));
    assert(!IsStatusBarArea(817, 507, false));
    assert(!IsStatusBarArea(1700, 560, false) && !IsStatusBarArea(1700, 560, true));
    assert(IsStatusBarArea(579, 450, false)); // native chat hit
    assert(IsStatusBarArea(816, 507, false));
    assert(IsStatusBarArea(815, top, true));
    assert(IsStatusBarArea(1280, top + 79, true));
    assert(!IsStatusBarArea(1280, top + 80, true));

    const DWORD first = writes.at(0x008DE94F);
    const auto keys = reinterpret_cast<const POINT*>(first);
    assert(Value(0x008DE943) == 26);
    assert(writes.at(0x008DE957) == first + sizeof(LONG));
    assert(writes.at(0x008DE8F5) == writes.at(0x008DE957));
    assert(writes.at(0x008DE928) == first + 26 * sizeof(POINT));
    assert(!writes.count(0x008DE927)); // keep cmp esi, imm32
    assert(Value(0x009FA0DF) == 7);
    assert(!writes.count(0x00A5FC2B)); // native exception handler
    for (int i = 0; i < 26; ++i) {
        const int x = 822 + i % 13 * 35;
        const int y = top + 8 + i / 13 * 33;
        assert(x + Value(0x008DE8E7) == keys[i].x);
        assert(y + Value(0x008DE8F0) == keys[i].y);
        assert(IsStatusBarArea(x, y, true) && IsStatusBarArea(x + 31, y + 31, true));
    }
}

int main() {
    CheckServerAddress();
    CheckInputHooks();
    for (SIZE size : { SIZE{800, 600}, SIZE{1024, 768}, SIZE{1280, 720}, SIZE{1366, 768},
                       SIZE{1600, 900}, SIZE{1920, 1080}, SIZE{3440, 1440} }) {
        const int w = Client::m_nGameWidth = size.cx;
        const int h = Client::m_nGameHeight = size.cy;
        for (int offset : { -80, -12, 0, 4, 10 }) {
            writes.clear();
            Client::quickSlotYOffset = offset;
            Client::UpdateResolution();
            Client::LongQuickSlot();
            CheckStatusBar(h, offset);
            const int buffRight = w / 2 + Value(0x007B2CB8);
            assert(buffRight == w - 3 && buffRight == w / 2 + Value(0x007B2DC1));
            assert(Value(0x007B2EA3) == -buffRight && Value(0x007B308A) == -buffRight);
            assert(Value(0x009DFCF3) == -w && Value(0x009DFE6B) == -h);
            assert(Value(0x00992BAD) == w / 2 && Value(0x00992BA8) == h / 2);
            assert(Value(0x00994CAD) == (w - 436) / 2 && Value(0x00994C94) == h);
            CheckImeWidth(0x004CC157, w);
            CheckImeWidth(0x004D5844, w);
            assert(Value(0x004CC2B1) == w && Value(0x004CC2C7) == h);
            assert(Value(0x004D599E) == w && Value(0x004D59B4) == h);
            assert(!writes.count(0x004D59B3));
            for (DWORD clock : { 0x005362B3, 0x005364AC, 0x00A24D0C })
                assert(Value(clock) == (w - 258) / 2);
            assert(!writes.count(0x0052336E) && !writes.count(0x00522E7A)); // native invite X
            assert(Value(0x00523093) == 423 && Value(0x0052335A) == h - 102);
            assert(Value(0x0085F362) == h - 39 && Value(0x0055B885) == h);
            assert(Value(0x0048B96B) == w && Value(0x00960584) == w - 50);
            assert(Value(0x006406B7) == -h / 2 && Value(0x006406FC) == h / 2);
            assert(Value(0x00640627) == w / 2 && Value(0x00640658) == -w / 2);
            assert(!writes.count(0x0064061E)); // idiv ecx has no immediate operand
            for (DWORD local : { 0x00935871, 0x0093586C, 0x0093519B, 0x00954434, 0x00981556,
                                 0x00981F7C, 0x006D50D9, 0x006421B4, 0x0059EB4A, 0x007C2532 })
                assert(!writes.count(local)); // keep native timings and local coordinates
            for (DWORD y : { 0x0043D261, 0x0043D3E3, 0x0043D5C9 })
                assert(Value(y) == h / 2 - 40 && Value(y + 5) == w / 2);
        }
    }
}
