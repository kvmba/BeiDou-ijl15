// dllmain.cpp : Defines the entry point for the DLL application.
#include "stdafx.h"
#include "INIReader.h"
#include "ReplacementFuncs.h"
#include "D3D9Upscale.h"
#include <stdexcept>
#include "BossHP.h"
#include "HpMpAlert.h"
#include "SelectCharMacFix.h"
#pragma comment(lib, "ws2_32.lib")

#if defined(_DEBUG) && defined(_M_IX86)
#include "CrashLog.h"
#endif

// Only a canonical IPv4 address fits the client's 16-byte slots.
static bool ResolveServerAddress(const std::string& hostOrIp)
{
	if (hostOrIp.empty()) return false;
	IN_ADDR address{};
	if (InetPtonA(AF_INET, hostOrIp.c_str(), &address) != 1) {
		WSADATA wsa{};
		if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
		addrinfo hints{};
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_STREAM;
		addrinfo* result = nullptr;
		const bool resolved = getaddrinfo(hostOrIp.c_str(), nullptr, &hints, &result) == 0 && result;
		if (resolved) {
			address = reinterpret_cast<sockaddr_in*>(result->ai_addr)->sin_addr;
			freeaddrinfo(result);
		}
		WSACleanup();
		if (!resolved) return false;
	}
	memset(Client::serverAddress, 0, sizeof(Client::serverAddress));
	return InetNtopA(AF_INET, &address, Client::serverAddress, sizeof(Client::serverAddress)) != nullptr;
}

// GMS083 calls WinMain after the EXE's CRT initializers and before creating its window.
using GameMainFn = int(WINAPI*)(HINSTANCE, HINSTANCE, LPSTR, int);
static auto GameMain = reinterpret_cast<GameMainFn>(0x009F19F2);

