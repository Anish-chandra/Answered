#pragma once

// Compatibility header.
//
// The WASAPI capture engine now lives in src/audio/WasapiAudioCapture. The
// Interview Mode code keeps its previous names through these aliases so there
// is exactly one WASAPI implementation in the application.

#include "audio/WasapiAudioCapture.h"

namespace answered::interview {

using AudioDeviceInfo = answered::audio::AudioDeviceInfo;
using AudioCaptureConfig = answered::audio::AudioCaptureConfig;
using AudioCaptureService = answered::audio::WasapiAudioCapture;

} // namespace answered::interview
