# Changelog

All notable changes to Answered are documented in this file.

The project follows [Keep a Changelog](https://keepachangelog.com/) conventions.
Release versions will follow Semantic Versioning once versioned releases exist.
Dates are intentionally omitted where no verified release date exists; dated
per-phase reports are kept locally and are not part of this repository.

## [Unreleased]

### Added
- Animated README showcase with self-hosted hero banner, Assistant tour animation and genuine application screenshots.
- Consolidated module navigation and Dashboard conversations screen (Phase 9E).
- Interview Mode and Audio tab with WASAPI capture, Whisper client and interviewer-only routing (Phase 10).
- Local Moonshine worker protocol documentation (`docs/moonshine_worker_protocol.md`).

### Fixed
- Windows CI failure: `src/core/ConversationManager.cpp` was stored as UTF-16 LE with a BOM; GitHub's text checkout mangled it into invalid C++ tokens (C4067/C3872/C4430/C2146/C1003). Converted to UTF-8 with identical content.
- Assistant Browser sections opened programmatically never rendered (tab/section state desynchronization).
- Browser asynchronous errors were not displayed and could not be retried.
- Snip could capture an occluding window (including Answered) through a screen-derived capture fallback; background capture is now `PrintWindow`-only.
- ImGui context leak from the window procedure and use-after-free at ImGui shutdown.
- AI worker thread had no exception boundary.
- Hotkey and audio settings were not persisted because `ConfigManager::setSetting` ignored unknown keys; generic `custom_settings` storage added.

### Changed
- Windows CI workflow: concurrency guard, captured test output and artifact upload.
- `.gitignore` root-anchors `build/` so the vendored WebView2 SDK is not hidden.

### Security
- DPAPI credential storage preserved; API keys are never logged or written to settings.
- Password and credential controls excluded from UI Automation inspection.
- Background capture can no longer include another application's window.
- No secret or private file is present in the published tree or its history (see the security audit reports).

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
