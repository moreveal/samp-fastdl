[FastDL](../README.md) / Tests and benchmarks

# Testing FastDL

The standard test suite uses a temporary HTTP server on `127.0.0.1`, a small Win32 window and a simulated game loop. It runs without a game install or an external server. You need Python 3 and Visual Studio with the x86 C++ toolchain.

## Run locally

From the repository root in Command Prompt, run the following command.

```bat
tests\run.cmd
```

The test checks pacing, connection reuse, concurrency, error handling, file sizes, compression, cancellation, cache renames and background progress. To exercise a different scenario, set one of these variables before running the test.

| Variable | Scenario |
| --- | --- |
| `FASTDL_TEST_GAME=1` | Run an active frame every 16 ms. |
| `FASTDL_TEST_LONG=1` | Download 600 files instead of 200. |
| `FASTDL_TEST_MIXED=1` | Add 1 MiB to every fifth file. |
| `FASTDL_TEST_LOCK=1` | Lock the first and last cache files for 1.7 seconds each. |
| `FASTDL_TEST_RATE=1` | Respond with HTTP 429, wait two seconds and accept one retry. |
| `FASTDL_TEST_RATE=fail` | Respond with HTTP 503 twice and check that retries stop. |

Clear a variable with a command such as `set FASTDL_TEST_RATE=` before the next scenario.

## Optional client checks

After a [Release build](../README.md#build), use your own copy of the supported client to verify its layout and the actual ASI startup sequence.

```bat
tests\run.cmd "%LOCALAPPDATA%\mp.open.launcher\samp\0.3.DL\samp.dll"
tests\host.cmd
```

The second command builds a small test host named `gta_sa.exe` under `Output\Tests\Host`. It loads FastDL and maps the client DLL without running its code. If a 0.3.7-R3 installation is present, the test also checks that FastDL stays disabled there. No files from the game are distributed with these tests.

## Benchmark

The test server delays each HTTP response by 650 ms. The simulated game server returns an address after 150 ms. File sizes range from 4,096 to 143,595 bytes and repeat three times in the longer run.

In the minimized test, one initial game frame starts the queue. The window then processes messages every 100 ms without another frame. In the foreground test the game loop runs every 16 ms.

```bat
set FASTDL_TEST_LONG=1
set FASTDL_TEST_GAME=
tests\run.cmd
set FASTDL_TEST_GAME=1
tests\run.cmd
set FASTDL_TEST_GAME=
set FASTDL_TEST_LONG=
```

Elapsed time for one run per scenario, using each release's default settings.

| Window | Files | v0.1.0 | v0.2.0 | v0.3.0 |
| --- | ---: | ---: | ---: | ---: |
| In focus | 200 | 13.70 s | 7.03 s | **5.52 s** |
| Minimized | 200 | 21.41 s | 7.58 s | **6.16 s** |
| In focus | 600 | — | 17.02 s | **9.64 s** |
| Minimized | 600 | — | 17.66 s | **10.61 s** |

The local server counted 64 TCP connections for 600 requests in both v0.3.0 runs, with 64 transfers active at peak. These results measure the queue under fixed delays. A live server controls when it supplies URLs and how quickly it sends the files.
