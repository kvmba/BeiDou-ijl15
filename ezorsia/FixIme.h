#pragma once

DWORD funcEnableImeAddr = 0x009E85F3;

// 同一窗口内切换输入框时，CWndMan 先通知新控件得焦，再通知旧控件失焦。
static void* imeOwner; // IUIMsgHandler*，即控件地址 + 4
static void __fastcall ReleaseEditIme(void* handler) {
	if (imeOwner != handler) return;
	imeOwner = nullptr;
	using EnableIme = void(__thiscall*)(void*, int);
	reinterpret_cast<EnableIme>(funcEnableImeAddr)(*reinterpret_cast<void**>(0x00BEC20C), 0);
}

DWORD setOnFocusFirstJudgementRtnAddr = 0x004CA061;
DWORD switchImeAddr = 0x004CA078;
__declspec(naked) void setOnFocusFirstJudgement() {
	// 这里原函数会直接跳过切换IME的地方，我们要让他跳到切换IME的地方
	__asm {
		cmp[esp + 0Ch], edi
		jz label_jmp_switch_ime
		jmp setOnFocusFirstJudgementRtnAddr
		
		label_jmp_switch_ime :
		jmp switchImeAddr
	}
}

DWORD enableRtnAddr = 0x004CA08F;
DWORD disableRtnAddr = 0x004CA091;
__declspec(naked) void switchIme() {
	__asm {
		cmp [esp + 0Ch], edi
		jz  label_jz
		xor eax, eax
		cmp [esi + 0x80], eax
		setz al
		mov imeOwner, esi
		push eax
		call funcEnableImeAddr
		jmp  enableRtnAddr

		label_jz :
		mov ecx, esi
		call ReleaseEditIme
		jmp  disableRtnAddr
	}
}

DWORD enableMLRtnAddr = 0x004D32E0;
DWORD disableMLRtnAddr = 0x004D32E2;
__declspec(naked) void switchMLIme() {
	__asm {
		cmp  dword ptr[esp + 8], 0
		jz   label_jz
		mov imeOwner, esi
		push 1
		call funcEnableImeAddr
		jmp  enableMLRtnAddr

		label_jz :
		mov ecx, esi
		call ReleaseEditIme
		jmp  disableMLRtnAddr
	}
}

DWORD newSwitchImeRtnAddr = 0x004CA08F;
__declspec(naked) void newSwitchIme() {
	__asm {
		mov imeOwner, esi
		xor eax, eax
		cmp dword ptr [esi + 0x80], 1 // 判断是否密码框
		setne al
		push eax
		call funcEnableImeAddr
		jmp newSwitchImeRtnAddr
	}
}

DWORD destroyWindowRtnAddr = 0x004DFEAD;
DWORD destroyWindowFuncAddr = 0x0041FE69;
__declspec(naked) void destroyWindow() {
	__asm {
		call destroyWindowFuncAddr
		or dword ptr[esi + 14h], 0FFFFFFFFh

		lea ecx, [esi + 4]
		call ReleaseEditIme
		jmp destroyWindowRtnAddr
	}
}

DWORD newSwitchMLImeRtnAddr = 0x004D32EE;
__declspec(naked) void newSwitchMLIme() {
	__asm {
		mov imeOwner, esi
		push 1
		call funcEnableImeAddr
		jmp  newSwitchMLImeRtnAddr
	}
}


// 失焦(arg_0==0)时关闭输入法：客户端 OnSetFocus 的失焦分支不调用
// sub_9E85F3(CWndMan,0)，焦点离开输入框后 IME 仍关联/打开，游戏内按键仍会
// 弹出候选框（需手动切英文）。故在失焦分支补上禁用。
DWORD editFocusRtnAddr = 0x004CA061;
DWORD editBlurRtnAddr = 0x004CA091;
__declspec(naked) void newEditOnSetFocus() {
	__asm {
		cmp  dword ptr [esp + 0Ch], 0
		jz   label_edit_blur
		jmp  editFocusRtnAddr
		label_edit_blur :
		mov  ecx, esi
		call ReleaseEditIme
		jmp  editBlurRtnAddr
	}
}

DWORD mlFocusRtnAddr = 0x004D32C8;
DWORD mlBlurRtnAddr = 0x004D32E2;
__declspec(naked) void newMLOnSetFocus() {
	__asm {
		cmp  dword ptr [esp + 8], 0
		jz   label_ml_blur
		jmp  mlFocusRtnAddr
		label_ml_blur :
		mov  ecx, esi
		call ReleaseEditIme
		jmp  mlBlurRtnAddr
	}
}

class FixIme {
public:
	static void HookOld() {
		// 适合较旧的win10系统
		// 已知问题：商城的礼物赠送，填写内容的地方会无法调出IME

		GeneralHook();
		// 单行输入框OnSetFocus@CCtrlEdit
		Memory::CodeCave(setOnFocusFirstJudgement, 0x004CA05B, 6);
		Memory::CodeCave(switchIme, 0x004CA089, 6);
		// 多行输入框OnSetFocus@CCtrlMLEdit
		Memory::FillBytes(0x004D32C6, 0x90, 2);
		Memory::CodeCave(switchMLIme, 0x004D32D9, 7);
		Memory::CodeCave(destroyWindow, 0x004DFEA4, 9);
		std::cout << "Old Ime Hook" << std::endl;
	}

	static void HookNew() {
		// 适合较新的win10系统和win11系统
		// 由于原来的方法在 win11下失效因此重写了

		GeneralHook();
		// 单行输入框启用IME
		Memory::CodeCave(newSwitchIme, 0x004CA089, 6);
		Memory::CodeCave(newEditOnSetFocus, 0x004CA05B, 6); // 失焦时禁用输入法（单行）
		Memory::CodeCave(newMLOnSetFocus, 0x004D32C1, 7); // 失焦时禁用输入法（多行）
		Memory::CodeCave(destroyWindow, 0x004DFEA4, 9);
		//Memory::WriteByte(0x004D32D9 + 1, 1); // 多行输入
		Memory::CodeCave(newSwitchMLIme, 0x004D32D9, 7); // 多行输入
		std::cout << "New Ime Hook" << std::endl;
		// 测试
		// 登录界面 密码禁止调用IME————账号框无法识别，密码框已特殊处理禁用IME了
		// 平常状态下 输入法可以输入中文，非输入法不卡门————已测试
		// 商城礼物 日期/标题/内容————生日禁用IME / 标题内容均可调用输入法
		// 老虎喇叭 多行输入框————可正常输入
	}
private:
	static void GeneralHook() {
		// 直接跳到过滤循环出口。只去掉替换逻辑会每次递增两字节，跳过奇数长度文本的结束符。
		Memory::WriteByte(0x008D549B, 0xEB);
		Memory::WriteByte(0x0093721A, 0xEB);
		Memory::WriteByte(0x00531EDD, 0xEB);
		// 剪贴板支持中文
		Memory::FillBytes(0x004CAE7D, 0x90, 2);
		Memory::WriteByte(0x004CAE8F, 0xEB);
		// 角色名中文检测
		Memory::FillBytes(0x007A015D, 0x90, 2);
	}
};