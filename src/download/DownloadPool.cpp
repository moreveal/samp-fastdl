#include "pch.h"
#include "DownloadPool.h"
#include "Settings.h"

namespace {
struct InternetHandle
{
	HINTERNET handle = nullptr;

	InternetHandle() = default;
	InternetHandle(const InternetHandle&) = delete;
	InternetHandle& operator=(const InternetHandle&) = delete;
	~InternetHandle() { reset(); }

	void reset(HINTERNET next = nullptr)
	{
		if (handle) WinHttpCloseHandle(handle);
		handle = next;
	}
};

struct Address
{
	std::wstring host, path;
	INTERNET_PORT port = 0;
	bool secure = false;

	bool parse(const std::string& url)
	{
		wchar_t text[512]{};
		if (url.empty() || url.size() > 255 || url.find_first_of("\r\n\t") != std::string::npos) return false;
		if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, url.c_str(), -1, text, _countof(text))) return false;

		URL_COMPONENTS parts{};
		parts.dwStructSize = sizeof(parts);
		parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
		parts.dwUserNameLength = parts.dwPasswordLength = DWORD(-1);
		if (!WinHttpCrackUrl(text, 0, 0, &parts) || !parts.dwHostNameLength) return false;
		if (parts.dwUserNameLength || parts.dwPasswordLength || wcschr(text, L'#')) return false;
		if (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS) return false;

		host.assign(parts.lpszHostName, parts.dwHostNameLength);
		if (parts.dwUrlPathLength) path.assign(parts.lpszUrlPath, parts.dwUrlPathLength);
		if (path.empty()) path = L"/";
		if (parts.dwExtraInfoLength) path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
		port = parts.nPort;
		secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
		return true;
	}
};

bool setOption(HINTERNET handle, DWORD option, DWORD value)
{
	return WinHttpSetOption(handle, option, &value, sizeof(value)) != FALSE;
}

DWORD getHeader(HINTERNET request, DWORD name)
{
	DWORD value = 0, length = sizeof(value);
	if (!WinHttpQueryHeaders(request, name | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &value, &length, nullptr))
		return 0;
	return value;
}

DWORD retrySeconds(HINTERNET request)
{
	wchar_t text[128]{};
	DWORD size = sizeof(text);
	if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, L"Retry-After", text, &size, nullptr))
		return 30;
	wchar_t* end = nullptr;
	const auto seconds = wcstoul(text, &end, 10);
	if (end != text && !*end) return std::clamp(seconds, 1UL, 86400UL);
	SYSTEMTIME date{};
	FILETIME when{}, now{};
	if (!WinHttpTimeToSystemTime(text, &date) || !SystemTimeToFileTime(&date, &when)) return 30;
	GetSystemTimeAsFileTime(&now);
	const auto delta = (ULONGLONG(when.dwHighDateTime) << 32 | when.dwLowDateTime);
	const auto current = (ULONGLONG(now.dwHighDateTime) << 32 | now.dwLowDateTime);
	return delta > current ? DWORD(std::min(86400ULL, (delta - current + 9999999) / 10000000)) : 1;
}
}

struct DownloadPool::Connection
{
	InternetHandle server;
	std::wstring host;
	INTERNET_PORT port = 0;
	bool secure = false;

	bool open(HINTERNET session, const Address& address)
	{
		if (server.handle && port == address.port && secure == address.secure &&
			_wcsicmp(host.c_str(), address.host.c_str()) == 0) return true;

		host = address.host;
		port = address.port;
		secure = address.secure;
		server.reset(WinHttpConnect(session, host.c_str(), port, 0));
		return server.handle != nullptr;
	}
};

Download::Download(const char* url, DWORD expected) : mUrl(url), mExpected(expected)
{
}

void Download::cancel()
{
	{
		std::lock_guard lock(mMutex);
		mCancelled = true;
	}
	mSpace.notify_all();
}

bool Download::write(const BYTE* data, size_t count)
{
	std::unique_lock lock(mMutex);
	mSpace.wait(lock, [&] { return mCancelled || mData.size() - mUsed >= count; });
	if (mCancelled) return false;

	const auto pos = (mStart + mUsed) % mData.size();
	const auto first = std::min(count, mData.size() - pos);
	memcpy(mData.data() + pos, data, first);
	if (first < count) memcpy(mData.data(), data + first, count - first);
	mUsed += count;
	return true;
}

size_t Download::buffered() const
{
	std::lock_guard lock(mMutex);
	return mUsed;
}

size_t Download::read(BYTE* dest, size_t capacity)
{
	std::unique_lock lock(mMutex);
	const auto size = std::min(mUsed, capacity);
	if (!size) return 0;
	const auto first = std::min(size, mData.size() - mStart);
	memcpy(dest, mData.data() + mStart, first);
	if (first < size) memcpy(dest + first, mData.data(), size - first);
	mStart = (mStart + size) % mData.size();
	mUsed -= size;
	lock.unlock();
	mSpace.notify_one();
	return size;
}

void Download::finish(int error)
{
	std::lock_guard lock(mMutex);
	mResult = error;
}

int Download::result() const
{
	std::lock_guard lock(mMutex);
	return mUsed ? Pending : mResult;
}

