#pragma once
#include <system_error>

class Memory
{
public:
	static bool SetHook(bool attach, void** ptrTarget, void* ptrDetour);
	static void FillBytes(DWORD address, unsigned char value, int count);
	static void WriteString(DWORD address, const char* text);
	static void WriteByte(DWORD address, unsigned char value);
	static void WriteShort(DWORD address, unsigned short value);
	static void WriteInt(DWORD address, unsigned int value);
	static void WriteDouble(DWORD address, double value);
	static void CodeCave(void* target, DWORD address, int length);
	static void WriteByteArray(DWORD address, unsigned char* bytes, int size);
	static void PatchNop(DWORD address, int count) { FillBytes(address, 0x90, count); }

	// Objects may share a vtable. Never save our callback as its own original
	// or route a different implementation through the first one's callback.
	template<typename Method>
	static bool HookSharedMethod(void* object, int index, Method& original, Method hook) {
		DWORD& slot = (*static_cast<DWORD**>(object))[index];
		auto current = reinterpret_cast<Method>(slot);
		if (current == hook) return true;
		if (original && original != current) return false;
		original = current;
		try {
			WriteInt(reinterpret_cast<DWORD>(&slot), reinterpret_cast<DWORD>(hook));
			return true;
		}
		catch (const std::system_error& error) {
			// A failed optional hook must not unwind through a COM caller.
			OutputDebugStringA(error.what());
			return false;
		}
	}
};
