#include "stdafx.h"
#include "CrashLog.h"

#include <atomic>
#include <cstdarg>
#include <cwchar>
#include <psapi.h>
#include <strsafe.h>

namespace {

wchar_t g_crashExePath[MAX_PATH]{};
HMODULE g_crashExe = nullptr;
volatile LONG g_writingCrashLog = 0;
auto g_setExceptionFilter = &SetUnhandledExceptionFilter;
std::atomic<LPTOP_LEVEL_EXCEPTION_FILTER> g_clientExceptionFilter{ nullptr };
bool g_exceptionFilterHooked = false;

HANDLE OpenCrashLog()
{
	SYSTEMTIME utc{};
	GetSystemTime(&utc);
	wchar_t name[80];
	StringCchPrintfW(name, _countof(name), L"BeiDou-crash_%04hu%02hu%02hu-%02hu%02hu%02hu.%03huZ_%lu_%lu.log",
		utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond, utc.wMilliseconds,
		GetCurrentProcessId(), GetCurrentThreadId());
	wchar_t path[MAX_PATH];
	const wchar_t* slash = std::wcsrchr(g_crashExePath, L'\\');
	if (slash && SUCCEEDED(StringCchPrintfW(path, _countof(path), L"%.*ls%ls",
		static_cast<int>(slash - g_crashExePath + 1), g_crashExePath, name))) {
		HANDLE file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file != INVALID_HANDLE_VALUE) {
			return file;
		}
	}
	const DWORD length = GetTempPathW(_countof(path), path);
	if (!length || length >= _countof(path) || FAILED(StringCchCatW(path, _countof(path), name))) {
		return INVALID_HANDLE_VALUE;
	}
	return CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void WriteCrashLine(HANDLE file, const wchar_t* format, ...)
{
	wchar_t line[MAX_PATH + 96];
	char utf8[_countof(line) * 3];
	va_list args;
	va_start(args, format);
	StringCchVPrintfW(line, _countof(line), format, args);
	va_end(args);
	const int length = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8), nullptr, nullptr);
	if (length > 1) {
		DWORD written;
		WriteFile(file, utf8, static_cast<DWORD>(length - 1), &written, nullptr);
	}
}

void WriteCrashAddress(HANDLE file, const wchar_t* label, DWORD address)
{
	MEMORY_BASIC_INFORMATION memory{};
	if (!VirtualQuery(reinterpret_cast<LPCVOID>(address), &memory, sizeof(memory)) || memory.Type != MEM_IMAGE) {
		WriteCrashLine(file, L"%ls: 0x%08lX (outside loaded images)\r\n", label, address);
		return;
	}
	// Query the mapping without taking the loader lock in the crash handler.
	wchar_t path[MAX_PATH];
	const wchar_t* modulePath = g_crashExePath;
	if (memory.AllocationBase != g_crashExe || !*modulePath) {
		const DWORD length = K32GetMappedFileNameW(GetCurrentProcess(), memory.AllocationBase, path, _countof(path));
		modulePath = length && length < _countof(path) ? path : L"(unknown image)";
	}
	const wchar_t* slash = std::wcsrchr(modulePath, L'\\');
	const DWORD base = reinterpret_cast<DWORD>(memory.AllocationBase);
	WriteCrashLine(file, L"%ls: 0x%08lX  %ls+0x%08lX (RVA, base=0x%08lX)\r\n",
		label, address, slash ? slash + 1 : modulePath, address - base, base);
}

void WriteCrashStack(HANDLE file, const CONTEXT& context)
{
	const auto* tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
	const DWORD stackBase = reinterpret_cast<DWORD>(tib->StackBase);
	MEMORY_BASIC_INFORMATION memory{};
	if (context.Esp < reinterpret_cast<DWORD>(tib->StackLimit) || context.Esp >= stackBase ||
		!VirtualQuery(reinterpret_cast<LPCVOID>(context.Esp), &memory, sizeof(memory)) ||
		memory.State != MEM_COMMIT || (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
		WriteCrashLine(file, L"Stack unavailable: ESP is outside the readable thread stack.\r\n");
		return;
	}
	const DWORD regionEnd = reinterpret_cast<DWORD>(memory.BaseAddress) + memory.RegionSize;
	const DWORD stackEnd = (stackBase < regionEnd) ? stackBase : regionEnd;
	WriteCrashLine(file, L"\r\nx86 EBP return addresses (best effort; optimized code may omit frames):\r\n");
	DWORD frame = context.Ebp;
	DWORD link[2]; // Saved EBP and return address.
	for (unsigned n = 0; n < 16 && frame >= context.Esp && frame < stackEnd &&
		stackEnd - frame >= sizeof(link) && frame % sizeof(DWORD) == 0; ++n) {
		if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(frame), link, sizeof(link), nullptr)) {
			break;
		}
		WriteCrashAddress(file, L"  Return", link[1]);
		if (link[0] <= frame) {
			break;
		}
		frame = link[0];
	}
}

