#pragma once

struct Settings
{
	static constexpr int MaxThreads = 64;
	static constexpr int MaxPending = 24;
	static constexpr DWORD MinInterval = 10;
	static constexpr DWORD MaxInterval = 500;

	int threads = MaxThreads;
	int maxPending = MaxPending;
	DWORD interval = 25;
	DWORD minInterval = MinInterval;
	bool adaptive = true;
	bool background = true;

	bool load(HMODULE module);
};

void Log(const char* format, ...);