bool DownloadPool::start(int threads)
{
	if (mSession || threads < 1 || threads > Settings::MaxThreads) return false;
	mSession = WinHttpOpen(L"SAMP/0.3", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
	if (!mSession) return false;

	mStopping = false;
	WinHttpSetTimeouts(mSession, 5000, 7000, 10000, 20000);
	setOption(mSession, WINHTTP_OPTION_CONNECT_RETRIES, 1);
	setOption(mSession, WINHTTP_OPTION_MAX_CONNS_PER_SERVER, threads);
	setOption(mSession, WINHTTP_OPTION_MAX_CONNS_PER_1_0_SERVER, threads);
	setOption(mSession, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, WINHTTP_PROTOCOL_FLAG_HTTP2);
	try
	{
		mLimit = threads;
		mThreads.reserve(threads);
		mActive.reserve(threads);
		for (int i = 0; i < std::min(8, threads); ++i)
			mThreads.emplace_back(&DownloadPool::worker, this);
	}
	catch (...)
	{
		stop();
		return false;
	}
	return true;
}

DownloadPool::~DownloadPool()
{
	stop();
}

void DownloadPool::stop()
{
	{
		std::lock_guard lock(mMutex);
		mStopping = true;
		for (auto& file : mActive) file->cancel();
		for (auto& file : mQueue)
		{
			file->cancel();
			file->finish(ERROR_CANCELLED);
		}
		mQueue.clear();
	}
	mWake.notify_all();
	for (auto& thread : mThreads) thread.join();
	mThreads.clear();
	if (mSession) WinHttpCloseHandle(mSession);
	mSession = nullptr;
}

bool DownloadPool::add(const std::shared_ptr<Download>& file)
{
	{
		std::lock_guard lock(mMutex);
		if (mStopping || !mSession || mQueue.size() >= Settings::MaxThreads) return false;
		// Avoid reserving the stacks for all 64 workers on every GTA startup.
		if (mThreads.size() < mLimit && mActive.size() + mQueue.size() >= mThreads.size())
		{
			try
			{
				mThreads.emplace_back(&DownloadPool::worker, this);
			}
			catch (...)
			{
				mLimit = mThreads.size();
				Log("worker limit reduced to %u", unsigned(mLimit));
			}
		}
		mQueue.push_back(file);
	}
	mWake.notify_one();
	return true;
}

void DownloadPool::worker()
{
	Connection connection;
	for (;;)
	{
		std::shared_ptr<Download> file;
		{
			std::unique_lock lock(mMutex);
			mWake.wait(lock, [&] { return mStopping || !mQueue.empty(); });
			if (mStopping) return;
			file = std::move(mQueue.front());
			mQueue.pop_front();
			mActive.push_back(file);
		}

		int error = ERROR_CANCELLED;
		try
		{
			if (!file->mCancelled) error = transfer(connection, *file);
		}
		catch (...)
		{
			error = ERROR_NOT_ENOUGH_MEMORY;
		}
		file->finish(error);
		std::lock_guard lock(mMutex);
		mActive.erase(std::find(mActive.begin(), mActive.end(), file));
	}
}

int DownloadPool::transfer(Connection& connection, Download& file)
{
	const auto start = GetTickCount64();
	Address address;
	if (!address.parse(file.mUrl)) return ERROR_WINHTTP_INVALID_URL;
	if (!connection.open(mSession, address)) return GetLastError();

	// Keep the WinHTTP session and connection. Only the request is per file.
	InternetHandle request;
	const DWORD flags = WINHTTP_FLAG_ESCAPE_DISABLE | (address.secure ? WINHTTP_FLAG_SECURE : 0);
	request.reset(WinHttpOpenRequest(connection.server.handle, L"GET", address.path.c_str(),
		nullptr, nullptr, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
	auto handle = request.handle;
	if (!handle) return GetLastError();

	if (!setOption(handle, WINHTTP_OPTION_DISABLE_FEATURE,
		WINHTTP_DISABLE_AUTHENTICATION | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS))
		return GetLastError();
	setOption(handle, WINHTTP_OPTION_DECOMPRESSION, WINHTTP_DECOMPRESSION_FLAG_ALL);
	if (!WinHttpSendRequest(handle, nullptr, 0, nullptr, 0, 0, 0) ||
		!WinHttpReceiveResponse(handle, nullptr)) return GetLastError();

	const DWORD status = getHeader(handle, WINHTTP_QUERY_STATUS_CODE);
	if (status != 200)
	{
		if (status == 429 || status == 503)
		{
			file.mRetryAfter = retrySeconds(handle);
		}
		return status ? int(status) : ERROR_WINHTTP_INVALID_SERVER_RESPONSE;
	}

	DWORD protocol = 0, size = sizeof(protocol);
	if (WinHttpQueryOption(handle, WINHTTP_OPTION_HTTP_PROTOCOL_USED, &protocol, &size))
		file.mHttp2 = (protocol & WINHTTP_PROTOCOL_FLAG_HTTP2) != 0;

	BYTE data[Download::BlockSize];
	DWORD total = 0;
	while (!file.mCancelled)
	{
		DWORD count = 0;
		if (!WinHttpReadData(handle, data, sizeof(data), &count)) return GetLastError();
		if (!count) return total == file.mExpected ? ERROR_SUCCESS : ERROR_HANDLE_EOF;
		if (count > file.mExpected - total) return ERROR_BAD_LENGTH;
		if (!total) file.mFirstByteMs = DWORD(GetTickCount64() - start);
		if (!file.write(data, count)) break;
		total += count;
	}
	return ERROR_CANCELLED;
}