LONG WINAPI LogUnhandledCrash(EXCEPTION_POINTERS* exception)
{
	const DWORD lastError = GetLastError();
	if (exception && exception->ExceptionRecord && exception->ContextRecord &&
		InterlockedCompareExchange(&g_writingCrashLog, 1, 0) == 0) {
		HANDLE file = INVALID_HANDLE_VALUE;
		__try {
			file = OpenCrashLog();
			if (file != INVALID_HANDLE_VALUE) {
				const EXCEPTION_RECORD& record = *exception->ExceptionRecord;
				const CONTEXT& context = *exception->ContextRecord;
				WriteCrashLine(file, L"BeiDou ijl15 crash report (Debug x86)\r\n"
					L"PID=%lu TID=%lu\r\n", GetCurrentProcessId(), GetCurrentThreadId());
				WriteCrashLine(file, L"Process: %ls\r\nException: 0x%08lX  Flags: 0x%08lX\r\n",
					g_crashExePath, record.ExceptionCode, record.ExceptionFlags);
				WriteCrashAddress(file, L"Fault", reinterpret_cast<DWORD>(record.ExceptionAddress));
				if ((record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || record.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
					record.NumberParameters >= 2) {
					const ULONG_PTR op = record.ExceptionInformation[0];
					const wchar_t* access = op == 0 ? L"Read" : op == 1 ? L"Write" : op == 8 ? L"Execute" : L"Access";
					WriteCrashLine(file, L"%ls target: 0x%08lX\r\n", access, static_cast<DWORD>(record.ExceptionInformation[1]));
				}
				for (DWORD i = 0; i < record.NumberParameters && i < EXCEPTION_MAXIMUM_PARAMETERS; ++i) {
					WriteCrashLine(file, L"  Parameter[%lu]=0x%08lX\r\n", i, static_cast<DWORD>(record.ExceptionInformation[i]));
				}
				WriteCrashLine(file, L"\r\nEIP=%08lX ESP=%08lX EBP=%08lX EFLAGS=%08lX\r\n"
					L"EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX ESI=%08lX EDI=%08lX\r\n",
					context.Eip, context.Esp, context.Ebp, context.EFlags,
					context.Eax, context.Ebx, context.Ecx, context.Edx, context.Esi, context.Edi);
				WriteCrashStack(file, context);
			}
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			// A damaged process may only be able to write a partial report.
		}
		if (file != INVALID_HANDLE_VALUE) {
			CloseHandle(file);
		}
		InterlockedExchange(&g_writingCrashLog, 0);
	}
	SetLastError(lastError);
	const auto filter = g_clientExceptionFilter.load(std::memory_order_relaxed);
	return filter ? filter(exception) : EXCEPTION_CONTINUE_SEARCH;
}

LPTOP_LEVEL_EXCEPTION_FILTER WINAPI SaveClientExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter)
{
	// The EXE's CRT may register a filter after DllMain. Preserve SET/return semantics and chain to it.
	return g_clientExceptionFilter.exchange(filter, std::memory_order_relaxed);
}

}

void CrashLog::ReserveThreadStack()
{
	ULONG bytes = 32 * 1024;
	SetThreadStackGuarantee(&bytes);
}

void CrashLog::Install()
{
	g_crashExe = GetModuleHandleW(nullptr);
	const DWORD length = GetModuleFileNameW(nullptr, g_crashExePath, _countof(g_crashExePath));
	if (!length || length >= _countof(g_crashExePath)) {
		g_crashExePath[0] = L'\0';
	}
	ReserveThreadStack();
	g_clientExceptionFilter.store(g_setExceptionFilter(LogUnhandledCrash), std::memory_order_relaxed);
	g_exceptionFilterHooked = Memory::SetHook(true, reinterpret_cast<void**>(&g_setExceptionFilter), SaveClientExceptionFilter);
}

void CrashLog::Uninstall()
{
	if (g_exceptionFilterHooked) {
		Memory::SetHook(false, reinterpret_cast<void**>(&g_setExceptionFilter), SaveClientExceptionFilter);
	}
	const auto filter = g_setExceptionFilter(g_clientExceptionFilter.load(std::memory_order_relaxed));
	if (filter != LogUnhandledCrash) {
		g_setExceptionFilter(filter);
	}
}
