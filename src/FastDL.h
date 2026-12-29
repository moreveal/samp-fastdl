#pragma once
#include "Settings.h"
#include "samp/SampSymbols.h"
#include "download/DownloadPool.h"
#include "download/DownloadWindow.h"

class FastDL
{
private:
	FastDL() = default;

	struct Request
	{
		CDownloadInfo info;
		char url[256];
		bool retried;
	};

	struct Task
	{
		std::shared_ptr<Download> download;
		CDownloadInfo info{};
		bool retried = false;
		size_t buffered = 0;
	};

	struct CacheMove
	{
		CDownloadInfo info;
		ULONGLONG next, deadline;
		DWORD delay;
	};

	DownloadPool mPool;
	DownloadWindow mFlow;
	CDownloadManager* mOwner = nullptr;
	CNetGame* mNet = nullptr;
	CModelInfo** mModels = nullptr;
	DWORD mCount = 0;
	HWND mWindow = nullptr;
	UINT_PTR mTimer = 0;
	ULONGLONG mLastFrame = 0;
	ULONGLONG mNextScan = 0;
	ULONGLONG mStatsTime = 0;
	ULONGLONG mBytes = 0;
	int mCompleted = 0;
	int mErrors = 0;
	int mHttp2 = 0;
	int mPeakActive = 0, mPeakPending = 0, mPeakBatch = 0;
	bool mInTick = false;
	bool mRedirect = false;
	bool mInline = false;
	bool mTail = false;
	bool mInBackground = false;
	bool mRunning = false;
	std::vector<Request> mReady;
	std::vector<Task> mTasks;
	std::vector<CacheMove> mMoves;
	BYTE mBuffer[Download::Capacity];

	bool current() const;
	bool busy() const { return mFlow.pending() || !mReady.empty() || !mTasks.empty() || !mMoves.empty(); }
	void begin(CDownloadManager* manager);
	void reset();
	void queue(CDownloadInfo* info, const char* url, bool retry = false);
	void startQueued(ULONGLONG now);
	void update(CDownloadManager* manager);
	void drain();
	void finish(Task& task, int result);
	void retryMoves(ULONGLONG now);
	void stats(bool final);
	void onReply(CDownloadManager* manager, bool redirect, bool inBand);
	static void CALLBACK OnTimer(HWND, UINT, UINT_PTR id, DWORD);

public:
	static FastDL& getInstance();
	Settings settings;
	SampSymbols samp;
	bool initialize(HWND window);
	void stopUnusedPool();

	static int __fastcall OnTick(CNetGame* net, void*);
	static void __fastcall OnSchedule(CDownloadManager* manager, void*);
	static int __fastcall OnCountMissing(CDownloadManager* manager, void*);
	static void __fastcall OnAssign(CDownloadManager* manager, void*, CDownloadInfo* info, const char* url);
	static void __fastcall OnRedirect(CDownloadManager* manager, void*);
	static void __fastcall OnInline(CDownloadManager* manager, void*);
	static void __fastcall OnReject(CDownloadManager* manager, void*);
};
