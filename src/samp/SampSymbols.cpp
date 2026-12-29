#include "pch.h"
#include "SampSymbols.h"
#include "FastDL.h"

namespace {
struct Call
{
	DWORD offset, original;
	uintptr_t replacement;
};

// These are calls in the download path of one specific build, not function prologues.
const Call calls[] =
{
	{ 0x0B2F8, 0x0D390, uintptr_t(&FastDL::OnSchedule) },
	{ 0x0D4A5, 0x0C9B0, uintptr_t(&FastDL::OnCountMissing) },
	{ 0x0E21F, 0x0E0A0, uintptr_t(&FastDL::OnAssign)   },
	{ 0x120A4, 0x0BD90, uintptr_t(&FastDL::OnRedirect) },
	{ 0x120F9, 0x0BD90, uintptr_t(&FastDL::OnInline)   },
	{ 0x1201C, 0x0BD90, uintptr_t(&FastDL::OnReject)   },
	{ 0xC668B, 0x0B290, uintptr_t(&FastDL::OnTick)     }
};

bool matchesBuild(HMODULE module)
{
	const BYTE expected[] =
	{
		0xbc,0xcd,0xb2,0x97,0x46,0x4b,0xd3,0x82,0x62,0x56,0x35,0xbe,0x25,0x58,0x5d,0xf0,
		0x7a,0x8f,0xa6,0x66,0x8b,0xc0,0x01,0x56,0x50,0x70,0x8e,0x3e,0xb4,0xff,0xcd,0x4b
	};
	wchar_t path[MAX_PATH]{};
	const auto len = GetModuleFileNameW(module, path, MAX_PATH);
	if (!len || len >= MAX_PATH) return false;

	const HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return false;

	BYTE digest[32]{};
	bool ok = false;
	if (GetFileSize(file, nullptr) == 1466368)
	{
		const auto map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
		if (map)
		{
			auto data = static_cast<BYTE*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0));
			if (data)
			{
				ok = BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, data, 1466368, digest, sizeof(digest)) == 0 &&
					memcmp(digest, expected, sizeof(expected)) == 0;
				UnmapViewOfFile(data);
			}
			CloseHandle(map);
		}
	}
	CloseHandle(file);
	return ok;
}
}

bool SampSymbols::resolve(HMODULE samp)
{
	if (!samp || !matchesBuild(samp)) return false;
	base = reinterpret_cast<BYTE*>(samp);
	const auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
	if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
	const auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
	if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
		nt->OptionalHeader.SizeOfImage != 0x2BE000 || nt->OptionalHeader.AddressOfEntryPoint != 0xFDB60) return false;

	manager = reinterpret_cast<CDownloadManager**>(base + 0x2ACA28);
	net = reinterpret_cast<CNetGame**>(base + 0x2ACA24);
	tick = reinterpret_cast<dNetTick>(base + 0x0B290);
	receive = reinterpret_cast<dReceive>(base + 0x0AF40);
	schedule = reinterpret_cast<dSchedule>(base + 0x0D390);
	countMissing = reinterpret_cast<dCountMissing>(base + 0x0C9B0);
	release = reinterpret_cast<dRelease>(base + 0x0BD90);
	assign = reinterpret_cast<dAssign>(base + 0x0E0A0);
	write = reinterpret_cast<dWrite>(base + 0x0BC30);
	commit = reinterpret_cast<dCommit>(base + 0x0DBD0);
	error = reinterpret_cast<dError>(base + 0x0C760);
	close = reinterpret_cast<dClose>(base + 0xF9BD7);
	return checkCalls();
}

bool SampSymbols::checkCalls() const
{
	if (!base) return false;
	for (auto& call : calls)
	{
		const auto address = base + call.offset;
		int32_t displacement;
		memcpy(&displacement, address + 1, sizeof(displacement));
		if (*address != 0xE8 || displacement != int32_t(call.original - call.offset - 5)) return false;
	}
	return true;
}

bool SampSymbols::install() const
{
	if (!checkCalls() || *manager) return false;
	DWORD protect[_countof(calls)]{};
	size_t n = 0;
	for (; n < _countof(calls); ++n)
	{
		if (!VirtualProtect(base + calls[n].offset, 5, PAGE_EXECUTE_READWRITE, &protect[n])) break;
	}
	const bool ready = n == _countof(calls);
	if (ready)
	{
		for (auto& call : calls)
		{
			auto address = base + call.offset;
			const auto displacement = call.replacement - uintptr_t(address + 5);
			memcpy(address + 1, &displacement, 4);
			FlushInstructionCache(GetCurrentProcess(), address, 5);
		}
	}
	while (n)
	{
		--n;
		DWORD unused;
		VirtualProtect(base + calls[n].offset, 5, protect[n], &unused);
	}
	return ready;
}
