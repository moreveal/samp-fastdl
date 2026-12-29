#include "pch.h"
#include "FastDL.h"

namespace {
constexpr int Connected = 5;
constexpr int Waiting = 1;
constexpr int Ready = 2;
constexpr DWORD TickInterval = 20;
constexpr size_t MaxDelayed = 32;
// In-flight transfers may all receive Retry-After on the same tick.
constexpr size_t QueueCapacity = Settings::MaxPending + Settings::MaxThreads;

bool validRow(CDownloadManager* manager, const CDownloadInfo& info)
{
	if (!manager->models || info.index >= manager->count || info.type < 1 || info.type > 2)
		return false;
	const auto row = manager->models[info.index];
	return row && row->crc[info.type - 1] == info.crc && row->length[info.type - 1] == info.expected;
}

bool cacheName(const CDownloadInfo& info, char (&path)[MAX_PATH])
{
	const auto slash = strrchr(info.tempName, '/');
	if (!slash || slash == info.tempName) return false;
	return _snprintf_s(path, _TRUNCATE, "%.*s\\0x%X.%s", int(slash - info.tempName),
		info.tempName, info.crc, info.type == 1 ? "dff" : "txd") > 0;
}
}

FastDL& FastDL::getInstance()
{
	// Workers live with the ASI. Never join network threads under the loader lock.
	static auto* instance = new FastDL;
	return *instance;
}

bool FastDL::initialize(HWND window)
{
	mWindow = window;
	mReady.reserve(QueueCapacity);
	mTasks.reserve(Settings::MaxThreads);
	mMoves.reserve(MaxDelayed + Settings::MaxThreads);
	if (!mPool.start(settings.threads)) return false;
	mRunning = true;
	return true;
}

void FastDL::stopUnusedPool()
{
	mRunning = false;
	mPool.stop();
}

bool FastDL::current() const
{
	return mOwner && mNet && *samp.net == mNet && *samp.manager == mOwner &&
		mNet->state == Connected && mNet->peer && mOwner->models == mModels &&
		mOwner->count == mCount && mOwner->ready && !mOwner->finished && !mOwner->nativeWorkers;
}

void FastDL::begin(CDownloadManager* manager)
{
	mOwner = manager;
	mNet = *samp.net;
	mModels = manager->models;
	mCount = manager->count;
	mStatsTime = GetTickCount64();
	mFlow.begin(settings, mStatsTime);
	if (settings.background && !mTimer)
		mTimer = SetTimer(nullptr, 0, TickInterval, OnTimer);
	Log("queue started: rows=%u threads=%d interval=%ums min=%ums timer=%s adaptive=%d maxPending=%d",
		mCount, settings.threads, settings.interval, settings.minInterval, mTimer ? "yes" : "no",
		settings.adaptive, settings.maxPending);
}

void FastDL::reset()
{
	if (mTimer) KillTimer(nullptr, mTimer);
	mTimer = 0;
	if (mOwner) stats(true);
	for (const auto& job : mReady)
		if (job.info.file) samp.close(job.info.file);
	mReady.clear();
	for (auto& task : mTasks)
	{
		task.download->cancel();
		if (task.info.file) samp.close(task.info.file);
	}
	mTasks.clear();
	mMoves.clear();
	mOwner = nullptr;
	mNet = nullptr;
	mModels = nullptr;
	mCount = 0;
	mFlow = DownloadWindow{};
	mRedirect = mInline = mTail = mInBackground = false;
	mNextScan = 0;
	mPeakActive = mPeakPending = mPeakBatch = 0;
	mBytes = 0;
	mCompleted = mErrors = mHttp2 = 0;
}

