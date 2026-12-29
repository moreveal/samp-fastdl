#pragma once
#include "Settings.h"

// Called on the game thread only. Keep the clock injectable for deterministic tests.
class DownloadWindow
{
public:
	static constexpr int MaxBatch = 1 + 100 / Settings::MinInterval;

	void begin(const Settings& settings, ULONGLONG now)
	{
		*this = DownloadWindow{};
		mCeiling = settings.threads;
		mMaxPending = settings.maxPending;
		mAdaptive = settings.adaptive;
		mLimit = mAdaptive ? std::min(8, mCeiling) : mCeiling;
		mPace = settings.interval;
		mMinPace = settings.minInterval;
		mLast = now;
		mCredit = mHttpCredit = mPace;
	}

	// Late WM_TIMER messages can pay for several requests, but never an unlimited burst.
	void advance(ULONGLONG now)
	{
		if (now < mLast) return;
		if (mResume)
		{
			// Start with a single request after a server pause, even on a late tick.
			mResume = 0;
			mLast = now;
		}
		const ULONGLONG cap = 100ULL + mPace;
		mCredit = std::min(cap, mCredit + now - mLast);
		mHttpCredit = std::min(cap, mHttpCredit + now - mLast);
		mLast = now;
	}

	// URL lookahead is bounded separately. Don't reserve an idle HTTP worker
	// while the server is still preparing its reply.
	bool canSend(ULONGLONG now, size_t running, size_t ready) const
	{
		return now >= mResume && mCredit >= mPace && ready + mPending < size_t(pendingLimit()) &&
			running <= size_t(mLimit);
	}

	bool canStart(ULONGLONG now, size_t running) const
	{
		return now >= mResume && mHttpCredit >= mPace && running < size_t(mLimit);
	}

	void sent(ULONGLONG now)
	{
		mCredit -= mPace;
		mSent[(mHead + mPending) % Settings::MaxPending] = now;
		++mPending;
	}

	void replied(ULONGLONG now)
	{
		if (!mPending) return;
		// Estimate queue delay across the whole group, without storing URLs or IDs.
		const auto when = mSent[mHead];
		mHead = (mHead + 1) % Settings::MaxPending;
		--mPending;
		if (when >= mRecover && now >= when) mUrl.add(DWORD(now - when));
	}

	void started() { mHttpCredit -= mPace; }
	int pending() const { return mPending; }
	int limit() const { return mLimit; }
	int pendingLimit() const { return std::min(mMaxPending, std::max(2, mLimit / 2)); }
	DWORD pace() const { return mPace; }
	DWORD latency() const { return mHttp.last; }
	DWORD urlLatency() const { return mUrl.last; }

	void success(ULONGLONG now, DWORD firstByteMs)
	{
		if (now < mRecover) return;
		mHttp.add(firstByteMs);
		if (mHttp.count < std::min(mLimit, 24)) return;

		// GTA can process replies in 100 ms steps while minimized.
		const bool slowUrls = mUrl.sample(200);
		const bool slowHttp = mHttp.sample(100);
		if (!mAdaptive) return;
		if (slowUrls || slowHttp)
		{
			if (++mSlow >= 2)
			{
				mLimit = std::max(4, mLimit * 3 / 4);
				mPace = std::min(Settings::MaxInterval, mPace + mPace / 2);
				if (slowUrls) mUrl.adjust();
				if (slowHttp) mHttp.adjust();
				mSlow = 0;
				mRecover = now + 2000;
			}
			return;
		}
		mSlow = 0;
		if (now < mNextIncrease) return;
		mLimit = std::min(mCeiling, mLimit + std::clamp(mLimit / 2, 2, 16));
		mPace = std::max(mMinPace, mPace - std::max(1UL, mPace / 5));
	}

	void backoff(ULONGLONG now, DWORD retryAfterSeconds = 0)
	{
		// A batch of simultaneous failures should cut the window only once.
		if (mAdaptive && now >= mNextCut)
		{
			mLimit = std::max(4, mLimit / 2);
			mPace = std::min(Settings::MaxInterval, mPace * 2);
			mNextCut = now + 1500;
		}
		mResume = std::max(mResume, now + std::max(250ULL, 1000ULL * retryAfterSeconds));
		mRecover = mResume + 1500;
		if (retryAfterSeconds) mNextIncrease = mResume + 5000;
		mLast = mResume;
		mCredit = mHttpCredit = mPace;
		mHttp.clear();
		mUrl.clear();
		mSlow = 0;
	}

private:
	struct Delay
	{
		ULONGLONG sum = 0;
		int count = 0;
		DWORD last = 0, best = 0;

		void add(DWORD ms) { sum += ms; ++count; }
		void clear() { sum = 0; count = 0; }
		void adjust() { best += (last - best) / 4; }

		bool sample(DWORD tolerance)
		{
			if (!count) return false;
			last = DWORD(sum / count);
			clear();
			if (!best || last < best) best = std::max(1UL, last);
			return last > best + std::max(tolerance, best / 2);
		}
	};

	Delay mHttp, mUrl;
	std::array<ULONGLONG, Settings::MaxPending> mSent{};
	int mHead = 0, mPending = 0;
	bool mAdaptive = true;
	int mCeiling = 0, mLimit = 0, mMaxPending = 0;
	int mSlow = 0;
	DWORD mPace = 0, mMinPace = 0;
	ULONGLONG mCredit = 0, mHttpCredit = 0, mLast = 0;
	ULONGLONG mResume = 0, mRecover = 0, mNextCut = 0, mNextIncrease = 0;
};
