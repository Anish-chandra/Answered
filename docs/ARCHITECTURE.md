# Architecture

Answered is a native Windows C++20 application. There is no web UI framework:
the interface is Dear ImGui rendered with DirectX 11, and the embedded browser
is WebView2.

## Process and windows

One process hosts two top-level windows:

| Window | Class | Purpose |
|---|---|---|
| Dashboard | `AnsweredMain` | Main shell: sidebar, screens, settings |
| Assistant | `AnsweredAssistantWindow` | Floating, compact AI workspace |

Each window has its own ImGui context and its own DXGI swap chain, but they
share one D3D11 device/context and one message loop. `ImGuiManager` creates and
destroys the contexts; `Application::run` selects the matching context before
rendering each window and `WndProc` restores the previous context after routing
input (this prevents context leaks during synchronous message dispatch).

## Main components

```
src/core/Application      owns windows, renderer, engine, managers, shutdown order
src/core/MainWindow       Dashboard HWND
src/core/ConfigManager    settings.json (atomic writes, migration, unknown-key preservation)
src/core/ConversationManager  conversations + active id, persisted via ConfigManager
src/core/ContextBuilder   per-layer budget planning shared by preview and request
src/core/AttachmentSet    bounded attachments (text + binary images)
src/core/ScreenCapture    PrintWindow-based window capture, in-memory PNG
src/core/ScreenInspection bounded IUIAutomation traversal
src/core/BackgroundWindowResolver  external window enumeration/revalidation
src/core/HotkeyManager    single global-hotkey authority (13 actions)
src/core/TrayIcon         system tray
src/ai/AiEngine           async worker, event queue, cancellation
src/ai/AiHttp             WinHTTP transport (sync, cancellable)
src/ai/AiCredentials      DPAPI credential store
src/ai/providers/*        seven provider adapters
src/browser/WebViewManager WebView2 environment/controller
src/audio/*               WASAPI capture, VAD, WAV, Whisper client, Audio tab
src/interview/*           Interview Mode engine, UI, transcript, questions
src/renderer/*            D3D11 and ImGui backend setup
src/ui/*                  Dashboard shell and Assistant
```

## Threading

- **UI thread**: all ImGui calls, all UI state, all provider submission.
- **AI worker**: one thread in `AiEngine` executes a request and enqueues events;
  it never touches UI objects.
- **Audio workers**: one per WASAPI stream (microphone, loopback), MTA COM; they
  convert audio and call thread-safe sinks only.
- **Speech worker process**: the Moonshine Python process, isolated by a
  kill-on-close job object.
- **Capture/inspection jobs**: `AsyncJob` workers with shared state; hung
  cross-process calls can be abandoned without blocking shutdown.
- **Transcription HTTP**: a job worker performs the blocking WinHTTP request;
  the UI polls the result.

Shutdown order: stop AI engine -> destroy Assistant UI (which stops audio,
speech worker, browser and capture jobs) -> conversations -> Dashboard shell ->
ImGui contexts -> renderer -> windows.

## Storage

- `%APPDATA%\Answered\settings.json` - non-secret settings, profiles,
  conversations, personalization, hotkey/audio/interview preferences.
- `%APPDATA%\Answered\secure\` - DPAPI-protected provider keys.
- `%LOCALAPPDATA%\Answered\` - logs and WebView2 user data.
- `%LOCALAPPDATA%\Answered\WebView2` and `...\WebView2\Assistant` - separate
  browser profiles for the two windows.

No credentials are stored in the repository or in plain text.
