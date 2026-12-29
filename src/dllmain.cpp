#include "pch.h"
#include "FastDL.h"

namespace {
std::atomic<HHOOK> startupHook{};
HWND gameWindow = nullptr;

BOOL CALLBACK findGame(HWND hwnd, LPARAM)
{
	DWORD pid = 0;
	GetWindowThreadProcessId(hwnd, &pid);
	if (pid != GetCurrentProcessId()) return TRUE;
	wchar_t name[80]{};
	GetClassNameW(hwnd, name, _countof(name));
	if (wcscmp(name, L"Grand theft auto San Andreas")) return TRUE;
	gameWindow = hwnd;
	return FALSE;
}

LRESULT CALLBACK OnStartup(int code, WPARAM wParam, LPARAM lParam)
{
	if (code >= 0)
	{
		// One-shot handoff to GTA's own thread. The loader thread never edits live calls.
		if (const auto hook = startupHook.exchange(nullptr))
		{
			UnhookWindowsHookEx(hook);
			auto& dl = FastDL::getInstance();
			if (dl.samp.install())
			{
				Log("FastDL loaded: SA-MP 0.3.DL-R1, up to %d threads, background=%d, version=0.3.0",
					dl.settings.threads, dl.settings.background);
			}
			else
			{
				dl.stopUnusedPool();
				Log("disabled: client already active or conflicting call sites");
			}
		}
	}
	return CallNextHookEx(nullptr, code, wParam, lParam);
}

DWORD WINAPI Initialize(void* module)
{
	wchar_t path[MAX_PATH]{};
	const auto length = GetModuleFileNameW(nullptr, path, MAX_PATH);
	if (!length || length >= MAX_PATH) return 0;
	auto exe = wcsrchr(path, L'\\');
	if (!exe || _wcsicmp(exe + 1, L"gta_sa.exe")) return 0;
	auto& dl = FastDL::getInstance();
	if (!dl.settings.load(static_cast<HMODULE>(module))) return 0;

	wchar_t proxy[512]{};
	DWORD size = sizeof(proxy);
	const auto status = RegGetValueW(HKEY_CURRENT_USER, L"Software\\SAMP", L"artwork_proxy",
		RRF_RT_REG_SZ, nullptr, proxy, &size);
	if ((status == ERROR_SUCCESS && *proxy) || (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND))
	{
		Log("disabled: keeping native artwork proxy settings");
		return 0;
	}

	HMODULE samp = nullptr;
	for (int i = 0; i < 600; ++i)
	{
		samp = GetModuleHandleW(L"samp.dll");
		if (samp && !gameWindow) EnumWindows(findGame, 0);
		if (samp && gameWindow) break;
		Sleep(100);
	}
	if (!gameWindow || !dl.samp.resolve(samp))
	{
		Log("disabled: missing game window, unsupported samp.dll or another download mod");
		return 0;
	}

	DWORD pid = 0;
	const DWORD tid = GetWindowThreadProcessId(gameWindow, &pid);
	if (!tid || pid != GetCurrentProcessId()) return 0;
	HMODULE pinned = nullptr;
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
		reinterpret_cast<LPCWSTR>(module), &pinned)) return 0;

	try
	{
		if (!dl.initialize(gameWindow))
		{
			Log("disabled: WinHTTP pool unavailable");
			return 0;
		}
	}
	catch (...)
	{
		Log("disabled: initialization failed");
		return 0;
	}

	const auto startup = SetWindowsHookExW(WH_GETMESSAGE, OnStartup, nullptr, tid);
	if (!startup)
	{
		Log("disabled: game thread unavailable (%u)", GetLastError());
		dl.stopUnusedPool();
		return 0;
	}
	startupHook = startup;
	PostMessageW(gameWindow, WM_NULL, 0, 0);
	for (int i = 0; i < 600 && startupHook; ++i) Sleep(50);
	if (const auto hook = startupHook.exchange(nullptr))
	{
		UnhookWindowsHookEx(hook);
		dl.stopUnusedPool();
		Log("disabled: game window timeout");
	}
	return 0;
}
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID)
{
	switch (ul_reason_for_call)
	{
		case DLL_PROCESS_ATTACH:
		{
			if (auto thread = CreateThread(nullptr, 0, Initialize, hModule, 0, nullptr))
				CloseHandle(thread);
			break;
		}
	}
	return TRUE;
}