static int WINAPI RunClient(HINSTANCE instance, HINSTANCE previous, LPSTR commandLine, int show)
{
	try {
		INIReader reader("config.ini");
		if (reader.ParseError() == 0) {
			Client::m_nGameWidth = reader.GetInteger("general", "width", 1280);
			Client::m_nGameHeight = reader.GetInteger("general", "height", 720);
			Client::windowScale = reader.GetReal("general", "windowScale", 1.0);
			Client::MsgAmount = reader.GetInteger("general", "MsgAmount", 26);
			Client::CustomLoginFrame = reader.GetBoolean("general", "CustomLoginFrame", true);
			Client::WindowedMode = reader.GetBoolean("general", "WindowedMode", true);
			Client::RemoveLogos = reader.GetBoolean("general", "RemoveLogos", true);
			Client::setDamageCap = reader.GetReal("optional", "setDamageCap", 199999);
			Client::setMAtkCap = reader.GetReal("optional", "setMAtkCap", 1999);
			Client::setAccCap = reader.GetReal("optional", "setAccCap", 999);
			Client::setAvdCap = reader.GetReal("optional", "setAvdCap", 999);
			Client::setAtkOutCap = reader.GetReal("optional", "setAtkOutCap", 199999);
			Client::useTubi = reader.GetBoolean("optional", "useTubi", false);
			Client::bigLoginFrame = reader.GetBoolean("general", "bigLoginFrame", false);
			Client::SwitchChinese = reader.GetBoolean("general", "SwitchChinese", false);
			Client::speedMovementCap = reader.GetInteger("optional", "speedMovementCap", 140);
			Client::jumpCap = reader.GetInteger("optional", "jumpCap", 123);
			Client::imeType = reader.GetInteger("general", "imeType", 1);
			Client::imeFollow = reader.GetBoolean("general", "imeFollow", true);
			ownLoginFrame = reader.GetBoolean("optional", "ownLoginFrame", false);
			ownCashShopFrame = reader.GetBoolean("optional", "ownCashShopFrame", false);
			EzorsiaV2WzIncluded = reader.GetBoolean("general", "EzorsiaV2WzIncluded", true);
			if (!ResolveServerAddress(reader.Get("general", "ServerIP_Address", "127.0.0.1")))
				throw std::runtime_error("Cannot resolve ServerIP_Address in config.ini to IPv4.");
			Client::serverIP_Port = reader.GetInteger("general", "serverIP_Port", 8484);
			Client::climbSpeedAuto = reader.GetBoolean("optional", "climbSpeedAuto", false);
			Client::climbSpeed = reader.GetFloat("optional", "climbSpeed", 1.0);
			Client::talkRepeat = reader.GetBoolean("optional", "talkRepeat", false);
			Client::talkTime = reader.GetInteger("optional", "talkTime", 2000);
			Client::quickSlotYOffset = reader.GetInteger("optional", "quickSlotYOffset", 0);
		}

		Hook_CreateMutexA(true); //multiclient //ty darter, angel, and alias!
		HookCreateWindowExA(true); //default ezorsia
		HookMouseState();
		HookD3D9Upscale(true); //shader post-process upscale (sharp-bilinear-2x-prescale)
		HookGetCursorPosEx(true); //return logical coords inside the client (login screen hit-testing)
		HookGetModuleFileName(true); //default ezorsia
		HookPcCreateObject_IWzResMan(true);
		HookPcCreateObject_IWzNameSpace(true);
		HookPcCreateObject_IWzFileSystem(true);
		HookCWvsApp__Dir_BackSlashToSlash(true);
		HookCWvsApp__Dir_upDir(true);
		Hookbstr_ctor(true);
		HookIWzFileSystem__Init(true);
		HookIWzNameSpace__Mount(true);
		Hook_StringPool__GetString(true); //hook stringpool modification //ty !! popcorn //ty darter
		HookSaveGlobal(true);
		HookHpMpAlertRecv(true);
		HookSelectCharMacFix(true);
		//Hook_get_unknown(true);
		//Hook_get_resource_object(true); //helper function hooks  //ty teto for helping me get started
		//Hook_com_ptr_t_IWzProperty__ctor(true);
		//Hook_com_ptr_t_IWzProperty__dtor(true);

		Client::UpdateGameStartup();

		std::cout << "Applying resolution " << Client::m_nGameWidth << "x" << Client::m_nGameHeight << std::endl;
		Client::UpdateResolution();
		Client::FixMouseWheel();
		Client::Chinese();
		Client::LongQuickSlot();
		Client::FixDateFormat();
		Client::FixItemType();
		Client::JumpCap();
		Client::FixChatPosHook();
		Client::MoreHook();
		BossHP::Hook();
		Client::WorldMap();
		Client::RefreshRate();
		if (!FlushInstructionCache(GetCurrentProcess(), nullptr, 0))
			throw std::system_error(GetLastError(), std::system_category(), "FlushInstructionCache");
	}
	catch (const std::runtime_error& error) {
		MessageBoxA(nullptr, error.what(), "ijl15 initialization failed", MB_OK | MB_ICONERROR);
		return EXIT_FAILURE;
	}
	return GameMain(instance, previous, commandLine, show);
}

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID lpReserved)
{
	switch (reason) {
	case DLL_PROCESS_ATTACH:
		// The EXE's CRT builds the EXP table before WinMain (0x0078C897).
		if (!Hook_lpfn_NextLevel(true)) return FALSE;
		if (!Memory::SetHook(true, reinterpret_cast<void**>(&GameMain), RunClient)) {
			Hook_lpfn_NextLevel(false);
			return FALSE;
		}
#if defined(_DEBUG) && defined(_M_IX86)
		CrashLog::Install();
#endif
		break;
#if defined(_DEBUG) && defined(_M_IX86)
	case DLL_THREAD_ATTACH:
		CrashLog::ReserveThreadStack();
		break;
	case DLL_PROCESS_DETACH:
		if (!lpReserved) {
			CrashLog::Uninstall();
		}
		break;
#endif
	// 注意：不要在 DLL_PROCESS_DETACH 里调用 ExitProcess。
	// DllMain 在加载器锁(Loader Lock)内执行，此时调用 ExitProcess 会触发
	// 完整的进程拆除流程，属于未定义行为，会导致退出时闪屏/卡死。
	// 进程本来就要退出，让它正常拆除即可。
	default: break;
	}
	return TRUE;
}
