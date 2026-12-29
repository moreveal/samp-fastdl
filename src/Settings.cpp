#include "pch.h"
#include "Settings.h"

namespace {
wchar_t logPath[MAX_PATH]{};
}

bool Settings::load(HMODULE module)
{
	wchar_t path[MAX_PATH]{};
	const auto length = GetModuleFileNameW(module, path, MAX_PATH);
	if (!length || length >= MAX_PATH) return false;

	auto extension = wcsrchr(path, L'.');
	if (!extension || wcslen(extension) != 4) return false;
	wcscpy(extension, L".ini");

	auto read = [&](const wchar_t* name, int fallback) {
		return static_cast<int>(GetPrivateProfileIntW(L"FastDL", name, fallback, path));
	};

	if (!read(L"Enabled", 1)) return false;
	threads = std::clamp(read(L"Threads", MaxThreads), 7, MaxThreads);
	maxPending = std::clamp(read(L"MaxPending", MaxPending), 1, MaxPending);
	interval = std::clamp(read(L"RequestInterval", 25), int(MinInterval), int(MaxInterval));
	minInterval = std::clamp(read(L"MinInterval", MinInterval), int(MinInterval), int(interval));
	adaptive = read(L"Adaptive", 1) != 0;
	background = read(L"Background", 1) != 0;
	if (read(L"Log", 1))
	{
		wcscpy_s(logPath, path);
		wcscpy(logPath + (extension - path), L".log");
	}
	return true;
}

void Log(const char* format, ...)
{
	if (!*logPath) return;
	SYSTEMTIME now{};
	GetLocalTime(&now);
	FILE* out = _wfsopen(logPath, L"a", _SH_DENYWR);
	if (!out) return;
	fprintf(out, "[%02u:%02u:%02u] ", now.wHour, now.wMinute, now.wSecond);
	va_list args;
	va_start(args, format);
	vfprintf(out, format, args);
	va_end(args);
	fputc('\n', out);
	fclose(out);
}
