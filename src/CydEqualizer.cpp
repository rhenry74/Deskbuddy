#include "DeskBuddyFeatures.hpp"

#if DESKBUDDY_WAV_EQ
#include "CydEqualizer.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <freertos/FreeRTOS.h>

namespace {
constexpr float radiansPerHz = 6.28318530718f / 44100.0f;
portMUX_TYPE settingsLock = portMUX_INITIALIZER_UNLOCKED;
CydEqSettings eqSettings;
std::atomic<uint32_t> eqSettingsRevision{0};

int limit(int value, int low, int high) {
  return std::max(low, std::min(high, value));
}

int16_t clipPcm(float sample) {
  return static_cast<int16_t>(std::max(-32768.0f, std::min(32767.0f, sample)));
}
}

bool operator!=(const CydEqSettings &first, const CydEqSettings &second) {
  return std::memcmp(&first, &second, sizeof(first)) != 0;
}

uint32_t cydEqSettingsRevision() {
  return eqSettingsRevision.load(std::memory_order_relaxed);
}

CydEqSettings cydEqSettings(uint32_t &revision) {
  portENTER_CRITICAL(&settingsLock);
  const CydEqSettings snapshot = eqSettings;
  revision = cydEqSettingsRevision();
  portEXIT_CRITICAL(&settingsLock);
  return snapshot;
}

void normalizeCydEqSettings(CydEqSettings &settings) {
  for (auto &band : settings.bands) {
    band.frequency = limit(band.frequency, cydEqMinFrequency, cydEqMaxFrequency);
    band.qHundredths = limit(band.qHundredths, cydEqMinQ, cydEqMaxQ);
    band.gainHalfDb = limit(band.gainHalfDb, -cydEqGainLimitHalfDb, cydEqGainLimitHalfDb);
  }
  settings.attenuationHalfDb = std::min(settings.attenuationHalfDb, cydEqMaxAttenuationHalfDb);
}

CydEqSettings cydEqPlaybackSettings(const CydEqPresets &presets) {
  return presets.flat ? CydEqSettings{} : presets.slots[presets.active == 1];
}

void setCydEqSettings(CydEqSettings settings) {
  normalizeCydEqSettings(settings);
  portENTER_CRITICAL(&settingsLock);
  if (eqSettings != settings) {
    eqSettings = settings;
    eqSettingsRevision.fetch_add(1, std::memory_order_relaxed);
  }
  portEXIT_CRITICAL(&settingsLock);
}

CydEqSettings cydEqSettingsFromLegacyGains(uint32_t packed) {
  CydEqSettings settings;
  for (auto &band : settings.bands) {
    const int value = packed & 31u;
    band.gainHalfDb = value >= 16 ? value - 32 : value;
    packed >>= 5;
  }
  return cydEqSettingsFromWholeDb(settings);
}

CydEqSettings cydEqSettingsFromWholeDb(CydEqSettings settings) {
  for (auto &band : settings.bands) {
    band.gainHalfDb = limit(2 * band.gainHalfDb, -cydEqGainLimitHalfDb, cydEqGainLimitHalfDb);
  }
  settings.attenuationHalfDb = limit(2 * settings.attenuationHalfDb, 0, cydEqMaxAttenuationHalfDb);
  return settings;
}

float CydEqualizer::Band::process(float input, unsigned channel) {
  float *state = delay[channel];
  const float out = b0 * input + state[0];
  state[0] = b1 * input - a1 * out + state[1];
  state[1] = b2 * input - a2 * out;
  return out;
}

