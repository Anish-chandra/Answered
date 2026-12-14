# Moonshine worker protocol

Answered runs Moonshine speech-to-text in a managed local Python worker
(`tools/moonshine_worker.py`). The C++ client is
`src/interview/MoonshineProvider.cpp`.

## Why a worker process
`moonshine-voice` is a Python package with native model code. Running it in a
separate process keeps model crashes and Python errors away from the UI
process. The worker is assigned to a kill-on-close Windows job object, so it can
never be orphaned when Answered exits or crashes.

## Setup (performed by the user, never automatically)
```
pip install moonshine-voice
moonshine-voice download        # or the package's documented download command
```
Then configure in Answered: Interview Mode → Settings →
- Python executable (default `python`)
- Moonshine model directory (the downloaded model folder)

Answered refuses to start transcription when the script, Python or model is
missing and shows the reason. It never installs packages and never downloads
models.

## Transport
Two anonymous pipes: the worker's stdin (requests) and stdout (events), one
JSON object per line, UTF-8. Stderr is merged into stdout for diagnostics but
only JSON lines are interpreted.

## Requests (Answered → worker)
| type | fields | meaning |
|---|---|---|
| `hello` | `modelPath` | load the model and open one stream per speaker |
| `audio` | `speaker` (`interviewer`/`you`), `pcm16` (base64 of little-endian int16, 16 kHz mono) | feed audio |
| `reset` | - | drop the session (a new `hello` is required) |
| `shutdown` | - | stop and exit |

## Events (worker → Answered)
| type | fields | meaning |
|---|---|---|
| `ready` | `engine` | model loaded, streams started |
| `error` | `message` | fatal or per-request error; the C++ side marks transcription unavailable |
| `partial` | `speaker`, `text` | in-progress line (replaces the previous partial of that speaker) |
| `final` | `speaker`, `text` | completed line |
| `status` | `message` | informational |

## Guarantees
- Two independent streams: the interviewer comes from WASAPI loopback, the
  user from the microphone. They are never mixed before transcription.
- Audio is processed on-device by Moonshine; nothing is sent to a cloud
  service by the worker.
- The C++ client bounds the handshake (15 s), drains the pipe on a reader
  thread and terminates the process after a 2 s shutdown grace period.

## Verification status
The Python API used by the worker (`Transcriber`, `create_stream()`,
`add_audio()`, line events) matches the published `moonshine-voice`
documentation. It has **not** been executed in this environment because the
package and model files are not installed; live transcription is therefore
NOT TESTED. The worker falls back between the documented multi-stream and
per-speaker APIs and reports any API mismatch as an `error` event rather than
pretending to work.
