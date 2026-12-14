# Configuration

## Where settings live

| Data | Location |
|---|---|
| Non-secret settings | `%APPDATA%\Answered\settings.json` |
| API keys (DPAPI-protected) | `%APPDATA%\Answered\secure\ai_key_<provider>.dat` |
| Logs | `%LOCALAPPDATA%\Answered\answered.log` |
| Browser profiles | `%LOCALAPPDATA%\Answered\WebView2` and `...\WebView2\Assistant` |

There is no `.env` file and no environment-variable credential loading.

## API keys

Keys are configured in the application:

- Assistant -> **Configure** -> API key, or
- Dashboard -> **Settings** -> AI Providers.

They are encrypted with Windows DPAPI for the current user. Only
"configured"/"not configured" is displayed - never the key itself. Removing a
key deletes the protected blob.

## AI providers

Provider and model are selected in the Assistant's configuration popup. Base
URLs are compiled in per provider; Ollama uses a configurable local server URL
(default `http://localhost:11434`, stored as a non-secret setting).

## Hotkeys

Dashboard -> Settings -> Hotkeys. Each of the 13 actions can be recorded, reset,
disabled or reset all. Shortcuts are stored as:

```
hotkey.<action>.vk      virtual key code
hotkey.<action>.mods    MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN bitmask
hotkey.<action>.enabled 1/0
```

## Audio and interview settings

Stored under `audio.*` and `interview.*` keys in settings.json:

- `audio.two_source`, `audio.interviewer_device`, `audio.microphone_device`,
  `audio.single_source_device`, `audio.single_source_interviewer`,
  `audio.silence_ms`, `audio.language`, `audio.preferred_provider`,
  `audio.fallback`, `audio.auto_submit`.
- `interview.*`: profile fields, engine/model paths, device ids, consent,
  behavior flags.

Unknown settings are preserved on save. Invalid values fall back to defaults.

## Local transcription (Moonshine)

1. Install the Python package (user action): `pip install moonshine-voice`.
2. Download a model with the package's documented download command.
3. Set the Python executable and model directory in Interview Mode -> Settings.

Answered never installs packages or downloads models itself. If they are
missing, the UI reports that transcription is unavailable.

## Clearing data

Settings and Interview screens offer reset/clear actions. API keys are removed
individually from the provider configuration. Conversation data can be deleted
from Dashboard -> Conversations. Nothing is deleted without confirmation.
