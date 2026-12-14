<p align="center">
  <img src="assets/banners/answered-hero.gif" alt="Answered - animated hero banner" width="860" />
</p>

<h1 align="center">Answered</h1>

<p align="center">
  <b>Your native Windows AI workspace.</b><br/>
  <sub>Chat · seven LLM providers · embedded browser · Snip &amp; Inspect · interview audio</sub>
</p>

<p align="center">
  <a href="https://github.com/Anish-chandra/Answered/actions/workflows/windows-build.yml">
    <img src="https://github.com/Anish-chandra/Answered/actions/workflows/windows-build.yml/badge.svg" alt="Windows Build" />
  </a>
  <img src="https://img.shields.io/badge/platform-Windows%2010%2F11%20x64-0078D4" alt="Platform: Windows 10/11 x64" />
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C" alt="C++20" />
  <img src="https://img.shields.io/badge/UI-Dear%20ImGui-2E86AB" alt="Dear ImGui" />
  <img src="https://img.shields.io/badge/graphics-DirectX%2011-107C10" alt="DirectX 11" />
  <img src="https://img.shields.io/badge/browser-WebView2-0C59A4" alt="WebView2" />
  <img src="https://img.shields.io/badge/audio-WASAPI-8A2BE2" alt="WASAPI" />
  <img src="https://img.shields.io/badge/license-not%20yet%20selected-lightgrey" alt="License not yet selected" />
</p>

<p align="center">
  <a href="#features">Features</a> ·
  <a href="#architecture">Architecture</a> ·
  <a href="#screenshots">Screenshots</a> ·
  <a href="#installation">Installation</a> ·
  <a href="#build">Build</a> ·
  <a href="#configuration">Configuration</a> ·
  <a href="#testing">Testing</a> ·
  <a href="#roadmap">Roadmap</a> ·
  <a href="#contributing">Contributing</a>
</p>

<p align="center">
  <a href="https://github.com/Anish-chandra/Answered">
    <img src="https://img.shields.io/github/stars/Anish-chandra/Answered?style=for-the-badge&logo=github&label=Stars" alt="GitHub stars" />
  </a>
  <a href="https://github.com/Anish-chandra/Answered/commits/main">
    <img src="https://img.shields.io/github/last-commit/Anish-chandra/Answered?style=for-the-badge&logo=git&label=Last%20commit" alt="Last commit" />
  </a>
</p>

---

<a name="overview"></a>
## Product overview

Answered is a native Windows desktop AI assistant and a set of Windows power tools in one application. It runs as **two independent windows** - a full Dashboard and a compact floating Assistant - each rendered by its own Dear ImGui context and DirectX 11 swap chain.

| What it gives you | Why it matters |
|---|---|
| Multi-provider AI chat | Use whichever model/account you have: OpenAI, Groq, DeepSeek, Z.ai, Ollama, Anthropic, Gemini |
| Embedded browser | Read documentation or a web app without leaving the Assistant |
| Snip & Inspect | Ask about *another application's window* without manually copying screenshots or text |
| Interview Mode & Audio | Practice interviews and, with consent, capture interviewer/system audio separately from your microphone |

<a name="demo"></a>
## Animated product demonstration

<p align="center">
  <img src="assets/demos/assistant-tour.gif" alt="Assistant switching between Chat and Browser" width="420" />
</p>

<p align="center"><sub>Genuine capture of the floating Assistant switching Chat ↔ Browser. More demonstrations are listed in <a href="assets/screenshots/README.md">assets/screenshots/README.md</a>.</sub></p>

<a name="toc"></a>
## Table of contents

