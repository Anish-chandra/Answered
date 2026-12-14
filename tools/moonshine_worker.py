#!/usr/bin/env python3
"""Moonshine speech-to-text worker for Answered.

Protocol: JSON lines on stdin/stdout. See docs/moonshine_worker_protocol.md.

Requirements (never installed automatically by Answered):
    pip install moonshine-voice
    # model files downloaded with the package's own download command

The worker keeps two independent transcription streams (interviewer system
audio and user microphone) and emits partial/final lines tagged with the
speaker. It never sends audio anywhere: Moonshine runs on-device.
"""

import array
import base64
import json
import sys


def emit(message):
    sys.stdout.write(json.dumps(message) + "\n")
    sys.stdout.flush()


def make_listener(event_listener_base, speaker):
    class _Listener(event_listener_base):
        def on_line_text_changed(self, event):
            try:
                text = event.line.text
            except Exception:
                text = ""
            if text:
                emit({"type": "partial", "speaker": speaker, "text": text})

        def on_line_completed(self, event):
            try:
                text = event.line.text
            except Exception:
                text = ""
            if text:
                emit({"type": "final", "speaker": speaker, "text": text})

    return _Listener()


def open_engine(model_path):
    from moonshine_voice import Transcriber, TranscriptEventListener

    transcriber = Transcriber(model_path=model_path)
    streams = {}

    # Preferred: one transcriber, one stream per speaker (documented
    # multi-source API).
    try:
        for speaker in ("interviewer", "you"):
            stream = transcriber.create_stream()
            stream.add_listener(make_listener(TranscriptEventListener, speaker))
            stream.start()
            streams[speaker] = stream
        return {"transcriber": transcriber, "streams": streams}
    except Exception:
        pass

    # Fallback: one transcriber per speaker using the documented
    # Transcriber API (add_listener / start / add_audio).
    try:
        for speaker in ("interviewer", "you"):
            individual = Transcriber(model_path=model_path)
            individual.add_listener(make_listener(TranscriptEventListener, speaker))
            individual.start()
            streams[speaker] = individual
        return {"transcriber": transcriber, "streams": streams}
    except Exception as exc:
        emit({"type": "error", "message": "Moonshine failed to load: %s" % exc})
        return None


def stop_engine(engine):
    for stream in engine.get("streams", {}).values():
        try:
            stream.stop()
        except Exception:
            pass
    transcriber = engine.get("transcriber")
    if transcriber is not None:
        for method in ("stop", "close"):
            try:
                getattr(transcriber, method)()
            except Exception:
                pass


def main():
    engine = None
    for raw in sys.stdin:
        raw = raw.strip()
        if not raw:
            continue
        try:
            message = json.loads(raw)
        except Exception:
            continue
        kind = message.get("type")

        if kind == "hello":
            model_path = message.get("modelPath", "")
            if not model_path:
                emit({"type": "error",
                      "message": "No Moonshine model directory is configured."})
                continue
            engine = open_engine(model_path)
            if engine is not None:
                emit({"type": "ready", "engine": "moonshine"})

        elif kind == "audio":
            if engine is None:
                continue
            speaker = message.get("speaker", "you")
            stream = engine["streams"].get(speaker)
            if stream is None:
                continue
            try:
                pcm = base64.b64decode(message.get("pcm16", ""))
                samples = array.array("h")
                samples.frombytes(pcm)
                audio = [sample / 32768.0 for sample in samples]
                stream.add_audio(audio, 16000)
            except Exception as exc:
                emit({"type": "error", "message": "Audio processing failed: %s" % exc})

        elif kind == "reset":
            # A new session: stop and restart the streams.
            if engine is not None:
                stop_engine(engine)
                engine = None
                emit({"type": "status", "message": "Worker reset; send hello again."})

        elif kind == "shutdown":
            break

    if engine is not None:
        stop_engine(engine)


if __name__ == "__main__":
    main()