void FastDL::stats(bool final)
{
	const auto now = GetTickCount64();
	const auto elapsed = now - mStatsTime;
	if (!final && elapsed < 5000) return;
	Log("%s +%d files, %.1f KiB/s, http2=%d failed=%d active=%u pending=%d ready=%u "
		"files/s=%.2f window=%d urls=%d pace=%ums ttfb=%ums urlWait=%ums "
		"peakActive=%d peakPending=%d batch=%d moves=%u",
		final ? "end" : (mInBackground ? "background" : "game"), mCompleted,
		elapsed ? double(mBytes) * 1000.0 / (1024.0 * elapsed) : 0.0,
		mHttp2, mErrors, unsigned(mTasks.size()), mFlow.pending(), unsigned(mReady.size()),
		elapsed ? mCompleted * 1000.0 / elapsed : 0.0, mFlow.limit(), mFlow.pendingLimit(),
		mFlow.pace(), mFlow.latency(), mFlow.urlLatency(), mPeakActive, mPeakPending, mPeakBatch, unsigned(mMoves.size()));
	mPeakActive = int(mTasks.size());
	mPeakPending = mFlow.pending();
	mPeakBatch = 0;
	mStatsTime = now;
	mBytes = 0;
	mCompleted = mErrors = mHttp2 = 0;
}

int __fastcall FastDL::OnTick(CNetGame* net, void*)
{
	auto& dl = getInstance();
	if (dl.mInTick) return 0;
	dl.mInTick = true;
	dl.mLastFrame = GetTickCount64();
	if (dl.mOwner && !dl.current()) dl.reset();
	if (dl.mInBackground)
	{
		dl.mInBackground = false;
		Log("game tick resumed");
	}
	const int result = dl.samp.tick(net);
	if (dl.mOwner && !dl.current()) dl.reset();
	dl.mInTick = false;
	return result;
}

void CALLBACK FastDL::OnTimer(HWND, UINT, UINT_PTR id, DWORD)
{
	auto& dl = getInstance();
	if (id != dl.mTimer || dl.mInTick || GetTickCount64() - dl.mLastFrame < 120) return;
	if (!dl.current())
	{
		dl.reset();
		return;
	}
	if (!IsIconic(dl.mWindow)) return;

	// WM_TIMER is dispatched by GTA's message loop on its own thread.
	// Only service receive + downloads. No rendering, player sync or input.
	dl.mInTick = true;
	if (!dl.mInBackground) Log("background tick started");
	dl.mInBackground = true;
	dl.samp.receive(dl.mNet);
	if (dl.current()) dl.update(dl.mOwner);
	else dl.reset();
	dl.mInTick = false;
}

void __fastcall FastDL::OnSchedule(CDownloadManager* manager, void*)
{
	auto& dl = getInstance();
	if (dl.mOwner && !dl.current()) dl.reset();
	if (!dl.mRunning || !manager || manager != *dl.samp.manager || manager->nativeWorkers ||
		!manager->ready || !manager->models || !manager->count || manager->finished ||
		!*dl.samp.net || (*dl.samp.net)->state != Connected)
	{
		if (manager) dl.samp.schedule(manager);
		return;
	}
	if (!dl.mOwner) dl.begin(manager);
	dl.update(manager);
}

int __fastcall FastDL::OnCountMissing(CDownloadManager* manager, void*)
{
	// Native commit marks a row present even if Windows refused its rename.
	// Defer the final check until the cache is ready, then let SA-MP count it.
	auto& dl = getInstance();
	if (manager == dl.mOwner && dl.busy()) return 1;
	return dl.samp.countMissing(manager);
}