- [Features](#features)
- [Screenshots](#screenshots)
- [Dashboard](#dashboard)
- [Floating Assistant](#assistant)
- [Seven AI providers](#providers)
- [AI profiles & system prompts](#profiles)
- [Conversation management](#conversations)
- [Document attachments](#attachments)
- [Context & personalization](#context)
- [Embedded WebView2 browser](#browser)
- [Snip & Inspect](#snip)
- [Interview Mode](#interview)
- [WASAPI audio architecture](#wasapi)
- [Whisper & Moonshine transcription](#transcription)
- [Keyboard shortcuts](#shortcuts)
- [Technology stack](#stack)
- [System requirements](#requirements)
- [Architecture](#architecture)
- [Installation](#installation)
- [Build](#build)
- [Configuration](#configuration)
- [Privacy & security](#security)
- [Testing & verification](#testing)
- [Known limitations](#limitations)
- [Roadmap](#roadmap)
- [Contributing](#contributing)
- [License](#license)
- [Acknowledgements](#acknowledgements)

<a name="features"></a>
## Features

<table>
<tr>
<td width="50%" valign="top">

### 💬 AI Chat
- Seven provider integrations
- Streaming answers with **Stop**
- Regenerate / Continue / Retry
- Markdown rendering & copy
- Profiles and system prompts

</td>
<td width="50%" valign="top">

### 🖥️ Native Desktop
- Win32 + Dear ImGui + DirectX 11
- Dual-window Dashboard & Assistant
- Tray icon and global hotkeys
- Opacity / always-on-top
- DPI-aware layout

</td>
</tr>
<tr>
<td valign="top">

### 📎 Documents
- TXT, MD, CSV, TSV, JSON, XML, YAML, TOML, INI, LOG, SQL, source code
- PDF text and DOCX extraction
- PNG/JPEG/BMP/WebP images kept as binary
- Context preview and budgeting

</td>
<td valign="top">

### 🎙️ Interview & Audio
- Dual-source WASAPI capture (mic + loopback)
- Whisper via Groq → OpenAI fallback
- Local Moonshine path
- Interviewer-only question routing
- Consent-gated live sessions

</td>
</tr>
<tr>
<td valign="top">

### 🌐 Browser
- WebView2 in Dashboard and Assistant
- Back / forward / reload / stop
- http(s)-only navigation
- Separate browser profiles per window

</td>
<td valign="top">

### ✂️ Snip & Inspect
- Explicit external-window picker
- Real image preview + Retake/Confirm/Cancel
- Bounded UI Automation inspection
- Password fields excluded
- No automatic sending

</td>
</tr>
</table>

<a name="screenshots"></a>
## Screenshots

| Dashboard overview | Floating Assistant |
|---|---|
| <img src="assets/screenshots/dashboard-overview.png" alt="Dashboard overview" width="520" /> | <img src="assets/screenshots/assistant-chat.png" alt="Floating Assistant chat" width="260" /> |

<p align="center"><img src="assets/screenshots/assistant-browser.png" alt="Assistant browser section" width="300" /></p>

<details>
<summary><b>Which authentic screenshots are still needed?</b></summary>

`assets/screenshots/README.md` lists every required capture (Chat, Browser with a loaded page, Snip preview, Inspect preview, Interview Mode, Audio, Settings/Hotkeys, Modules). Screenshots must be genuine, redacted, and captured from the running application - never stock images or generated fakes.

</details>

<a name="dashboard"></a>
## Dashboard

The main window: a sidebar (Dashboard, Conversations, Modules, Devices, Browser, Settings, About) and a hosted content area.

- **Overview** - responsive status cards and quick actions.
- **Conversations** - manage saved sessions with search, rename, pin, archive, export, delete.
- **Modules** - System Info, Platforms, Compatibility, Processes, Windows, Network, Authentication and Logs are consolidated here rather than cluttering the overview.
- **Devices / Browser / Settings / About** - device monitors, the Dashboard WebView2 browser, application settings (appearance, AI, personalization, hotkeys) and project information.

<a name="assistant"></a>
## Floating Assistant

A second top-level window with its own render context, showing four tabs:

- **Chat** - conversation, composer, attachments, Snip/Inspect, context preview, provider configuration.
- **Browser** - a WebView2 surface with its own address bar and navigation controls.
- **Interview Mode** - interview context, live transcript, question detection, AI suggestions, practice and settings.
- **Audio** - dual-source recording, transcription log, AI suggestions and audio settings.

<a name="providers"></a>
## Seven AI providers

| Provider | Transport | Default endpoint |
|---|---|---|
| OpenAI | HTTPS / SSE | `api.openai.com` |
| Groq | HTTPS / SSE | `api.groq.com` |
| DeepSeek | HTTPS / SSE | `api.deepseek.com` |
| Z.ai | HTTPS / SSE | `api.z.ai` |
| Ollama | local HTTP / NDJSON | `localhost:11434` |
| Anthropic | HTTPS / SSE | `api.anthropic.com` |
| Gemini | HTTPS / SSE | `generativelanguage.googleapis.com` |

<details>
<summary><b>Provider honesty notes</b></summary>

- All seven adapters are implemented and covered by automated request/stream tests against mocks.
- Live calls are **not verified for all seven providers** - that depends on your account, model access and network.
- Vision (image input) support is decided per model, not per provider name. Groq and DeepSeek currently advertise no vision models; Gemini, Anthropic, OpenAI, Z.ai and Ollama use conservative allow-lists.
- Ollama needs no API key; every other provider uses a DPAPI-protected key.

</details>

<a name="profiles"></a>
## AI profiles & system prompts

Profiles bundle a name, a system prompt and defaults (`AiProfileManager`). They persist in `settings.json`, can be switched per conversation, and feed `SystemPromptBuilder` for every request.

<a name="conversations"></a>
## Conversation management

`ConversationManager` owns conversations and the active id: create, switch, rename, clear, delete with confirmation, pin, archive, search, per-conversation overrides, rolling summaries, atomic persistence and Markdown/TXT export.

<a name="attachments"></a>
## Document attachments

<details>
<summary><b>Supported formats, limits and honest caveats</b></summary>

- Text/config/source: TXT, MD, CSV, TSV, JSON, XML, YAML, TOML, INI, LOG, SQL and common programming languages.
- PDF: lightweight text scan (complex or compressed PDFs may yield little text).
- DOCX: lightweight XML text extraction.
- Images: PNG, JPEG, BMP, WebP - preserved as binary data with MIME type and dimensions, never as a path.
- Limits: 5 MiB per file, bounded extracted text, maximum attachment count.
- Attached text is treated as untrusted data and delimiter collisions are neutralized.

</details>

<a name="context"></a>
## Context & personalization

`ContextBuilder` plans every request layer against a token budget: system instructions, current prompt, personalization, attachments, conversation summary and history. The Context Preview shows exactly what will be sent. Personalization (resume, skills, project background, custom instructions) is local and only included when enabled.

<a name="browser"></a>
## Embedded WebView2 browser

- Present in both the Dashboard and the floating Assistant.
- Only `http://` and `https://` are accepted; `javascript:`, `file:`, `data:` and similar schemes are rejected.
- Back, forward, reload and stop controls.
- Each window uses its own WebView2 user-data folder, avoiding environment conflicts.
- The native browser surface is hidden whenever an Assistant popup, preview or another tab could overlap it.
- Initialization is asynchronous and never blocks the UI thread; failures are shown with their HRESULT and a Retry action.

<a name="snip"></a>
## Snip & Inspect

<details open>
<summary><b>Explicit external-window capture</b></summary>

1. Press **Snip** in Chat.
2. Choose an external window from the picker. Answered's own windows are excluded by process id.
3. The HWND is revalidated immediately before capture.
4. Capture uses `PrintWindow` on the selected window only - there is no screen-derived fallback that could contain Answered or another window.
5. The real image is previewed with **Retake / Confirm / Cancel**.
6. Confirm attaches the PNG to the composer. Nothing is transmitted until you press **Send**.

**Inspect** uses the same picker and extracts bounded UI Automation text (depth, node and character limits, timeout; password and credential controls excluded). Confirmed text becomes a removable attachment.

</details>

<a name="interview"></a>
## Interview Mode

<details>
<summary><b>Practice, live coaching and session storage</b></summary>

- **Practice** - the AI acts as interviewer, you answer by text or microphone, and the AI evaluates correctness, clarity and completeness with strengths and improvements.
- **Live coaching** - with an explicit consent acknowledgement, system audio (interviewer) and microphone (you) are transcribed separately, questions are detected, and suggestions are generated manually or automatically.
- Sessions are saved through the existing `ConversationManager` as conversations with structured entries, reviewable/exportable/deletable from the Dashboard.
- Raw audio is never stored.

</details>

<a name="wasapi"></a>
## WASAPI audio architecture

```mermaid
flowchart LR
    MIC[Microphone eCapture] --> CAP[WasapiAudioCapture]
    SYS[System audio eRender + LOOPBACK] --> CAP
    CAP --> PCM[PcmConverter 16 kHz mono int16]
    PCM --> VAD[UtteranceSegmenter RMS VAD]
    VAD --> Q[Utterance queue]
    Q --> WH[WhisperTranscriber]
    WH --> RT[AudioSession routing]
    RT --> QD[QuestionDetector]
    QD --> AI[AiEngine]
    AI --> CHAT[Chat view]
```

- Shared-mode capture, event-driven, one worker thread per stream with its own COM apartment.
- Mix format (float32/int16, any rate/channels) converted to 16 kHz mono.
- RMS voice activity detection with a selectable silence threshold (1.0 / 1.8 / 2.5 / 3.5 s), maximum utterance length and buffer caps.
- The two sources are never merged into one unidentified stream.
- Shutdown order: reject new work → cancel → stop clients → join workers → release COM.

<a name="transcription"></a>
## Whisper & Moonshine transcription

| Engine | Type | Status |
|---|---|---|
| Groq Whisper (`whisper-large-v3-turbo`) | Cloud | Implemented, mock-tested |
| OpenAI Whisper (`whisper-1`) | Cloud | Implemented, mock-tested |
| Gemini | Cloud | Not supported (clear error) |
| Moonshine via `moonshine-voice` | Local | Implemented worker client; needs Python package + model |

<details>
<summary><b>Provider fallback rules</b></summary>

- Default order: Groq → OpenAI. A preferred provider can be selected.
- Fallback happens on network errors, timeouts, HTTP 429 and 5xx.
- Authentication failures (401/403) are shown to the user instead of silently falling back to another provider.
- Keys come from the DPAPI credential store and are never logged or displayed.

</details>

<a name="shortcuts"></a>
## Keyboard shortcuts

| Action | Default |
|---|---|
| Show / Hide Dashboard | `Ctrl+Alt+Space` |
| Show / Hide Assistant | `Ctrl+Alt+A` |
| Assistant: Ask | `Ctrl+Alt+1` |
| Assistant: Browser | `Ctrl+Alt+2` |
| Assistant: Interview Mode | `Ctrl+Alt+3` |
| Start Snip | `Ctrl+Shift+S` |
| Start Screen Inspect | `Ctrl+Shift+I` |
| New Conversation | `Ctrl+Alt+N` |
| Stop AI Generation | `Ctrl+Alt+X` |
| Start / Pause Interview Session | `Ctrl+Alt+R` |
| Answer Last Question | `Ctrl+Alt+Enter` |
| Start / Stop Audio Listening | `Ctrl+Shift+L` |
| Quit | `Ctrl+Alt+Q` |

All are configurable in **Settings → Hotkeys**.

<a name="stack"></a>
## Technology stack

<p>
<img src="https://img.shields.io/badge/C%2B%2B-20-00599C" alt="C++20" />
<img src="https://img.shields.io/badge/Win32-native-0078D4" alt="Win32" />
<img src="https://img.shields.io/badge/Dear%20ImGui-UI-2E86AB" alt="Dear ImGui" />
<img src="https://img.shields.io/badge/DirectX-11-107C10" alt="DirectX 11" />
<img src="https://img.shields.io/badge/WebView2-browser-0C59A4" alt="WebView2" />
<img src="https://img.shields.io/badge/WinHTTP-networking-4B5563" alt="WinHTTP" />
<img src="https://img.shields.io/badge/WASAPI-audio-8A2BE2" alt="WASAPI" />
<img src="https://img.shields.io/badge/DPAPI-credentials-6B7280" alt="DPAPI" />
<img src="https://img.shields.io/badge/CMake-build-064F8C" alt="CMake" />
</p>

<a name="requirements"></a>
## System requirements

| Requirement | Details |
|---|---|
| OS | Windows 10/11, x64 (developed on Windows 11 x64; other versions not verified) |
| Compiler | Visual Studio 2022, MSVC v143 |
| Build tools | CMake 3.21+, Windows SDK 10 |
| Runtime | Microsoft Edge WebView2 Runtime (for the embedded browser) |
| Optional | Python 3.10+ with `moonshine-voice` and model files for local transcription |
| Hardware | Microphone and playback device for audio features |

<a name="architecture"></a>
## Architecture

```mermaid
flowchart TB
    subgraph Windows[Two top-level windows]
        DASH[Dashboard - ImGui context 1]
        ASST[Assistant - ImGui context 2]
    end
    subgraph Core[Core]
        APP[Application]
        CFG[ConfigManager]
        CONV[ConversationManager]
        CTX[ContextBuilder]
        ATT[AttachmentSet]
        CAP[ScreenCapture + BackgroundWindowResolver + ScreenInspection]
        HK[HotkeyManager]
        TRAY[TrayIcon]
    end
    subgraph AI[AI]
        ENG[AiEngine worker]
        REG[Provider registry]
        CRED[DPAPI credential store]
        PROV[7 provider adapters]
    end
    subgraph Media[Media]
        WV[WebView2 x2]
        WAS[WasapiAudioCapture]
        SEG[UtteranceSegmenter]
        WH[WhisperTranscriber]
    end
    APP --> DASH
    APP --> ASST
    APP --> HK
    APP --> TRAY
    APP --> CFG
    DASH --> CONV
    ASST --> CONV
    ASST --> CTX
    ASST --> ATT
    ASST --> CAP
    ASST --> WV
    ASST --> WAS
    WAS --> SEG
    SEG --> WH
    ASST --> ENG
    ENG --> REG
    REG --> PROV
    ENG --> CRED
```

<details>
<summary><b>Directories</b></summary>

```
src/ai          engine, HTTP, credentials, provider adapters
src/audio       WASAPI, VAD, WAV, Whisper, Audio tab
src/auth        DPAPI storage, Supabase/OAuth
src/browser     WebView2 manager
src/core        application, config, conversations, context, capture, inspect
src/interview   Interview Mode engine/UI
src/renderer    DirectX 11 + ImGui backend
src/ui          Dashboard shell, Assistant, Settings, screens
src/windows     native Windows diagnostics
tests           AiEngineTests.cpp
tools           moonshine_worker.py
docs            architecture, building, configuration, worker protocol
third_party     Dear ImGui, nlohmann/json, WebView2 SDK
```

</details>

<a name="installation"></a>
## Installation

No packaged installer is published yet. Build from source (below).

<a name="build"></a>
## Build

```powershell
# Configure (Visual Studio 2022 x64)
cmake -S . -B build -A x64

# Build the application
cmake --build build --config Release --target Answered --parallel 2

# Build the automated tests
cmake --build build --config Release --target AiEngineTests --parallel 2

# Run them
.\build\Release\AiEngineTests.exe
```

Dependencies are vendored in `third_party/` - no package manager step.

<a name="configuration"></a>
## API credential configuration

1. Open the Assistant → **Configure** (or Dashboard → **Settings → AI Providers**).
2. Choose a provider and model.
3. Paste the API key and press **Save key**.
4. Optionally press **Test connection**.

Keys are encrypted with Windows DPAPI under `%APPDATA%\Answered\secure\`. They are never written to `settings.json`, logs or this repository. Ollama requires no key.

<a name="security"></a>
## Privacy & security

- API keys: DPAPI-protected, never logged or displayed.
- Conversations, profiles and personalization: local `%APPDATA%\Answered\`.
- Network traffic only when you send an AI/transcription request.
- Attachments are size/count bounded; local paths are never sent.
- Capture and inspection are explicit and previewed; password controls are excluded.
- Live interview audio requires an explicit consent acknowledgement and shows a visible recording state.
- Please report vulnerabilities privately - see [SECURITY.md](SECURITY.md).

<a name="testing"></a>
## Testing & verification

| Area | Implemented | Automated-tested | Runtime-tested |
|---|---|---|---|
| AI engine, providers, credentials | ✅ | ✅ | Partial (mocked HTTP; not all live providers) |
| Conversations, context, attachments | ✅ | ✅ | Not interactively |
| Dashboard / Assistant UI | ✅ | - (UI) | Window lifecycle ✅ |
| Assistant Browser | ✅ | - | Opens, loads HTTPS, resizes, survives tab switches ✅ |
| Snip / Inspect | ✅ | Capture engine, UIA bounds | Picker interaction not tested |
| WASAPI mic + loopback | ✅ | Device enumeration | Live capture not tested |
| Whisper transcription | ✅ | HTTP path mocked | Live API not tested |
| Moonshine local STT | ✅ | Worker protocol (mock) | Requires package/model |
| Interview Mode | ✅ | Pure components | Not interactively |
| Hotkeys | ✅ | Pure logic + persistence | Registration verified |

The automated suite is `tests/AiEngineTests.cpp`; the last accepted Phase 10 run recorded **1467 checks, 0 failures**. CI is configured in [`.github/workflows/windows-build.yml`](.github/workflows/windows-build.yml).

<a name="limitations"></a>
## Known limitations

- No installer is published.
- Live AI provider calls are not verified for every provider or account.
- Local Moonshine transcription needs a manual Python package and model installation.
- Gemini audio transcription is unsupported.
- PDF/DOCX extraction is lightweight.
- TTS in Interview Mode is not implemented.
- WebView2 page content and audio hardware behavior require an interactive desktop session.

<a name="roadmap"></a>
## Roadmap

- [x] Native dual-window foundation
- [x] AI engine with seven providers
- [x] Profiles, conversations, context and attachments
- [x] Capture, inspection and stability hardening
- [x] Assistant Browser and Interview Audio (Phase 10)
- [ ] Interactive acceptance pass for browser/capture/audio flows
- [ ] Signed installer and release packaging
- [ ] Optional local model management UI

## Further documentation

- [Architecture](docs/ARCHITECTURE.md) - windows, threading, components and storage.
- [Building](docs/BUILDING.md) - prerequisites, build commands and troubleshooting.
- [Configuration](docs/CONFIGURATION.md) - settings, credentials and local data.
- [Moonshine worker protocol](docs/moonshine_worker_protocol.md) - local speech worker IPC.

<a name="contributing"></a>
## Contributing

Contributions are welcome - see [CONTRIBUTING.md](CONTRIBUTING.md) and [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md). Use the issue templates for bugs and features, and the pull request template for changes. Never commit credentials or personal data.

<a name="license"></a>
## License

**No license has been selected yet.** Until a `LICENSE` file is added, the work
is copyrighted by its author and all rights are reserved. The maintainer must
choose and approve a license before reuse rights can be granted.

<a name="acknowledgements"></a>
## Acknowledgements

<p>
  <a href="https://github.com/ocornut/imgui">Dear ImGui</a> ·
  <a href="https://github.com/nlohmann/json">nlohmann/json</a> ·
  <a href="https://developer.microsoft.com/microsoft-edge/webview2/">Microsoft WebView2</a> ·
  <a href="https://github.com/moonshine-ai/moonshine">Moonshine Voice</a>
</p>

<p align="center"><sub>Built with C++20 on Windows. ⭐ Star the repository if Answered is useful to you.</sub></p>
