![SA-MP FastDL — Parallel model and texture downloads](docs/banner.svg)

**[Download v0.3.0 for Windows x86](https://github.com/moreveal/samp-fastdl/releases/download/v0.3.0/FastDL-0.3.0-win32.zip)** · [Configuration](docs/configuration.md) · [Benchmarks](docs/testing.md) · [How it works](docs/architecture.md)

FastDL is an ASI plugin for **SA-MP 0.3.DL-R1**. It speeds up the *Updating models* step by downloading server-provided DFF models and TXD textures in parallel. SA-MP still chooses the files, checks their size, CRC and format, and writes them to its cache.

- **Adaptive downloads.** Start with 8 slots and scale up to 64 as long as the server responds promptly.
- **Connection reuse.** Workers share a WinHTTP session and reuse connections where the host permits it. HTTP/2 is supported.
- **Background progress.** Minimize GTA during *Updating models* and the queue keeps moving while the game processes window messages.

## Install

1. Close GTA and make sure an ASI loader is installed.
2. Extract **both** files from the [release ZIP](https://github.com/moreveal/samp-fastdl/releases/latest) next to `gta_sa.exe`. Replace the INI when upgrading to pick up the new defaults.
3. Select **0.3.DL** in the open.mp launcher and connect to a server that uses downloadable models.

```text
GTA San Andreas/
├── gta_sa.exe
├── FastDL.asi
└── FastDL.ini
```

Look for `FastDL loaded` in `FastDL.log`. The plugin writes `queue started` when SA-MP prepares the download list. To disable FastDL, set `Enabled=0` in [FastDL.ini](config/FastDL.ini) and restart GTA.

> [!IMPORTANT]
> FastDL supports one specific 32-bit build of SA-MP 0.3.DL-R1. It stays inactive if the client build differs, another mod has changed the same calls, or an artwork proxy is configured. [Check your client build](docs/configuration.md#client-compatibility).

## Performance

Time to finish a **600-file queue** on a local HTTP server with a simulated game client. Lower is better.

| Window | v0.2.0 | v0.3.0 | Time saved |
| --- | ---: | ---: | ---: |
| In focus | 17.02 s | **9.64 s** | 43% |
| Minimized | 17.66 s | **10.61 s** | 40% |

Each run used a 150 ms delay for file addresses and a 650 ms delay for HTTP responses. The figures compare two FastDL releases. Live results depend on the server, connection and file sizes. [Reproduce the benchmark](docs/testing.md#benchmark).

## Build

Open [FastDL.sln](FastDL.sln) in Visual Studio 2022 or 2026 with **Desktop development with C++** and a Windows SDK installed. Select **Release | x86** or run the following in a Developer Command Prompt.

```bat
msbuild FastDL.sln /m /p:Configuration=Release /p:Platform=x86
```

The build produces `Output\Release\FastDL.asi` and `Output\Release\FastDL.ini`. Run `tests\run.cmd` with Python 3 installed for a [local smoke test](docs/testing.md).

| Directory | Contents |
| --- | --- |
| [src/](src) | Plugin startup, game-thread scheduling and settings |
| [src/download/](src/download) | WinHTTP workers, ring buffers and adaptive pacing |
| [src/samp/](src/samp) | Client structures, build checks and integration points |
| [config/](config) | Default INI distributed with the plugin |
| [tests/](tests) | Local HTTP server, simulated game loop and ASI startup checks |
