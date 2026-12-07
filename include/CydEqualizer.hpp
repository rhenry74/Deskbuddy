#pragma once

#include <stddef.h>
#include <stdint.h>

constexpr unsigned cydEqBandCount = 5;
constexpr int cydEqGainLimitHalfDb = 24;
constexpr uint16_t cydEqMaxAttenuationHalfDb = 120;
constexpr int cydEqMinFrequency = 20;
constexpr int cydEqMaxFrequency = 20000;
constexpr int cydEqMinQ = 10;
constexpr int cydEqMaxQ = 1000;

struct CydEqBand {
  uint16_t frequency;
  uint16_t qHundredths;
  int16_t gainHalfDb;
};

struct CydEqSettings {
  CydEqBand bands[cydEqBandCount] = {
      {180, 70, 0}, {500, 100, 0}, {1500, 100, 0}, {4000, 100, 0}, {6000, 70, 0}};
  uint16_t attenuationHalfDb = 0;
};
static_assert(sizeof(CydEqSettings) == 32, "EQ settings are stored as a 32-byte record");

struct CydEqPresets {
  CydEqSettings slots[2];
  uint8_t active = 0;
  uint8_t flat = 0;
};
static_assert(sizeof(CydEqPresets) == 66, "EQ presets are stored as a 66-byte record");

bool operator!=(const CydEqSettings &first, const CydEqSettings &second);
void normalizeCydEqSettings(CydEqSettings &settings);
CydEqSettings cydEqPlaybackSettings(const CydEqPresets &presets);
uint32_t cydEqSettingsRevision();
CydEqSettings cydEqSettings(uint32_t &revision);
void setCydEqSettings(CydEqSettings settings);
CydEqSettings cydEqSettingsFromLegacyGains(uint32_t packed);
CydEqSettings cydEqSettingsFromWholeDb(CydEqSettings settings);
uint16_t cydEqLegacyAttenuation(const CydEqSettings &settings);

class CydEqualizer {
public:
  void configure(const CydEqSettings &settings);
  void setAttenuation(uint16_t halfDb);
  bool isProcessing() const { return activeCount != 0 || preamp != 1.0f; }
  void process(uint32_t *frames, size_t count);
  float responseDb(float frequency) const;

private:
  struct Band {
    float b0, b1, b2, a1, a2;
    float delay[2][2];

    float process(float input, unsigned channel);
  };

  Band bands[cydEqBandCount];
  unsigned activeCount = 0;
  float preamp = 1.0f;
};
