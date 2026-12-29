#pragma once
#include "GameStructures.h"

using dNetTick = int(__thiscall*)(CNetGame*);
using dReceive = void(__thiscall*)(CNetGame*);
using dSchedule = void(__thiscall*)(CDownloadManager*);
using dCountMissing = int(__thiscall*)(CDownloadManager*);
using dRelease = void(__thiscall*)(CDownloadManager*);
using dAssign = void(__thiscall*)(CDownloadManager*, CDownloadInfo*, const char*);
using dWrite = void(__thiscall*)(CDownloadManager*, CDownloadInfo*, const BYTE*, DWORD);
using dCommit = void(__thiscall*)(CDownloadManager*, CDownloadInfo*);
using dError = void(__thiscall*)(CDownloadManager*, CDownloadInfo*, int, const char*);
using dClose = int(__cdecl*)(void*);

struct SampSymbols
{
	CDownloadManager** manager = nullptr;
	CNetGame** net = nullptr;

	dNetTick tick = nullptr;
	dReceive receive = nullptr;
	dSchedule schedule = nullptr;
	dCountMissing countMissing = nullptr;
	dRelease release = nullptr;
	dAssign assign = nullptr;
	dWrite write = nullptr;
	dCommit commit = nullptr;
	dError error = nullptr;
	dClose close = nullptr;

	bool resolve(HMODULE samp);
	bool checkCalls() const;
	bool install() const;

private:
	BYTE* base = nullptr;
};
