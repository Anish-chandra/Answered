# Building

## Prerequisites

- Windows 10 or 11, x64.
- Visual Studio 2022 with **Desktop development with C++** (MSVC v143, Windows SDK 10).
- CMake 3.21 or newer.
- Microsoft Edge WebView2 Runtime (for the embedded browser; usually preinstalled).

All third-party libraries are vendored under `third_party/`, so no package
manager step is needed.

## Configure and build

From the repository root:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target Answered --parallel 2
cmake --build build --config Release --target AiEngineTests --parallel 2
```

Outputs:

- `build\Release\Answered.exe`
- `build\Release\AiEngineTests.exe`

## Run the tests

```powershell
.\build\Release\AiEngineTests.exe
```

Exit code 0 means all checks passed. The suite prints the check and failure
counts at the end.

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `cannot open file ...Answered.exe` on link | A running instance locks the executable; close it and rebuild. |
| WebView2 header not found | The vendored SDK lives under `third_party/WebView2/build/native`; ensure `.gitignore` does not hide `build/` (it is root-anchored). |
| `RegisterHotKey failed` | Another application owns the combination; change it in Settings -> Hotkeys. |
| Browser unavailable | Install/repair the WebView2 Runtime. |
| Audio capture unavailable | Check the microphone/playback device and Windows privacy settings for microphone access. |
| Local transcription unavailable | Install `moonshine-voice` and configure a model directory; nothing is downloaded automatically. |

## CI

`.github/workflows/windows-build.yml` builds both targets and runs the test
executable on `windows-latest`. The workflow has not yet been executed on
GitHub.