void FastDL::update(CDownloadManager* manager)
{
	retryMoves(GetTickCount64());
	drain();
	stats(false);
	if (manager->sentComplete || mMoves.size() >= MaxDelayed) return;
	const auto now = GetTickCount64();
	mFlow.advance(now);
	startQueued(now);
	if (now < mNextScan || !mFlow.canSend(now, mTasks.size(), mReady.size())) return;

	// Requests sent via the game channel share a single native file.
	// Pipeline only after the server has actually supplied a URL.
	if (mInline && !manager->inBand.file && manager->state == Ready) mInline = false;
	if (mInline || (!mRedirect && mFlow.pending())) return;
	if (mTail && busy()) return;
	// GTA may dispatch only one timer per 100 ms. Spend accumulated time in
	// bounded batches instead of assuming every 20 ms timer was delivered.
	int batch = 0;
	while (batch < DownloadWindow::MaxBatch && mFlow.canSend(now, mTasks.size(), mReady.size()))
	{
		if (mRedirect && manager->state == Waiting) manager->state = Ready;
		if (manager->state != Ready) break;

		samp.schedule(manager);
		if (manager->state != Waiting)
		{
			// Let transfers finish before doing another full manifest scan.
			mTail = true;
			mNextScan = now + 100;
			break;
		}
		mFlow.sent(now);
		++batch;
		mTail = false;
		if (!mRedirect) break;
	}
	mPeakBatch = std::max(mPeakBatch, batch);
	mPeakPending = std::max(mPeakPending, mFlow.pending());
}

void FastDL::onReply(CDownloadManager* manager, bool redirect, bool inBand)
{
	if (manager != mOwner || !current())
	{
		samp.release(manager);
		return;
	}
	const auto now = GetTickCount64();
	mFlow.replied(now);
	if (!redirect && !inBand) mFlow.backoff(now);
	if (redirect) mRedirect = true;
	if (inBand)
	{
		mInline = true;
		mRedirect = false;
	}
}

void __fastcall FastDL::OnRedirect(CDownloadManager* manager, void*)
{
	getInstance().onReply(manager, true, false);
}

void __fastcall FastDL::OnInline(CDownloadManager* manager, void*)
{
	getInstance().onReply(manager, false, true);
}

void __fastcall FastDL::OnReject(CDownloadManager* manager, void*)
{
	getInstance().onReply(manager, false, false);
}

void __fastcall FastDL::OnAssign(CDownloadManager* manager, void*, CDownloadInfo* info, const char* url)
{
	auto& dl = getInstance();
	if (dl.mOwner != manager || !dl.current())
	{
		dl.samp.assign(manager, info, url);
		return;
	}
	dl.queue(info, url);
}

void FastDL::queue(CDownloadInfo* info, const char* url, bool retry)
{
	if (!validRow(mOwner, *info))
	{
		if (info->file) samp.close(info->file);
		++mErrors;
		Log("stale manifest row");
		return;
	}
	if (!url || strnlen(url, 256) == 256 || mReady.size() >= QueueCapacity)
	{
		++mErrors;
		samp.error(mOwner, info, ERROR_INVALID_DATA, "bad URL or full queue");
		return;
	}
	Request job{ *info, {}, retry };
	strcpy_s(job.url, url);
	if (retry) mReady.insert(mReady.begin(), job);
	else mReady.push_back(job);
}

void FastDL::startQueued(ULONGLONG now)
{
	while (!mReady.empty() && mFlow.canStart(now, mTasks.size()))
	{
		auto job = mReady.front();
		mReady.erase(mReady.begin());
		if (!validRow(mOwner, job.info))
		{
			if (job.info.file) samp.close(job.info.file);
			++mErrors;
			continue;
		}
		mFlow.started();
		try
		{
			auto file = std::make_shared<Download>(job.url, job.info.expected);
			if (mPool.add(file))
			{
				mTasks.push_back({std::move(file), job.info, job.retried});
				mPeakActive = std::max(mPeakActive, int(mTasks.size()));
				continue;
			}
		}
		catch (...)
		{
			Log("allocation failed");
		}
		++mErrors;
		mFlow.backoff(now);
		samp.error(mOwner, &job.info, ERROR_NOT_ENOUGH_MEMORY, "queue full");
	}
}

