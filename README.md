# Answered

**A native Windows AI assistant built with C++20, Win32, Dear ImGui, and DirectX 11.**

Answered is a desktop AI workspace for Windows. It combines multi-provider AI chat, document understanding, an embedded WebView2 browser, screen capture and inspection, and interview practice/coaching audio tools in a dual-window interface: a full Dashboard plus a compact floating Assistant.

> **Project status:** Phase 10 - Interview Audio. The application builds and its automated test suite passes; several interactive and live-service behaviors are still verified only manually or not yet tested. See [Verification status](#verification-status).

[![Windows Build](https://github.com/Anish-chandra/Answered/actions/workflows/windows-build.yml/badge.svg)](https://github.com/Anish-chandra/Answered/actions/workflows/windows-build.yml)
![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11%20x64-0078D4)
![Language](https://img.shields.io/badge/C%2B%2B-20-00599C)
![UI](https://img.shields.io/badge/UI-Dear%20ImGui-2E86AB)
![Graphics](https://img.shields.io/badge/graphics-DirectX%2011-107C10)
![License](https://img.shields.io/badge/license-not%20yet%20selected-lightgrey)

---

## Table of contents

- [Product overview](#product-overview)
- [Screenshots and demonstrations](#screenshots-and-demonstrations)
- [Core features](#core-features)
- [Dashboard](#dashboard)
- [Floating Assistant](#floating-assistant)
- [AI engine architecture](#ai-engine-architecture)
- [Supported AI providers](#supported-ai-providers)
- [AI profiles and system prompts](#ai-profiles-and-system-prompts)
- [Conversation management](#conversation-management)
- [Document attachments and extraction](#document-attachments-and-extraction)
- [Context and personalization](#context-and-personalization)
- [Embedded browser](#embedded-browser)
- [Snip and Inspect](#snip-and-inspect)
- [Interview Mode and audio architecture](#interview-mode-and-audio-architecture)
- [Audio engines and transcription providers](#audio-engines-and-transcription-providers)
- [System requirements](#system-requirements)
- [Technology stack](#technology-stack)
- [Project architecture](#project-architecture)
- [Installation](#installation)
- [Build instructions](#build-instructions)
- [Configuration and API credentials](#configuration-and-api-credentials)
- [Keyboard shortcuts](#keyboard-shortcuts)
- [Privacy and security](#privacy-and-security)
- [Testing and verification](#testing-and-verification)
- [Verification status](#verification-status)
- [Known limitations](#known-limitations)
- [Roadmap](#roadmap)
- [Contributing](#contributing)
- [License](#license)
- [Acknowledgements](#acknowledgements)

---

## Product overview

Answered is a general-purpose AI assistant and a set of Windows power tools:

- **Chat** with seven AI provider integrations, profiles, system prompts, streaming, cancellation, regeneration, export and attachments.
- **Browser**: a WebView2 browser inside both the Dashboard and the floating Assistant.
- **Snip**: pick an external application window, capture it, preview it, and attach the PNG to your question.
- **Inspect**: pick an external window and extract bounded UI Automation text (password fields excluded) as context.
- **Interview Mode**: practice interviews, a live transcript with separate Interviewer/You speakers, question detection, AI answer suggestions, and saved sessions.
- **Audio**: dual-source WASAPI capture (microphone + system loopback), Whisper transcription through Groq or OpenAI, and interviewer-only question routing.

Everything runs locally except the AI and transcription requests you explicitly send to the providers you configure.

## Screenshots and demonstrations

Genuine application screenshots are not yet checked in. The repository contains
[`assets/screenshots/`](assets/screenshots/README.md) describing exactly which screenshots are needed and how to add them.

No stock images are used as product screenshots.

## Core features

| Feature | Status |
|---|---|
| Multi-provider AI chat with streaming | Implemented, automated-tested (engine + providers) |
| Seven provider integrations | Implemented; live availability depends on your account |
| AI profiles and system prompts | Implemented, automated-tested |
| Conversation history, search, export, pin/archive | Implemented, automated-tested |
| Document attachments (text, PDF, DOCX, images) | Implemented, automated-tested |
| Context budgeting and personalization | Implemented, automated-tested |
| Dual-window Dashboard + floating Assistant | Implemented, runtime-verified |
| System tray and configurable global hotkeys | Implemented; hotkey registration runtime-verified |
| Embedded WebView2 browser (both windows) | Implemented; Assistant browser runtime-verified |
| Snip external-window capture with preview | Implemented; capture engine automated-tested |
| Inspect external window (bounded UI Automation) | Implemented; in-process automated-tested |
| Interview Mode (practice, live transcript, suggestions) | Implemented; pure components automated-tested |
| WASAPI microphone + system loopback capture | Implemented; device enumeration automated-tested |
| Whisper transcription (Groq/OpenAI fallback) | Implemented; HTTP path mock-tested |
| Moonshine local transcription | Implemented via a managed worker; requires Python package + model |

## Dashboard

The Dashboard is the main window: a sidebar with Dashboard, Conversations, Modules, Devices, Browser, Settings and About, plus a hosted content area.

- **Dashboard overview**: four responsive status cards (Application, Conversations, Browser, Modules) and quick actions.
- **Conversations**: list, search, rename, delete with confirmation, pin/archive, clear, copy and Markdown/TXT export.
- **Modules**: a consolidated navigation area for System Info, Platforms, Compatibility, Processes, Windows, Network, Authentication and Logs. These eight screens are intentionally no longer shown on the Dashboard overview itself.
- **Devices / Browser / Settings / About**: device monitors, the Dashboard WebView2 browser, application settings (appearance, window, AI providers, AI defaults, personalization, hotkeys, logging) and project information.

## Floating Assistant

A second top-level window with its own DirectX 11 swap chain and ImGui context. It is independent from the Dashboard and hosts four tabs:

- **Chat**: transcript, composer, attachments, Snip/Inspect, provider configuration, context preview and generation settings.
- **Browser**: a second WebView2 instance (separate user-data folder) with an address bar and navigation controls.
- **Interview Mode**: profile/context, live transcript, question detection, AI suggestions, practice and interview settings.
- **Audio**: dual-source recording, transcription log, AI suggestions and audio settings.

Window geometry, opacity and always-on-top are persisted separately from the Dashboard.

## AI engine architecture

`AiEngine` is an asynchronous, provider-independent request engine:

- One worker thread executes one request at a time.
- The UI submits requests, cancels them and drains ordered stream events; the worker never touches ImGui.
- Providers translate a common `Request` into their HTTP format and parse their streaming response (SSE for OpenAI-compatible/Anthropic/Gemini, NDJSON for Ollama).
- Cancellation is cooperative through a `CancellationToken`; the HTTP layer aborts blocking WinHTTP calls.
- API keys come from a DPAPI-backed credential store, never from the request body or logs.

## Supported AI providers

| Provider | Integration | Notes |
|---|---|---|
| OpenAI | `src/ai/providers/OpenAiProvider.cpp` | Chat Completions |
| Groq | `src/ai/providers/GroqProvider.cpp` | OpenAI-compatible |
| DeepSeek | `src/ai/providers/DeepSeekProvider.cpp` | OpenAI-compatible |
| Z.ai | `src/ai/providers/ZaiProvider.cpp` | OpenAI-compatible |
| Ollama | `src/ai/providers/OllamaProvider.cpp` | Local server, no API key |
| Anthropic | `src/ai/providers/AnthropicProvider.cpp` | Messages API |
| Gemini | `src/ai/providers/GeminiProvider.cpp` | GenerateContent streaming |

Each provider is exercised by automated tests against local mock servers or in-process mocks. **Live provider calls have not been verified for all seven providers**; behavior depends on your account, model access and network.

## AI profiles and system prompts

Profiles bundle a name, system prompt and defaults. Profiles are managed by `AiProfileManager`, persisted in settings.json and selectable per conversation. System prompts can be edited per profile.

## Conversation management

`ConversationManager` owns the conversation collection and the active id:

- Create, switch, rename, clear, delete (with confirmation), pin, archive and search.
- Per-conversation provider/model/generation overrides.
- Rolling summaries.
- Atomic persistence through `ConfigManager`.
- Markdown/TXT export through `ConversationExporter`.

## Document attachments and extraction

Attached documents are extracted into bounded text by `DocumentExtractor`:

- Plain text and source/config formats (TXT, MD, CSV, TSV, JSON, XML, YAML, TOML, INI, LOG, SQL and common languages).
- PDF (lightweight text scan) and DOCX (lightweight XML text).
- Images (PNG, JPEG, BMP, WebP) are preserved as binary image data with sniffed MIME type and dimensions - never sent as a file path.
- Limits: 5 MiB per file, bounded text length, maximum attachment count.

PDF/DOCX extraction is intentionally lightweight and may not handle complex or compressed documents.

## Context and personalization

- `ContextBuilder` plans and budgets each request layer: system instructions, current prompt, personalization, attachments, summary and history marker.
- The Context Preview shows exactly what will be sent.
- Personalization (resume, skills, project background, custom instructions) is stored locally and only included when enabled.
- History is capped and summarized when it does not fit the budget.

## Embedded browser

- WebView2 in the Dashboard (Browser screen) and in the Assistant (Browser tab).
- Restricted to `http://` and `https://`; other schemes are rejected.
- Back, forward, reload, stop, address bar.
- The Assistant browser uses a separate WebView2 user-data folder from the Dashboard browser.
- The native WebView2 surface is hidden when another Assistant tab, popup or capture preview is shown.

## Snip and Inspect

**Snip** lets you explicitly choose an external window:

1. Press Snip in Chat.
2. Pick from enumerated external windows (Answered's own windows are excluded).
3. The selection is revalidated immediately before capture.
4. The window is rendered with `PrintWindow` (no screen-derived fallback that could include another window).
5. The actual image is previewed; Retake / Confirm / Cancel.
6. Confirm attaches the PNG to the composer - nothing is sent until you press Send.

**Inspect** uses the same picker and extracts bounded UI Automation information (depth, node count, character count and time limits; password/sensitive controls excluded, nothing auto-submitted).

## Interview Mode and audio architecture

```mermaid
flowchart LR
    A[Microphone eCapture] --> C[WasapiAudioCapture]
    B[System audio loopback eRender] --> C
    C --> D[PcmConverter 16 kHz mono]
    D --> E[UtteranceSegmenter RMS VAD]
    E --> F[WhisperTranscriber]
    F --> G[AudioSession routing]
    G --> H[QuestionDetector]
    H --> I[AiEngine answer suggestion]
    I --> J[Chat view]
```

- **Separate streams**: the interviewer comes from system playback (loopback), you from the microphone. They are never mixed before transcription.
- **Local VAD**: RMS segmentation with a selectable silence threshold (1.0 / 1.8 / 2.5 / 3.5 s), maximum utterance duration and memory caps.
- **Interviewer-only routing**: only interviewer utterances run question detection and create AI requests; your microphone transcript is logged only.
- **Interview Mode** additionally provides a practice workflow, context/profile editor, saved sessions (via ConversationManager), and a local Moonshine transcription path.
- **Consent**: live coaching requires an explicit consent acknowledgement in settings; the recording state is always visible with Pause and Stop.

## Audio engines and transcription providers

| Engine | Where | Status |
|---|---|---|
| WASAPI shared-mode capture (mic + loopback) | `src/audio/WasapiAudioCapture.cpp` | Implemented; enumeration automated-tested; live capture not tested in CI |
| Whisper via Groq (`whisper-large-v3-turbo`) | `src/audio/WhisperTranscriber.cpp` | Implemented; HTTP path mock-tested |
| Whisper via OpenAI (`whisper-1`) | `src/audio/WhisperTranscriber.cpp` | Implemented; HTTP path mock-tested |
| Gemini transcription | - | Not supported; explicit error |
| Moonshine (local, via Python worker) | `src/interview/MoonshineProvider.cpp` + `tools/moonshine_worker.py` | Implemented; requires `pip install moonshine-voice` and a model |

Language options: English (US) `en`, English (India) (sent as `en`), Hindi `hi` where supported, and auto-detect.

## System requirements

- **OS**: Windows 10 or Windows 11, x64. The project is developed and verified on Windows 11 x64 with Windows SDK 10.0.26100; other configurations are not verified.
- **Build**: Visual Studio 2022 (MSVC v143), CMake 3.21+, Windows SDK.
- **Runtime**: Microsoft Edge WebView2 Runtime for the embedded browser (preinstalled on current Windows 10/11).
- **Optional**: Python 3.10+ with `moonshine-voice` and model files for local transcription.
- **Hardware**: a microphone and playback device for audio features.

## Technology stack

| Layer | Technology |
|---|---|
| Language | C++20 |
| Windowing / platform | Win32 |
| UI | Dear ImGui (vendored in `third_party/imgui`) |
| Rendering | DirectX 11 |
| Embedded browser | Microsoft WebView2 |
| HTTP | WinHTTP |
| Audio | WASAPI |
| UI Automation | Windows UI Automation (IUIAutomation) |
| Speech (local) | Moonshine via `moonshine-voice` worker |
| Speech (cloud) | Whisper API (Groq / OpenAI) |
| JSON | nlohmann/json |
| Credentials | Windows DPAPI |
| Build | CMake + MSBuild |

## Project architecture

```mermaid
flowchart TB
    subgraph App[Application]
        MW[MainWindow / Dashboard ImGui context]
        AW[Assistant window / second ImGui context]
        TRAY[TrayIcon]
        HK[HotkeyManager]
    end
    subgraph UI[UI]
        AS[AppShell]
        AU[AssistantUI]
        IU[InterviewUI]
        AT[AudioTab]
    end
    subgraph AI[AI]
        AE[AiEngine worker]
        REG[ProviderRegistry]
        CRED[CredentialStore DPAPI]
    end
    subgraph Core[Core]
        CM[ConversationManager]
        CB[ContextBuilder]
        ATTS[AttachmentSet]
        CFG[ConfigManager]
        CAP[ScreenCapture]
        RES[BackgroundWindowResolver]
        INS[ScreenInspection]
    end
    subgraph Audio[Audio]
        WAS[WasapiAudioCapture]
        SEG[UtteranceSegmenter]
        WH[WhisperTranscriber]
        ASES[AudioSession]
    end
    MW --> AS
    AW --> AU
    AU --> IU
    AU --> AT
    AT --> ASES
    ASES --> WAS
    ASES --> SEG
    ASES --> WH
    AU --> AE
    AE --> REG
    AE --> CRED
    AU --> CM
    AU --> CB
    AU --> ATTS
    AU --> CAP
    CAP --> RES
    AU --> INS
    MW --> CFG
```

Key directories:

```
src/
  ai/          AI engine, HTTP transport, credentials, provider adapters
  audio/       WASAPI capture, VAD segmentation, WAV, Whisper, Audio tab
  auth/        DPAPI secure storage, Supabase/OAuth clients
  browser/     WebView2 manager
  core/        application, config, conversations, context, capture, inspect
  interview/   Interview Mode (engine, UI, transcript, question detection)
  renderer/    DirectX 11 renderer and ImGui backend management
  ui/          Dashboard shell, Assistant, Settings, screens
  windows/     native Windows diagnostics (processes, windows, devices, network)
tests/         AiEngineTests.cpp - automated suite
tools/         moonshine_worker.py - local speech worker
docs/          architecture, building, configuration, worker protocol
third_party/   Dear ImGui, nlohmann/json, WebView2 SDK
```

## Installation

No packaged installer is published yet. Build from source (below) or use the local build output.

## Build instructions

Requirements: Visual Studio 2022 with the "Desktop development with C++" workload, CMake 3.21+, Windows SDK 10.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target Answered --parallel 2
cmake --build build --config Release --target AiEngineTests --parallel 2
```

The application is written to `build\Release\Answered.exe` and the tests to `build\Release\AiEngineTests.exe`.

Third-party dependencies are vendored under `third_party/`, so no package manager step is required.

## Configuration and API credentials

API keys are entered in the application (Assistant → Configure → API key, or Dashboard → Settings → AI Providers) and stored with Windows DPAPI under `%APPDATA%\Answered\secure\`. They are never written to settings.json, logs or the repository.

There is no `.env` file: the application does not read credentials from environment variables. A local `settings.json` in `%APPDATA%\Answered\` stores non-secret preferences only.

See [docs/CONFIGURATION.md](docs/CONFIGURATION.md).

## Keyboard shortcuts

All shortcuts are configurable in Dashboard → Settings → Hotkeys.

| Action | Default |
|---|---|
| Show / Hide Dashboard | Ctrl+Alt+Space |
| Show / Hide Assistant | Ctrl+Alt+A |
| Open Assistant: Ask | Ctrl+Alt+1 |
| Open Assistant: Browser | Ctrl+Alt+2 |
| Open Assistant: Interview Mode | Ctrl+Alt+3 |
| Start Snip | Ctrl+Shift+S |
| Start Screen Inspect | Ctrl+Shift+I |
| New Conversation | Ctrl+Alt+N |
| Stop AI Generation | Ctrl+Alt+X |
| Start / Pause Interview Session | Ctrl+Alt+R |
| Answer Last Question | Ctrl+Alt+Enter |
| Start / Stop Audio Listening | Ctrl+Shift+L |
| Quit Answered | Ctrl+Alt+Q |

## Privacy and security

- API keys are protected with Windows DPAPI and never logged.
- Conversations, profiles and personalization are stored locally under `%APPDATA%\Answered\`.
- Data leaves the machine only when you send an AI or transcription request to a provider you configured.
- Screen capture and inspection are explicit, user-initiated, and previewed before attachment.
- Password and credential controls are excluded from UI Automation inspection.
- Live interview audio requires an explicit consent acknowledgement; recording status is always visible.
- File attachments are bounded in size and count; local file paths are never sent to providers.

See [SECURITY.md](SECURITY.md).

## Testing and verification

The automated suite is a single console executable covering the engine, providers, credentials, profiles, conversations, context, attachments, capture, inspection, audio processing, transcription client, routing rules and hotkey logic:

```powershell
cmake --build build --config Release --target AiEngineTests --parallel 2
.\build\Release\AiEngineTests.exe
```

Latest recorded run in the accepted build: **1467 checks, 0 failures** (two consecutive runs). See [CHANGELOG.md](CHANGELOG.md) and the local phase reports.

CI: [`.github/workflows/windows-build.yml`](.github/workflows/windows-build.yml) builds both targets and runs the test executable on `windows-latest`. The workflow has not yet been executed on GitHub.

## Verification status

| Area | Implemented | Automated-tested | Runtime-tested |
|---|---|---|---|
| AI engine, providers, credentials | Yes | Yes | Partially (mocked HTTP; not all live providers) |
| Conversations, context, attachments | Yes | Yes | Not interactively |
| Dashboard / Assistant UI | Yes | No (UI) | Yes for window lifecycle |
| Assistant Browser | Yes | No | Yes (opens, loads HTTPS pages, resizes, survives tab switches) |
| Snip / Inspect external window | Yes | Capture engine + UIA bounds | Picker interaction not tested |
| WASAPI mic + loopback | Yes | Device enumeration | Live capture not tested |
| Whisper transcription | Yes | HTTP path mocked | Live API not tested |
| Moonshine local transcription | Yes | Worker protocol (mock) | Requires package/model; not tested |
| Interview Mode | Yes | Pure components | Not interactively |
| Hotkeys | Yes | Pure logic + persistence | Registration verified |

## Known limitations

- No installer is published.
- Live AI provider calls are not verified for every provider/account.
- Local Moonshine transcription requires a manual Python package and model installation.
- Gemini audio transcription is not supported.
- PDF/DOCX extraction is lightweight.
- TTS playback in Interview Mode is not implemented.
- WebView2 in the layered Assistant window and multi-monitor DPI behavior need interactive confirmation.
- The Browser, audio hardware and interview flows cannot run in CI; those tests are marked "not tested" rather than faked.

## Roadmap

- Interactive acceptance pass for browser, capture, audio and interview flows.
- Packaging and signed installer.
- Optional local transcription model management UI.
- More transcription engines (clearly labelled local/cloud).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) and [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md). Bug reports use the GitHub issue templates.

## License

**No license has been selected yet.** Until a LICENSE file is added, the work is
copyrighted by its author and all rights are reserved. Do not assume permission
to reuse or redistribute it. The maintainer must choose and approve a license
before it can be granted.

## Acknowledgements

- [Dear ImGui](https://github.com/ocornut/imgui)
- [nlohmann/json](https://github.com/nlohmann/json)
- [Microsoft WebView2 SDK](https://developer.microsoft.com/microsoft-edge/webview2/)
- [Moonshine Voice](https://github.com/moonshine-ai/moonshine)
