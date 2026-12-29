// Isolated ASI startup fixture. Only the test ASI runs. SA-MP is mapped as an inert image.
#include "pch.h"
#include <cassert>

int wmain(int argc, wchar_t** argv)
{
	SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
	assert(argc == 4);
	const auto target = LoadLibraryExW(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES);
	assert(target && GetModuleHandleW(L"samp.dll") == target);

	WNDCLASSW cls{};
	cls.hInstance = GetModuleHandleW(nullptr);
	cls.lpfnWndProc = DefWindowProcW;
	cls.lpszClassName = L"Grand theft auto San Andreas";
	assert(RegisterClassW(&cls));
	auto window = CreateWindowW(cls.lpszClassName, L"FastDL offline test", WS_POPUP, 0, 0, 1, 1,
		nullptr, nullptr, cls.hInstance, nullptr);
	assert(window);
	const auto plugin = LoadLibraryW(argv[2]);
	assert(plugin);

	const auto base = reinterpret_cast<BYTE*>(target);
	const DWORD sites[] = { 0x0B2F8, 0x0D4A5, 0x0E21F, 0x120A4, 0x120F9, 0x1201C, 0xC668B };
	const bool expected = _wtoi(argv[3]) != 0;
	auto start = GetTickCount64();
	unsigned count = 0;
	while (GetTickCount64() - start < (expected ? 5000 : 1250))
	{
		MSG msg;
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
		count = 0;
		for (auto site : sites)
		{
			auto ptr = base + site;
			if (*ptr != 0xE8) continue;
			int displacement = 0;
			memcpy(&displacement, ptr + 1, 4);
			MEMORY_BASIC_INFORMATION info{};
			if (VirtualQuery(ptr + 5 + displacement, &info, sizeof(info)) && info.AllocationBase == plugin)
			{
				++count;
				assert(VirtualQuery(ptr, &info, sizeof(info)) && info.Protect != PAGE_EXECUTE_READWRITE);
			}
		}
		if (count) break;
		Sleep(10);
	}
	printf("ASI startup: %u of %u calls installed (expected %u)\n", count, unsigned(_countof(sites)),
		expected ? unsigned(_countof(sites)) : 0U);
	assert(count == (expected ? _countof(sites) : 0));
	DestroyWindow(window);
	return 0;
}