void FastDL::finish(Task& task, int result)
{
	auto& info = task.info;
	if (result)
	{
		const auto delay = task.download->retryAfter();
		mFlow.backoff(GetTickCount64(), delay);
		// No partial writes or new game requests. Retry the same URL once after the pause.
		if ((result == 429 || result == 503) && delay && !task.retried && !info.received && info.file)
		{
			Log("HTTP %d crc=%08X retry after %us", result, info.crc, delay);
			queue(&info, task.download->url(), true);
			return;
		}
		Log("download error=%d type=%u crc=%08X pause=%us", result, info.type, info.crc, delay);
		samp.error(mOwner, &info, result, "HTTP");
		++mErrors;
		return;
	}

	// SA-MP closes the file, checks length, CRC, DFF/TXD format and publishes it.
	samp.commit(mOwner, &info);
	const auto row = mOwner->models[info.index];
	if (!row->present[info.type - 1] || row->failed)
	{
		mFlow.backoff(GetTickCount64());
		++mErrors;
		Log("native validation failed crc=%08X", info.crc);
		return;
	}
	const auto now = GetTickCount64();
	mFlow.success(now, task.download->firstByteMs());
	if (task.download->http2()) ++mHttp2;

	char path[MAX_PATH]{};
	if (cacheName(info, path) && GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
	{
		// Release the HTTP slot and its buffer even when the file is temporarily locked.
		mMoves.push_back({ info, now + 100, now + 15000, 100 });
		return;
	}
	++mCompleted;
}

void FastDL::retryMoves(ULONGLONG now)
{
	for (auto it = mMoves.begin(); it != mMoves.end();)
	{
		if (now < it->next)
		{
			++it;
			continue;
		}
		auto& info = it->info;
		if (!validRow(mOwner, info))
		{
			it = mMoves.erase(it);
			continue;
		}

		char path[MAX_PATH]{};
		WIN32_FILE_ATTRIBUTE_DATA data{};
		DWORD error = ERROR_INVALID_DATA;
		bool moved = false;
		if (info.received == info.expected && info.checksum == info.crc && cacheName(info, path))
		{
			if (!GetFileAttributesExA(info.tempName, GetFileExInfoStandard, &data))
				error = GetLastError();
			else if (!data.nFileSizeHigh && data.nFileSizeLow == info.expected)
			{
				moved = MoveFileA(info.tempName, path) != FALSE;
				if (!moved) error = GetLastError();
			}
		}

		if (moved)
		{
			++mCompleted;
			Log("cache move recovered crc=%08X", info.crc);
		}
		else if (now < it->deadline && (error == ERROR_SHARING_VIOLATION ||
			error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED))
		{
			it->delay = std::min(1000UL, it->delay * 2);
			it->next = std::min(it->deadline, now + it->delay);
			++it;
			continue;
		}
		else
		{
			++mErrors;
			Log("cache move failed crc=%08X win32=%u", info.crc, error);
			mOwner->models[info.index]->present[info.type - 1] = 0;
			samp.error(mOwner, &info, ERROR_WRITE_FAULT, "cache move");
		}
		it = mMoves.erase(it);
	}
}

void FastDL::drain()
{
	if (mTasks.empty()) return;
	// Reserve a fair share, then let busy transfers use idle workers' space.
	size_t budget = (mInBackground ? 4096u : 2048u) * 1024;
	const auto share = budget / mTasks.size();
	size_t large = 0;
	for (auto& task : mTasks)
	{
		task.buffered = task.download->buffered();
		if (task.buffered > share) ++large;
		else budget -= task.buffered;
	}
	const auto chunk = large ? budget / large : share;
	for (auto it = mTasks.begin(); it != mTasks.end();)
	{
		auto& task = *it;
		if (!validRow(mOwner, task.info))
		{
			task.download->cancel();
			if (task.info.file) samp.close(task.info.file);
			it = mTasks.erase(it);
			continue;
		}
		const auto count = task.buffered ? task.download->read(mBuffer, std::min(task.buffered, chunk)) : 0;
		if (count)
		{
			samp.write(mOwner, &task.info, mBuffer, count);
			mBytes += count;
		}

		const int result = task.download->result();
		if (result != Download::Pending)
		{
			finish(task, result);
			it = mTasks.erase(it);
		}
		else ++it;
	}
}
