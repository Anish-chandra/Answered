# Changelog

All notable changes to Answered are documented in this file.

The project follows [Keep a Changelog](https://keepachangelog.com/) conventions.
Release versions will follow Semantic Versioning once versioned releases exist.
Dates are intentionally omitted where no verified release date exists; dated
per-phase reports are kept locally and are not part of this repository.

## [Unreleased]

### Added
- Assistant sections: Chat, Browser, Interview Mode and Audio.
- WebView2 browser host inside the floating Assistant (separate user-data folder).
- Audio tab: dual-source WASAPI capture, RMS utterance segmentation, 16 kHz mono PCM conversion, WAV generation.
- Whisper transcription client with Groq -> OpenAI provider fallback (Gemini explicitly unsupported).
- Interviewer-only question routing into the existing AI engine with ContextBuilder personalization.
- Interview Mode: live transcript with Interviewer/You labels, question detection, AI suggestion card, practice mode, session persistence, settings.
- Local Moonshine speech-to-text provider through a managed Python worker (see `docs/moonshine_worker_protocol.md`).
- Configurable global hotkeys (13 actions, record/reset/enable, duplicate and registration-conflict handling).
- Generic persisted feature settings (`custom_settings` in settings.json).

### Fixed
- Assistant Browser sections opened programmatically never rendered (tab-bar/section state desynchronization).
- Browser errors were not displayed; a Retry action was missing; Enter before the controller was ready produced a spurious error.
- Snip could capture an occluding window (including Answered) when the capture fallback read the screen; background capture now uses `PrintWindow` only.
- ImGui context leaked from the window procedure during synchronous message dispatch (crash root cause).
- Use-after-free when ImGui shut down.
- AI worker thread had no exception boundary.
- Attachment list erased elements during iteration.
- `GetDIBits` was called on a bitmap still selected into a DC.
- Application shutdown destroyed the ImGui contexts before the Dashboard UI shut down.
- Hotkey and audio settings were silently not persisted because `ConfigManager::setSetting` ignored unknown keys.

### Security
- DPAPI credential storage preserved; API keys are never logged or written to settings.
- Password and credential controls excluded from UI Automation inspection.
- Background capture can no longer include another application's window.
- `build/` is now root-anchored in `.gitignore` so the vendored WebView2 SDK is not accidentally hidden.

## Development milestones

### Phase 10 - Interview Audio
Dual-source WASAPI capture, Whisper transcription client, interviewer-only routing, Assistant Audio tab, consolidated hotkeys, generic settings persistence.

### Phase 9E - Capture and Stability
Crash root-cause fixes (ImGui context, shutdown UAF, worker exception boundary), external-window resolver, in-memory window/region capture with real preview, bounded UI Automation inspection, DirectX 11 preview textures, resource-stress tests.

### Phase 9 - UI/UX, productivity, settings and appearance
Attachments and context budgeting, personalization, AI defaults and generation settings, appearance/accessibility scaling, conversation pin/archive/search/export, settings architecture, provider registry integrity.

### Phase 8 - Conversation management
Conversation collection with persistence, active conversation, summaries and Assistant integration.

### Phase 7 - AI profiles
Named profiles with system prompts, persisted and selectable per conversation.

### Phase 6 - Provider integrations
OpenAI, Groq, DeepSeek, Z.ai, Ollama, Anthropic and Gemini adapters over the shared engine and HTTP transport.

### Phase 5 - AI engine foundation
Asynchronous request engine with worker thread, streaming events, cancellation and DPAPI credentials.

### Phases 2-4 - Dual-window architecture and Assistant UI
Two top-level windows with independent ImGui contexts and swap chains, the floating Assistant, and overlay controls.

### Foundation
Native Win32 application skeleton: CMake build, DirectX 11 renderer, Dear ImGui backend, configuration and logging, storage and platform modules.
