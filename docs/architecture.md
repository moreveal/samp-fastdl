[FastDL](../README.md) / Internals

# Download pipeline

FastDL takes over HTTP transfers after the game server supplies a file URL. The client owns the model list, cache files, validation and progress UI. The built-in six-worker array stays untouched.

## Game thread

[Startup](../src/dllmain.cpp) waits for the GTA window and the client DLL. [SampSymbols](../src/samp/SampSymbols.cpp) checks the supported build and the target of every call before installing the integration on the window thread.

[FastDL](../src/FastDL.cpp) asks the native scheduler to select missing resources. It keeps requests serial until the server supplies a URL. In-band transfers share a single native file and stay on the original path.

A pending URL takes a place in the address queue. Only a URL ready to start needs an HTTP slot. Both queues accumulate time between updates, capped at 100 ms plus one interval. A late update can dispatch at most 11 requests with the fastest setting.

## HTTP workers

[DownloadPool](../src/download/DownloadPool.cpp) starts up to eight workers and adds more when the queue needs them. Each worker reuses a WinHTTP connection handle for matching hosts, ports and schemes. All workers share the session.

Workers receive a URL and expected size. They never own game pointers or SA-MP file handles. Each transfer has a 512 KiB ring buffer, or 32 MiB at 64 active transfers. When a buffer fills, only the producer waits.

The game thread drains up to 2 MiB per frame or 4 MiB per background update. Transfers with data ready can use the unused share of idle transfers. The game writes through its own runtime, then checks length, CRC and file format.

## Load control

[DownloadWindow](../src/download/DownloadWindow.h) measures the time to the first block of HTTP data and estimates the wait for URLs across a batch. It evaluates up to 24 completions at a time.

- Healthy batches increase the transfer limit and shorten the request interval.
- Two slow batches reduce the transfer limit by about a quarter and lengthen the interval by half.
- A network failure halves the limit and doubles the interval, down to four slots and up to 500 ms. A group of simultaneous failures causes one reduction.
- HTTP 429 and 503 pause new URL requests and transfers according to `Retry-After`. The fallback is 30 seconds. A file with no data written gets one retry at the same URL. The queue resumes with one request and holds off on increasing the limits for five seconds.

## Background and cleanup

While a queue is active, a window-thread timer services network receive and downloads if the game is minimized and normal frames have stopped. This path does not run rendering, player updates or input processing.

A temporary Windows file lock can prevent the final rename after native validation. FastDL releases the HTTP slot and retries the rename for up to 15 seconds. The client performs its last completion check after queued transfers and pending renames settle.

A disconnect cancels outstanding transfers and closes queued native files. The [offline tests](testing.md) cover both paths.
