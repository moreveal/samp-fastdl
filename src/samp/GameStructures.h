#pragma once

// SA-MP 0.3.DL-R1, packed x86 structures. Only fields used by FastDL.
#pragma pack(push, 1)
struct CModelInfo
{
	BYTE present[2];
	BYTE counted[2];
	BYTE requested[2];
	BYTE failed;
	BYTE type;
	int world;
	BYTE pad[58];
	DWORD crc[2];
	DWORD length[2];
	BYTE tail[8];
};

struct CDownloadInfo
{
	void* file;			// Belongs to the CRT linked into samp.dll
	BYTE type;
	DWORD received;
	DWORD expected;
	DWORD checksum;
	DWORD crc;
	DWORD index;
	char tempName[261];
};

struct CDownloadManager
{
	CModelInfo** models;
	DWORD count;
	BYTE initialized;
	char cache[261];
	char local[261];
	int state;
	int world;
	DWORD total;
	BYTE ready;
	BYTE sentComplete;
	BYTE finished;
	CDownloadInfo inBand;
	BYTE data[4096];
	DWORD size;
	BYTE nativeWorkers;
};

struct CNetGame
{
	BYTE pad[44];
	void* peer;
	BYTE pad2[925];
	int state;
};
#pragma pack(pop)

static_assert(sizeof(void*) == 4, "Build for Win32");
static_assert(sizeof(CModelInfo) == 94);
static_assert(offsetof(CModelInfo, crc) == 70);
static_assert(sizeof(CDownloadInfo) == 286);
static_assert(offsetof(CDownloadInfo, tempName) == 25);
static_assert(offsetof(CDownloadManager, state) == 531);
static_assert(offsetof(CDownloadManager, inBand) == 546);
static_assert(offsetof(CDownloadManager, nativeWorkers) == 4932);
static_assert(offsetof(CNetGame, state) == 973);
