[FastDL](../README.md) / Configuration

# Configuration

Edit `FastDL.ini` next to `FastDL.asi` while the game is closed. Settings are read on startup. The [shipped INI](../config/FastDL.ini) is the recommended starting point.

| Setting | Default | Range | Purpose |
| --- | ---: | --- | --- |
| `Enabled` | 1 | 0 or 1 | Load the plugin on the next launch. |
| `Adaptive` | 1 | 0 or 1 | Adjust the number of transfers and the request interval. |
| `Threads` | 64 | 7–64 | Cap concurrent HTTP transfers. Workers are created on demand. |
| `MaxPending` | 24 | 1–24 | Limit outstanding URL requests and URLs waiting for a worker. |
| `RequestInterval` | 25 | 10–500 ms | Set the starting interval. With adaptation off, this is the fixed interval. |
| `MinInterval` | 10 | 10 ms to `RequestInterval` | Set the fastest average pace allowed during ramp-up. |
| `Background` | 1 | 0 or 1 | Service downloads while GTA is minimized. |
| `Log` | 1 | 0 or 1 | Write queue summaries and errors to `FastDL.log`. |

With the defaults, the queue starts at 8 transfer slots and 4 addresses. As healthy batches complete, the interval can fall from 25 to 10 ms. Slow responses and errors reduce the load. A configured limit is a ceiling. Short downloads may never need all 64 workers.

If the host repeatedly returns HTTP 429 or 503, try `Threads=16` and `MinInterval=25`. Server pauses remain in effect even with `Adaptive=0`.

## Client compatibility

FastDL checks the file hash, PE layout and seven call sites before activating. The supported **SA-MP 0.3.DL-R1** DLL has this SHA-256 digest.

```text
bccdb297464bd382625635be25585df07a8fa6668bc0015650708e3eb4ffcd4b
```

For the default open.mp launcher path, check the installed file in PowerShell.

```powershell
Get-FileHash -Algorithm SHA256 "$env:LOCALAPPDATA\mp.open.launcher\samp\0.3.DL\samp.dll"
```

If the hash differs, FastDL leaves the client unchanged. The game executable and client DLL are never rewritten on disk. Keep the ASI loaded until the game exits.

## Reading the log

Summaries cover the previous five seconds, plus a final partial interval when the queue closes. URLs and chat messages stay out of the log.

| Field | Meaning |
| --- | --- |
| `game` / `background` / `end` | Game loop, minimized-window timer or final summary |
| `+N files`, `files/s`, `KiB/s` | Completed files, completion rate and bytes delivered to the game per second in KiB |
| `active`, `pending`, `ready` | Active downloads, outstanding URL requests and queued URLs |
| `window`, `urls`, `pace` | Current transfer cap, address cap and target interval |
| `urlWait`, `ttfb` | Estimated time to receive a file URL and time to the first block of HTTP data |
| `peakActive`, `peakPending`, `batch` | Peak active transfers, pending requests and requests sent in a single update |
| `moves`, `failed`, `http2` | Deferred cache renames, failures and files transferred over HTTP/2 |

- **No log file.** Check your ASI loader, folder permissions and the `Enabled` and `Log` settings.
- **Loaded but no queue.** The server must supply a model list before FastDL starts. Connection and login errors happen outside the transfer queue.
- **Low active count.** Compare `pending` and `urlWait` with `ready` and `ttfb`. A full address queue with few ready files means workers are waiting for file URLs.
- **No HTTP/2 transfers.** HTTP/1.1 connections can still be reused.
- **Progress stops when minimized.** Check `Background=1` and look for `background tick started`. The timer requires GTA to keep dispatching window messages.

To uninstall, close GTA and remove `FastDL.asi` and `FastDL.ini`. You can keep the downloaded models.
