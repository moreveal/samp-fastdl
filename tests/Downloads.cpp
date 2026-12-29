#include "pch.h"
#include "FastDL.h"
#include <cassert>

#ifdef NDEBUG
#error Enable assertions for the test executable
#endif

namespace {
std::string origin;
std::array<BYTE, Download::BlockSize> buffer;

void fetch(DownloadPool& pool, const std::string& url, DWORD size, int expected, DWORD delay = 0)
{
	auto file = std::make_shared<Download>(url.c_str(), size);
	assert(pool.add(file));
	const auto start = GetTickCount64();
	size_t bytes = 0;
	for (;;)
	{
		auto count = file->read(buffer.data());
		assert(std::all_of(buffer.begin(), buffer.begin() + count, [](BYTE b) { return b == 123; }));
		bytes += count;
		if (file->result() != Download::Pending) break;
		assert(GetTickCount64() - start < 8000);
		Sleep(1);
	}
	if (file->result() != expected)
		printf("expected %d, got %d\n", expected, file->result());
	assert(file->result() == expected);
	if (file->retryAfter() != delay)
		printf("code %d: retry after %u instead of %u\n", expected, file->retryAfter(), delay);
	assert(file->retryAfter() == delay);
	if (!expected) assert(bytes == size);
}

void testHttp()
{
	DownloadPool pool;
	assert(pool.start(2));
	fetch(pool, origin + "/plain?size=777777", 777777, 0);
	fetch(pool, origin + "/gzip?size=123456", 123456, 0);
	fetch(pool, origin + "/plain", 30, ERROR_BAD_LENGTH);
	fetch(pool, origin + "/plain", 32, ERROR_HANDLE_EOF);
	fetch(pool, origin + "/302", 31, 302);
	fetch(pool, origin + "/429", 31, 429, 2);
	fetch(pool, "file:///ignored", 0, ERROR_WINHTTP_INVALID_URL);
	fetch(pool, "http://name:password@localhost/", 0, ERROR_WINHTTP_INVALID_URL);

	auto file = std::make_shared<Download>((origin + "/large?size=1048576").c_str(), 1048576);
	assert(pool.add(file));
	Sleep(100);
	file->cancel();
	pool.stop();
	while (file->read(buffer.data())) {}
	assert(file->result() == ERROR_CANCELLED);
	puts("PASS: body, gzip, bounds, no redirects/auth/cookies, rate limit, cancellation");
}

void testWindow()
{
	DownloadWindow flow;
	Settings cfg;
	flow.begin(cfg, 1000);
	assert(flow.limit() == 8 && flow.pendingLimit() == 4 && flow.pace() == 25);
	auto dispatch = [&](ULONGLONG now)
	{
		flow.advance(now);
		int count = 0;
		while (flow.canSend(now, 0, 0))
		{
			flow.sent(now);
			++count;
		}
		while (flow.pending()) flow.replied(now);
		return count;
	};
	auto sample = [&](ULONGLONG now, DWORD latency)
	{
		for (int i = std::min(flow.limit(), 24); i; --i) flow.success(now, latency);
	};
	assert(dispatch(1000) == 1 && dispatch(1024) == 0 && dispatch(1100) == 4);
	flow.advance(1200);
	assert(!flow.canSend(1200, 0, 4) && flow.canSend(1200, 8, 1));
	assert(flow.canStart(1200, 7) && !flow.canStart(1200, 8));
	sample(1200, 100);
	assert(flow.limit() == 12 && flow.pendingLimit() == 6 && flow.pace() == 20);
	assert(dispatch(3000) == 6 && dispatch(3000) == 0);
	sample(3000, 100);
	assert(flow.limit() == 18 && flow.pace() == 16);
	sample(3100, 500);
	assert(flow.limit() == 18);
	sample(3200, 500);
	assert(flow.limit() == 13 && flow.pace() == 24);
	flow.backoff(4000, 2);
	flow.backoff(4100, 3);
	assert(flow.limit() == 6 && flow.pace() == 48 && dispatch(7099) == 0 && !flow.canStart(7099, 0));
	assert(dispatch(7400) == 1 && flow.canStart(7400, 0));
	flow.started();
	assert(!flow.canStart(7400, 1));
	sample(7500, 100);
	sample(11000, 100);
	assert(flow.limit() == 6);
	for (int i = 0; i < 12; ++i) sample(13000 + i * 100, 100);
	assert(flow.limit() == 64 && flow.pace() == 10 && flow.pendingLimit() == 24);
	assert(dispatch(14800) == 11 && dispatch(14900) == 10);
	sample(14900, 100);
	assert(flow.urlLatency() == 0);
	for (ULONGLONG t : {15000ULL, 16000ULL})
	{
		for (int i = 0; i < 3; ++i)
		{
			const auto now = t + i * 100;
			flow.advance(now);
			while (flow.canSend(now, 64, 0)) flow.sent(now);
		}
		assert(flow.pending() == 24 && !flow.canStart(t + 200, 64));
		while (flow.pending()) flow.replied(t + 700);
		sample(t + 700, 100);
		assert(flow.urlLatency() >= 500 && flow.urlLatency() <= 700);
	}
	assert(flow.limit() == 48 && flow.pace() == 15);
	cfg.minInterval = 18;
	flow.begin(cfg, 0);
	for (int i = 0; i < 8; ++i) sample(100 * i, 100);
	assert(flow.pace() == 18 && flow.limit() == 64);
	cfg.adaptive = false;
	cfg.threads = 9;
	cfg.maxPending = 1;
	cfg.interval = 80;
	flow.begin(cfg, 0);
	flow.backoff(50, 2);
	assert(flow.limit() == 9 && flow.pace() == 80 && flow.pendingLimit() == 1);
	assert(!dispatch(2049) && dispatch(2050) == 1);
	puts("PASS: 64 workers, 24 URLs, two-way pacing, HTTP/URL slowdown, backoff, recovery and fixed mode");
}

constexpr int LongQueue = 600;
int Count = 200;
int peakPending = 0, peakBatch = 0;
CDownloadManager manager{};
CDownloadManager* active = &manager;
CNetGame game{};
CNetGame* net = &game;
CModelInfo rows[LongQueue]{};
CModelInfo* models[LongQueue]{};
int next = 0, finished = 0, receives = 0, frames = 0, discarded = 0, releases = 0;
std::deque<std::pair<ULONGLONG, int>> replies;
DWORD owner;
bool disconnectTest = false;
std::string cache;
HANDLE lockFile = INVALID_HANDLE_VALUE;
int nextAtLock = 0;
ULONGLONG unlockAt = 0;
bool longLock = false;
const char* rateTest = nullptr;
ULONGLONG lastRequest = 0, longestGap = 0;
std::string lastFile;

int __fastcall countMissing(CDownloadManager* m, void*)
{
	assert(m == active && finished == Count && lockFile == INVALID_HANDLE_VALUE);
	assert(GetFileAttributesA((cache + "/0x1.dff").c_str()) != INVALID_FILE_ATTRIBUTES);
	if (longLock) assert(GetFileAttributesA(lastFile.c_str()) != INVALID_FILE_ATTRIBUTES);
	return Count - finished;
}

void __fastcall schedule(CDownloadManager* m, void*)
{
	assert(m == active && m->state == 2 && owner == GetCurrentThreadId());
	if (next == Count)
	{
		if (!FastDL::OnCountMissing(m, nullptr)) m->sentComplete = 1;
		return;
	}
	assert(replies.size() < Settings::MaxPending);
	const auto now = GetTickCount64();
	if (lastRequest) longestGap = std::max(longestGap, now - lastRequest);
	lastRequest = now;
	replies.emplace_back(GetTickCount64() + 150, next++);
	peakPending = std::max(peakPending, int(replies.size()));
	m->state = 1;
}

void __fastcall receive(CNetGame* n, void*)
{
	assert(n == net && owner == GetCurrentThreadId());
	++receives;
	while (!replies.empty() && replies.front().first <= GetTickCount64())
	{
		const auto i = replies.front().second;
		replies.pop_front();
		FastDL::OnRedirect(active, nullptr);
		CDownloadInfo info{};
		info.index = i;
		info.type = BYTE(1 + i % 2);
		info.file = &rows[i];
		info.expected = rows[i].length[i % 2];
		info.crc = rows[i].crc[i % 2];
		const auto url = origin + (disconnectTest ? "/cancel?size=" : "/asset?size=") +
			std::to_string(info.expected) + "&byte=" + std::to_string(BYTE(i));
		FastDL::OnAssign(active, nullptr, &info, url.c_str());
		active->state = 1;
	}
}

int __fastcall tick(CNetGame* n, void*)
{
	++frames;
	receive(n, nullptr);
	if (active && n->state == 5 && !active->finished) FastDL::OnSchedule(active, nullptr);
	return 7;
}

void __fastcall writeChunk(CDownloadManager*, void*, CDownloadInfo* file, const BYTE* data, DWORD count)
{
	assert(owner == GetCurrentThreadId());
	assert(file->file == &rows[file->index]);
	assert(std::all_of(data, data + count, [=](BYTE b) { return b == BYTE(file->index); }));
	file->received += count;
}

void __fastcall commit(CDownloadManager* m, void*, CDownloadInfo* f)
{
	assert(owner == GetCurrentThreadId() && f->received == f->expected);
	assert(!rows[f->index].present[f->type - 1]);
	rows[f->index].present[f->type - 1] = 1;
	f->file = nullptr;
	f->checksum = f->crc;
	if (f->index == 0 || (longLock && finished == Count - 1))
	{
		// Model a sharing violation in the native cache rename.
		nextAtLock = next;
		unlockAt = GetTickCount64() + (longLock ? 1700 : 0);
		sprintf_s(f->tempName, "%s/%05u_%X.temp", cache.c_str(), f->index, f->crc);
		if (finished == Count - 1)
		{
			char path[MAX_PATH]{};
			sprintf_s(path, "%s/0x%X.%s", cache.c_str(), f->crc, f->type == 1 ? "dff" : "txd");
			lastFile = path;
		}
		lockFile = CreateFileA(f->tempName, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		assert(lockFile != INVALID_HANDLE_VALUE);
		std::vector<BYTE> bytes(f->expected, BYTE(f->index));
		DWORD written = 0;
		assert(WriteFile(lockFile, bytes.data(), f->expected, &written, nullptr) && written == f->expected);
	}
	++finished;
	m->state = 2;
}

int __cdecl closeFile(void*) { ++discarded; return 0; }
void __fastcall onRelease(CDownloadManager*, void*) { ++releases; }
void __fastcall error(CDownloadManager* m, void*, CDownloadInfo* f, int code, const char*)
{
	assert(rateTest && !strcmp(rateTest, "fail") && code == 503 && f->index == 6 && !rows[6].failed);
	f->file = nullptr;
	rows[f->index].failed = 1;
	m->state = 2;
	++finished;
}

template<class T, class U>
void bindStub(T& func, U stub)
{
	static_assert(sizeof(T) == sizeof(U));
	memcpy(&func, &stub, sizeof(func));
}

void testGame()
{
	owner = GetCurrentThreadId();
	cache = "Output\\Tests\\cache-" + std::to_string(GetCurrentProcessId());
	assert(CreateDirectoryA(cache.c_str(), nullptr));
	auto window = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"FastDL test", WS_POPUP | WS_MINIMIZE,
		0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
	assert(window && IsIconic(window));

	auto& dl = FastDL::getInstance();
	assert(dl.settings.load(GetModuleHandleW(nullptr)));
	dl.samp.net = &net;
	dl.samp.manager = &active;
	bindStub(dl.samp.tick, &tick);
	bindStub(dl.samp.receive, &receive);
	bindStub(dl.samp.schedule, &schedule);
	bindStub(dl.samp.countMissing, &countMissing);
	bindStub(dl.samp.commit, &commit);
	bindStub(dl.samp.write, &writeChunk);
	bindStub(dl.samp.release, &onRelease);
	bindStub(dl.samp.error, &error);
	dl.samp.close = closeFile;

	game.state = 5;
	game.peer = &game;
	manager.ready = 1;
	manager.models = models;
	if (getenv("FASTDL_TEST_LONG")) Count = LongQueue;
	manager.count = Count;
	manager.state = 2;
	const bool mixed = getenv("FASTDL_TEST_MIXED") != nullptr;
	for (int i = 0; i < Count; ++i)
	{
		models[i] = &rows[i];
		rows[i].length[i % 2] = 4096 + (i % 200) * 701;
		if (mixed && i % 5 == 3) rows[i].length[i % 2] += 1024 * 1024;
		rows[i].crc[i % 2] = i + 1;
	}

	longLock = getenv("FASTDL_TEST_LOCK") != nullptr;
	rateTest = getenv("FASTDL_TEST_RATE");
	assert(dl.initialize(window));
	assert(dl.OnTick(net, nullptr) == 7);
	const bool foreground = getenv("FASTDL_TEST_GAME") != nullptr;
	const auto start = GetTickCount64();
	while (!manager.sentComplete)
	{
		const int before = next;
		if (foreground) dl.OnTick(net, nullptr);
		MSG msg;
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
		peakBatch = std::max(peakBatch, next - before);
		if (lockFile != INVALID_HANDLE_VALUE)
		{
			assert(!manager.sentComplete && dl.OnCountMissing(active, nullptr) > 0);
			if (GetTickCount64() >= unlockAt)
			{
				if (longLock && lastFile.empty()) assert(next >= nextAtLock + 6);
				CloseHandle(lockFile);
				lockFile = INVALID_HANDLE_VALUE;
			}
		}
		assert(GetTickCount64() - start < 42000);
		Sleep(foreground ? 16 : 100);
	}
	assert((foreground || frames == 1) && receives > 0 && finished == Count && next == Count && !releases);
	assert(peakPending > 4 && peakPending <= Settings::MaxPending);
	assert(peakBatch > 1 && peakBatch <= DownloadWindow::MaxBatch);
	if (Count == LongQueue) assert(peakPending > 12);
	if (rateTest)
	{
		assert(longestGap >= 1900 && bool(rows[6].failed) == !strcmp(rateTest, "fail"));
		printf("PASS: URL request gap %llu ms, failed files %u\n", longestGap, rows[6].failed);
	}
	assert(DeleteFileA((cache + "/0x1.dff").c_str()));
	if (longLock) assert(DeleteFileA(lastFile.c_str()));
	assert(RemoveDirectoryA(cache.c_str()));
	puts(longLock ? "PASS: dispatch during long lock and final cache barrier" : "PASS: delayed cache rename");
	printf("PASS: %s files=%d frames=%d ticks=%d elapsed=%llu ms peakPending=%d peakBatch=%d\n",
		foreground ? "game" : "background", finished, frames, receives, GetTickCount64() - start,
		peakPending, peakBatch);
	manager.finished = 1;
	dl.OnTick(net, nullptr);
	disconnectTest = true;
	for (int started = 0; started <= 1; ++started)
	{
		manager.finished = manager.sentComplete = 0;
		manager.state = 2;
		game.state = 5;
		next = finished = 0;
		replies.clear();
		dl.OnTick(net, nullptr);
		Sleep(180);
		receive(net, nullptr);
		if (started) dl.OnSchedule(active, nullptr);
		game.state = 0;
		auto old = active;
		active = nullptr;
		assert(dl.OnTick(net, nullptr) == 7);
		assert(discarded == 1 + started);
		active = old;
	}
	DestroyWindow(window);
	puts("PASS: disconnect releases queued and active files");
}

void testImage(const wchar_t* path)
{
	// Offline mapping only. No imports resolved, no original code executed.
	auto module = LoadLibraryExW(path, nullptr, DONT_RESOLVE_DLL_REFERENCES);
	assert(module);
	SampSymbols symbols;
	assert(symbols.resolve(module));
	assert(symbols.checkCalls());
	assert(!*symbols.manager && !*symbols.net);
	assert(symbols.install());
	assert(!symbols.checkCalls() && !symbols.install());
	FreeLibrary(module);
	puts("PASS: exact client hash, layout, seven call sites and double-install guard");
}
}

int wmain(int argc, wchar_t** argv)
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
	assert(argc >= 2);
	origin = "http://127.0.0.1:" + std::to_string(_wtoi(argv[1]));
	if (argc == 3) testImage(argv[2]);
	testWindow();
	testHttp();
	testGame();
	return 0;
}