void CydEqualizer::configure(const CydEqSettings &settings) {
  activeCount = 0;
  setAttenuation(settings.attenuationHalfDb);
  for (unsigned i = 0; i < cydEqBandCount; ++i) {
    const auto &control = settings.bands[i];
    const int gain = control.gainHalfDb;
    if (gain == 0) continue;

    // The 5Tooth topology uses low/high shelves around three peaking bands.
    const float a = powf(10.0f, gain / 80.0f);
    const float omega = radiansPerHz * control.frequency;
    const float cosine = cosf(omega);
    const bool shelf = i == 0 || i == cydEqBandCount - 1;
    const float alpha = sinf(omega) * 50.0f / control.qHundredths;
    Band &band = bands[activeCount++];
    float a0;
    if (shelf) {
      const float direction = i == 0 ? 1.0f : -1.0f;
      const float sum = a + 1.0f;
      const float difference = a - 1.0f;
      const float root = 2.0f * sqrtf(a) * alpha;
      const float numerator = sum - direction * difference * cosine;
      const float denominator = sum + direction * difference * cosine;
      a0 = denominator + root;
      band = {a * (numerator + root), 2.0f * a * (direction * difference - sum * cosine),
              a * (numerator - root), -2.0f * (direction * difference + sum * cosine),
              denominator - root, {}};
    } else {
      a0 = 1.0f + alpha / a;
      band = {1.0f + alpha * a, -2.0f * cosine, 1.0f - alpha * a,
              -2.0f * cosine, 1.0f - alpha / a, {}};
    }
    band.b0 /= a0;
    band.b1 /= a0;
    band.b2 /= a0;
    band.a1 /= a0;
    band.a2 /= a0;
  }
}

void CydEqualizer::setAttenuation(uint16_t halfDb) {
  preamp = halfDb ? powf(10.0f, -static_cast<float>(halfDb) / 40.0f) : 1.0f;
}

void CydEqualizer::process(uint32_t *frames, size_t count) {
  if (!isProcessing()) return;
  for (size_t i = 0; i < count; ++i) {
    const uint32_t frame = frames[i];
    float left = static_cast<int16_t>(frame) * preamp;
    float right = static_cast<int16_t>(frame >> 16) * preamp;
    for (unsigned band = 0; band < activeCount; ++band) {
      left = bands[band].process(left, 0);
      right = bands[band].process(right, 1);
    }
    frames[i] = static_cast<uint16_t>(clipPcm(left)) |
        (static_cast<uint32_t>(static_cast<uint16_t>(clipPcm(right))) << 16);
  }
}

float CydEqualizer::responseDb(float frequency) const {
  const float angle = radiansPerHz * frequency;
  const float c1 = cosf(angle), s1 = sinf(angle);
  const float c2 = cosf(2.0f * angle), s2 = sinf(2.0f * angle);
  float power = 1.0f;
  for (unsigned i = 0; i < activeCount; ++i) {
    const Band &b = bands[i];
    const float nr = b.b0 + b.b1 * c1 + b.b2 * c2;
    const float ni = b.b1 * s1 + b.b2 * s2;
    const float dr = 1.0f + b.a1 * c1 + b.a2 * c2;
    const float di = b.a1 * s1 + b.a2 * s2;
    power *= (nr * nr + ni * ni) / (dr * dr + di * di);
  }
  return 10.0f * log10f(std::max(power, 1.0e-12f));
}

uint16_t cydEqLegacyAttenuation(const CydEqSettings &settings) {
  const auto hasBoost = [](const CydEqBand &band) { return band.gainHalfDb > 0; };
  if (std::none_of(settings.bands, settings.bands + cydEqBandCount, hasBoost)) return 0;

  // Keep the old automatic headroom when loading a preset saved before manual attenuation.
  CydEqualizer equalizer;
  equalizer.configure(settings);
  float peak = 0.0f;
  for (float frequency = 20.0f; frequency <= 22050.0f; frequency *= 1.2589254f) {
    peak = std::max(peak, equalizer.responseDb(frequency));
  }
  for (const auto &band : settings.bands) {
    peak = std::max(peak, equalizer.responseDb(band.frequency));
  }
  return limit(static_cast<int>(ceilf(2.0f * peak)), 0, cydEqMaxAttenuationHalfDb);
}
#endif
