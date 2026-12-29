#pragma once

// No game pointers or CRT handles cross into the HTTP threads.
class Download
{
	friend class DownloadPool;

public:
	static constexpr size_t BlockSize = 64 * 1024;
	static constexpr size_t Capacity = BlockSize * 8;
	static constexpr int Pending = -1;

	Download(const char* url, DWORD expected);
	void cancel();
	size_t buffered() const;
	size_t read(BYTE* dest, size_t capacity = BlockSize);
	int result() const;
	bool http2() const { return mHttp2; }
	DWORD retryAfter() const { return mRetryAfter; }
	DWORD firstByteMs() const { return mFirstByteMs; }
	const char* url() const { return mUrl.c_str(); }

private:
	bool write(const BYTE* data, size_t count);
	void finish(int error);

	const std::string mUrl;
	const DWORD mExpected;
	std::atomic<bool> mCancelled{false};
	bool mHttp2 = false;
	DWORD mRetryAfter = 0;
	DWORD mFirstByteMs = 0;

	mutable std::mutex mMutex;
	std::condition_variable mSpace;
	std::array<BYTE, Capacity> mData;
	size_t mStart = 0;
	size_t mUsed = 0;
	int mResult = Pending;
};

class DownloadPool
{
public:
	~DownloadPool();
	bool start(int threads);
	bool add(const std::shared_ptr<Download>& file);
	void stop();

private:
	struct Connection;
	void worker();
	int transfer(Connection& connection, Download& file);

	HINTERNET mSession = nullptr;
	std::mutex mMutex;
	std::condition_variable mWake;
	std::deque<std::shared_ptr<Download>> mQueue;
	std::vector<std::thread> mThreads;
	std::vector<std::shared_ptr<Download>> mActive;
	size_t mLimit = 0;
	bool mStopping = false;
};
