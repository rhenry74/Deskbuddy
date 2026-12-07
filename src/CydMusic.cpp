#include "DeskBuddyFeatures.hpp"

#if DESKBUDDY_SD_WAV
#include <Arduino.h>
#include <SD.h>
#include <atomic>
#include <esp_attr.h>
#if DESKBUDDY_RADIO
#include <WiFi.h>
#include <cerrno>
#include <esp_coexist.h>
#include <lwip/sockets.h>
#endif
#if DESKBUDDY_SD_MP3
extern "C" {
#include <libhelix-mp3/coder.h>
}
#include <esp_heap_caps.h>
#include <memory>
#endif

#include "CydMusic.hpp"
#include "CydSpi.hpp"
#if DESKBUDDY_WAV_EQ
#include "CydEqualizer.hpp"
#endif

#if DESKBUDDY_SD_MP3
namespace {
// Only the playback task on core 0 accesses this memory. The shared PCM ring
// remains in RTC slow memory where both cores can access it.
constexpr size_t mp3PcmSamples = MAX_NGRAN * MAX_NCHAN * MAX_NSAMP;
RTC_FAST_ATTR int16_t mp3Pcm[mp3PcmSamples];
RTC_FAST_ATTR struct {
  MP3DecInfo decoder;
  FrameHeader frame;
  SideInfo side;
  ScaleFactorInfo scales;
  DequantInfo dequant;
} mp3State;

// Helix accesses the transform state only through 32-bit integers. Keeping it
// in instruction RAM leaves more byte-addressable heap for Bluetooth.
IRAM_ATTR IMDCTInfo mp3Transform;
constexpr uint32_t decoderHeapCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

void *allocateDecoderHeap(size_t size) {
  void *pointer = heap_caps_calloc(1, size, decoderHeapCaps);
  if (!pointer) {
    Serial.printf("SD audio: MP3 needs %u contiguous bytes, data heap has %u free with %u in the largest block\n",
                  static_cast<unsigned>(size), static_cast<unsigned>(heap_caps_get_free_size(decoderHeapCaps)),
                  static_cast<unsigned>(heap_caps_get_largest_free_block(decoderHeapCaps)));
  }
  return pointer;
}
}  // namespace

// Platform buffer hooks for the pinned Helix decoder.
extern "C" void FreeBuffers(MP3DecInfo *decoder) {
  if (!decoder) return;
  heap_caps_free(decoder->SubbandInfoPS);
  heap_caps_free(decoder->HuffmanInfoPS);
}

extern "C" MP3DecInfo *AllocateBuffers() {
  memset(&mp3State, 0, sizeof(mp3State));
  // Volatile word stores prevent the compiler from using byte writes to IRAM.
  auto *words = reinterpret_cast<volatile uint32_t *>(&mp3Transform);
  for (size_t i = 0; i < sizeof(mp3Transform) / sizeof(*words); ++i) words[i] = 0;
  auto &decoder = mp3State.decoder;
  decoder.FrameHeaderPS = &mp3State.frame;
  decoder.SideInfoPS = &mp3State.side;
  decoder.ScaleFactorInfoPS = &mp3State.scales;
  decoder.DequantInfoPS = &mp3State.dequant;
  decoder.IMDCTInfoPS = &mp3Transform;
  decoder.SubbandInfoPS = allocateDecoderHeap(sizeof(SubbandInfo));
  if (!decoder.SubbandInfoPS) return nullptr;
  decoder.HuffmanInfoPS = allocateDecoderHeap(sizeof(HuffmanInfo));
  if (!decoder.HuffmanInfoPS) {
    FreeBuffers(&decoder);
    return nullptr;
  }
  return &decoder;
}
#endif

namespace {
constexpr size_t rtcRingFrames = 1536;
#if defined(DESKBUDDY_SD_PCM_EXTRA_FRAMES) && DESKBUDDY_SD_PCM_EXTRA_FRAMES > 0
uint32_t extraSamples[DESKBUDDY_SD_PCM_EXTRA_FRAMES];
constexpr size_t ringFrames = rtcRingFrames + DESKBUDDY_SD_PCM_EXTRA_FRAMES;
#else
constexpr size_t ringFrames = rtcRingFrames;
#endif
constexpr size_t prefillFrames = ringFrames - 256;
constexpr uint32_t playbackTimeoutMs = 8000;
constexpr uint32_t maxHeaderBytes = 64 * 1024;
constexpr size_t frameBytes = sizeof(uint32_t);

// RTC slow RAM is accessible to both the SD task and the Bluetooth callback.
// Reset the ring indices at each play. Only newly written frames are consumed.
RTC_NOINIT_ATTR volatile uint32_t samples[rtcRingFrames];

volatile uint32_t &ringSample(size_t index) {
#if defined(DESKBUDDY_SD_PCM_EXTRA_FRAMES) && DESKBUDDY_SD_PCM_EXTRA_FRAMES > 0
  if (index >= rtcRingFrames) return extraSamples[index - rtcRingFrames];
#endif
  return samples[index];
}
portMUX_TYPE bufferLock = portMUX_INITIALIZER_UNLOCKED;
size_t ringHead = 0;
size_t ringUsed = 0;
size_t pcmRequests = 0;
size_t pcmShortRequests = 0;
bool pcmEnding = false;
std::atomic<CydMusicState> state{CydMusicState::Idle};
enum class MusicCommand { Play, Stop, Skip };
std::atomic<MusicCommand> command{MusicCommand::Play};
std::atomic<bool> paused{false};
uint32_t requestedMs = 0;
String requestedPath;
String listingFolder;
CydMusicPage page;
File pageDirectory;
size_t listingIndex = 0;
String pageLookahead;
bool pageLookaheadDirectory = false;
bool resetPageDirectory = false;
portMUX_TYPE trackLock = portMUX_INITIALIZER_UNLOCKED;
char currentTrack[256] = {};

bool trackInterrupted() {
  return command.load() != MusicCommand::Play;
}

bool waitWhilePaused() {
  if (!paused.load()) return false;
  while (paused.load() && !trackInterrupted()) vTaskDelay(pdMS_TO_TICKS(10));
  return true;
}

bool hasExtension(const String &path, const char *extension) {
  const size_t length = path.length();
  return length > 4 && path[0] == '/' && strcasecmp(path.c_str() + length - 4, extension) == 0;
}

bool isMusicPath(const String &path) {
#if DESKBUDDY_SD_MP3
  if (hasExtension(path, ".mp3")) return true;
#endif
  return hasExtension(path, ".wav");
}

bool isRadioPath(const String &path) {
#if DESKBUDDY_RADIO
  return hasExtension(path, ".ird");
#else
  return false;
#endif
}

void publishTrack(const String &path) {
  const int separator = path.lastIndexOf('/');
  portENTER_CRITICAL(&trackLock);
  strlcpy(currentTrack, path.c_str() + separator + 1, sizeof(currentTrack));
  portEXIT_CRITICAL(&trackLock);
}

String nextTrack(const String &current, bool includeStations) {
  const int separator = current.lastIndexOf('/');
  const String folder = separator == 0 ? String("/") : current.substring(0, separator);
  File directory;
  {
    CydSpiLock card(CydSpiDevice::Sd);
    if (!folder.isEmpty()) directory = SD.open(folder, FILE_READ);
  }
  bool foundCurrent = false;
  String path;
  if (directory && directory.isDirectory()) {
    unsigned scanned = 0;
    while (!trackInterrupted()) {
      bool isDirectory = false;
      {
        CydSpiLock card(CydSpiDevice::Sd);
        path = directory.getNextFileName(&isDirectory);
      }
      if (path.isEmpty() ||
          (foundCurrent && !isDirectory && (isMusicPath(path) || (includeStations && isRadioPath(path))))) break;
      foundCurrent |= path == current;
      path = "";
      if (++scanned % 8 == 0) vTaskDelay(1);
    }
  }
  CydSpiLock card(CydSpiDevice::Sd);
  directory.close();
  return path;
}

uint16_t little16(const uint8_t *data) {
  return uint16_t(data[0]) | (uint16_t(data[1]) << 8);
}

uint32_t little32(const uint8_t *data) {
  return uint32_t(little16(data)) | (uint32_t(little16(data + 2)) << 16);
}

// On success, file is positioned at the first PCM frame.
uint32_t readWavHeader(File &file) {
  uint8_t header[16];
  if (file.read(header, 12) != 12 || memcmp(header, "RIFF", 4) ||
      memcmp(header + 8, "WAVE", 4)) return 0;
  const uint32_t riffSize = little32(header + 4);
  if (riffSize < 4 || riffSize > file.size() - 8) return 0;

  const uint32_t fileEnd = riffSize + 8;
  bool formatSeen = false;
  while (file.position() <= fileEnd - 8 && file.position() < maxHeaderBytes) {
    if (file.read(header, 8) != 8) return 0;
    const uint32_t length = little32(header + 4);
    const uint32_t start = file.position();
    if (length > fileEnd - start) return 0;

    if (memcmp(header, "data", 4) == 0) {
      return formatSeen && length % frameBytes == 0 ? length : 0;
    }
    if (memcmp(header, "fmt ", 4) == 0) {
      if (length < sizeof(header) || file.read(header, sizeof(header)) != sizeof(header) ||
          little16(header) != 1 || little16(header + 2) != 2 || little32(header + 4) != 44100 ||
          little16(header + 12) != frameBytes || little16(header + 14) != 16) return 0;
      formatSeen = true;
    }

    const uint32_t paddedLength = length + (length & 1u);
    if (paddedLength < length || paddedLength > fileEnd - start ||
        !file.seek(start + paddedLength)) return 0;
  }
  return 0;
}

size_t bufferedFrames() {
  portENTER_CRITICAL(&bufferLock);
  const size_t count = ringUsed;
  portEXIT_CRITICAL(&bufferLock);
  return count;
}

void appendPcm(const void *pcm, size_t count) {
  const auto *bytes = static_cast<const uint8_t *>(pcm);
  portENTER_CRITICAL(&bufferLock);
  size_t end = (ringHead + ringUsed) % ringFrames;
  for (size_t i = 0; i < count; ++i) {
    uint32_t frame;
    memcpy(&frame, bytes + i * frameBytes, frameBytes);
    ringSample(end) = frame;
    if (++end == ringFrames) end = 0;
  }
  ringUsed += count;
  portEXIT_CRITICAL(&bufferLock);
}

void markPcmEnding() {
  portENTER_CRITICAL(&bufferLock);
  pcmEnding = true;
  portEXIT_CRITICAL(&bufferLock);
}

void startBufferedPlayback(const String &path) {
  CydMusicState opening = CydMusicState::Opening;
  if (state.compare_exchange_strong(opening, CydMusicState::Playing)) {
    Serial.printf("SD audio: playing %s\n", path.c_str());
  }
}

CydMusicState streamWav(File &file, uint32_t remainingBytes, const String &path) {
  uint32_t chunk[256];
#if DESKBUDDY_WAV_EQ
  CydEqualizer equalizer;
  uint32_t eqRevision;
  CydEqSettings eqSettings = cydEqSettings(eqRevision);
  equalizer.configure(eqSettings);
#endif
  constexpr size_t chunkFrames = sizeof(chunk) / frameBytes;
  uint32_t remaining = remainingBytes / frameBytes;
  uint32_t lastProgress = millis();
  size_t previousSize = 0;
  while (!trackInterrupted()) {
    if (waitWhilePaused()) lastProgress = millis();
    if (trackInterrupted()) break;
    const size_t size = bufferedFrames();
    if (size != previousSize) lastProgress = millis();
    previousSize = size;
    if (size == 0 && remaining == 0) return CydMusicState::Idle;

    const size_t amount = std::min<uint32_t>(remaining, std::min(chunkFrames, ringFrames - size));
    if (amount && (amount == chunkFrames || amount == remaining)) {
      const size_t bytes = amount * frameBytes;
      {
        CydSpiLock card(CydSpiDevice::Sd);
        if (file.read(reinterpret_cast<uint8_t *>(chunk), bytes) != bytes) {
          Serial.printf("SD audio: short read from %s\n", path.c_str());
          return CydMusicState::PlaybackError;
        }
      }
#if DESKBUDDY_WAV_EQ
      // Flat playback only checks the revision before queuing the original PCM.
      if (cydEqSettingsRevision() != eqRevision) {
        const CydEqSettings nextSettings = cydEqSettings(eqRevision);
        if (memcmp(eqSettings.bands, nextSettings.bands, sizeof(eqSettings.bands)) == 0) {
          equalizer.setAttenuation(nextSettings.attenuationHalfDb);
        } else {
          equalizer.configure(nextSettings);
        }
        eqSettings = nextSettings;
      }
      if (equalizer.isProcessing()) equalizer.process(chunk, amount);
#endif
      appendPcm(chunk, amount);
      remaining -= amount;
      if (remaining == 0) markPcmEnding();
      lastProgress = millis();

      if (remaining == 0 || bufferedFrames() >= prefillFrames) {
        startBufferedPlayback(path);
      }
    } else {
      if (millis() - lastProgress >= playbackTimeoutMs) {
        Serial.printf("SD audio: Bluetooth did not drain %u buffered frames\n", static_cast<unsigned>(size));
        return CydMusicState::PlaybackError;
      }
      vTaskDelay(1);
    }
  }
  return CydMusicState::Idle;
}

#if DESKBUDDY_SD_MP3
constexpr unsigned outputSampleRate = 44100;
constexpr size_t maxMp3FrameBytes = 1441;
// Use the remaining RTC slow RAM for compressed frames to preserve the Bluetooth heap.
RTC_NOINIT_ATTR uint8_t mp3Input[1472];
static_assert(sizeof(mp3Input) >= maxMp3FrameBytes, "MP3 input must hold one complete frame");

size_t mp3FrameLength(const uint8_t *header) {
  const unsigned version = (header[1] >> 3) & 3;
  const unsigned layer = (header[1] >> 1) & 3;
  const unsigned rateIndex = (header[2] >> 2) & 3;
  const unsigned bitrateIndex = header[2] >> 4;
  if (header[0] != 0xff || (header[1] & 0xf0) != 0xf0 || layer != 1 ||
      rateIndex == 3 || bitrateIndex == 0 || bitrateIndex == 15) return 0;

  constexpr unsigned rates[] = {44100, 48000, 32000};
  constexpr unsigned mpeg1Rates[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
  constexpr unsigned lowRates[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
  const unsigned rate = rates[rateIndex] / (version == 3 ? 1 : 2);
  const unsigned bitrate = version == 3 ? mpeg1Rates[bitrateIndex] : lowRates[bitrateIndex];
  return (version == 3 ? 144000 : 72000) * bitrate / rate + ((header[2] >> 1) & 1);
}

bool skipMp3Tag(File &file) {
  CydSpiLock card(CydSpiDevice::Sd);
  uint8_t header[10];
  if (file.read(header, sizeof(header)) != sizeof(header)) return false;
  if (memcmp(header, "ID3", 3) != 0) return file.seek(0);

  size_t tagSize = 0;
  for (size_t i = 6; i < 10; ++i) {
    if (header[i] & 0x80) return false;
    tagSize = (tagSize << 7) | header[i];
  }
  const size_t audioStart = sizeof(header) + tagSize + (header[3] == 4 && (header[5] & 0x10) ? 10 : 0);
  return audioStart < file.size() && file.seek(audioStart);
}

class Mp3Output {
 public:
  explicit Mp3Output(const String &path) : path(path) {}

  bool write(const int16_t *pcm, size_t frames, const MP3FrameInfo &info) {
    if (info.samprate == outputSampleRate && info.nChans == 2) {
      // Helix already produced the same interleaved stereo PCM format as WAV.
      if (hasPrevious && !between(previousLeft, previousRight)) return false;
      hasPrevious = false;
      rate = 0;
      return flush() && queue(pcm, frames);
    }
    if (rate != static_cast<unsigned>(info.samprate)) {
      rate = info.samprate;
      phase = 0;
      hasPrevious = false;
    }
    for (size_t i = 0; i < frames; ++i) {
      const int left = *pcm++;
      const int right = info.nChans == 2 ? *pcm++ : left;
      if (hasPrevious && !between(left, right)) return false;
      previousLeft = left;
      previousRight = right;
      hasPrevious = true;
    }
    return true;
  }

  bool finish() {
    if (hasPrevious && !between(previousLeft, previousRight)) return false;
    if (!flush()) return false;
    markPcmEnding();
    startBufferedPlayback(path);
    size_t previous = bufferedFrames();
    uint32_t lastDrain = millis();
    while (previous && !trackInterrupted()) {
      if (waitWhilePaused()) lastDrain = millis();
      if (trackInterrupted()) break;
      const size_t remaining = bufferedFrames();
      if (remaining != previous) lastDrain = millis();
      if (millis() - lastDrain >= playbackTimeoutMs) return false;
      previous = remaining;
      vTaskDelay(1);
    }
    return true;
  }

 private:
  const String &path;
  uint32_t chunk[128];
  size_t used = 0;
  int phase = 0;
  unsigned rate = 0;
  int previousLeft = 0;
  int previousRight = 0;
  bool hasPrevious = false;

  bool between(int left, int right) {
    // Phase is measured in output sample ticks per input-frame interval.
    constexpr int interval = outputSampleRate;
    while (phase < interval) {
      const int fraction = phase * 32768 / interval;
      const int outLeft = previousLeft + (left - previousLeft) * fraction / 32768;
      const int outRight = previousRight + (right - previousRight) * fraction / 32768;
      chunk[used++] = uint32_t(uint16_t(outLeft)) | (uint32_t(uint16_t(outRight)) << 16);
      if (used == sizeof(chunk) / sizeof(chunk[0]) && !flush()) return false;
      phase += rate;
    }
    phase -= interval;
    return true;
  }

  bool flush() {
    if (!queue(chunk, used)) return false;
    used = 0;
    return true;
  }

  bool queue(const void *pcm, size_t frames) {
    const auto *bytes = static_cast<const uint8_t *>(pcm);
    uint32_t lastProgress = millis();
    while (frames && !trackInterrupted()) {
      if (waitWhilePaused()) lastProgress = millis();
      if (trackInterrupted()) break;
      const size_t amount = std::min<size_t>(256, std::min(frames, ringFrames - bufferedFrames()));
      if (amount) {
        appendPcm(bytes, amount);
        bytes += amount * frameBytes;
        frames -= amount;
        lastProgress = millis();
        if (bufferedFrames() >= prefillFrames) startBufferedPlayback(path);
      } else {
        if (millis() - lastProgress >= playbackTimeoutMs) return false;
        vTaskDelay(1);
      }
    }
    return frames == 0;
  }
};

template <typename Read>
CydMusicState decodeMp3(const String &path, Read read, bool radio = false) {
  // Keep a contiguous block free for A2DP after the decoder takes its two
  // work buffers. Retry without the reservation if the decoder itself cannot fit.
  constexpr size_t bluetoothReserveBytes = 6144;
  constexpr size_t decoderBytes = sizeof(SubbandInfo) + sizeof(HuffmanInfo);
  void *reserve = nullptr;
  if (heap_caps_get_free_size(decoderHeapCaps) >= decoderBytes + bluetoothReserveBytes + 1024) {
    reserve = heap_caps_malloc(bluetoothReserveBytes, decoderHeapCaps);
  }
  const bool reserved = reserve != nullptr;
  std::unique_ptr<void, decltype(&MP3FreeDecoder)> decoder(MP3InitDecoder(), MP3FreeDecoder);
  heap_caps_free(reserve);
  if (!decoder && reserved) decoder.reset(MP3InitDecoder());
  if (!decoder) return CydMusicState::OutOfMemory;

  Mp3Output output(path);
  size_t begin = 0;
  size_t end = 0;
  bool eof = false;
  bool decoded = false;
  unsigned decodeErrors = 0;
  uint32_t longestDecodeUs = 0;
  size_t bytesWithoutAudio = 0;
  while (!trackInterrupted()) {
    waitWhilePaused();
    if (trackInterrupted()) break;
    const size_t available = end - begin;
    const size_t length = available >= 4 ? mp3FrameLength(mp3Input + begin) : 0;
    if (!eof && (available < 4 || length > available)) {
      memmove(mp3Input, mp3Input + begin, available);
      begin = 0;
      end = available;
      const int count = read(mp3Input + end, sizeof(mp3Input) - end);
      if (count < 0) {
        if (trackInterrupted()) return CydMusicState::Idle;
        if (radio) Serial.println("Radio: stream stopped supplying MP3 data");
        return radio ? CydMusicState::RadioUnavailable : CydMusicState::PlaybackError;
      }
      eof = count == 0;
      end += count;
      bytesWithoutAudio += count;
      if (radio && bytesWithoutAudio > 65536) return CydMusicState::InvalidMp3;
      if (!decoded) vTaskDelay(1);
      continue;
    }
    if (available < 4) break;
    if (!length || length > available) {
      ++begin;
      continue;
    }
    unsigned char *input = mp3Input + begin;
    begin += length;
    int bytesLeft = length;
    const uint32_t decodeStarted = micros();
    const int result = MP3Decode(decoder.get(), &input, &bytesLeft, mp3Pcm, 0);
    longestDecodeUs = std::max(longestDecodeUs, uint32_t(micros() - decodeStarted));
    if (result != ERR_MP3_NONE) {
      ++decodeErrors;
      continue;
    }

    MP3FrameInfo info;
    MP3GetLastFrameInfo(decoder.get(), &info);
    if (info.samprate < 8000 || info.samprate > 48000 || (info.nChans != 1 && info.nChans != 2) ||
        info.outputSamps <= 0 || info.outputSamps > int(mp3PcmSamples)) continue;
    bytesWithoutAudio = 0;
    if (!decoded) {
      Serial.printf("SD audio: decoded MP3 at %d Hz, %d channel(s), %u data bytes free, largest block %u\n",
                    info.samprate, info.nChans, static_cast<unsigned>(heap_caps_get_free_size(decoderHeapCaps)),
                    static_cast<unsigned>(heap_caps_get_largest_free_block(decoderHeapCaps)));
      decoded = true;
    }
    if (!output.write(mp3Pcm, info.outputSamps / info.nChans, info)) {
      return trackInterrupted() ? CydMusicState::Idle : CydMusicState::PlaybackError;
    }
  }
  Serial.printf("SD audio: MP3 decode peak %u us, %u rejected frames\n",
                static_cast<unsigned>(longestDecodeUs), decodeErrors);
  if (trackInterrupted()) return CydMusicState::Idle;
  if (!decoded) return CydMusicState::InvalidMp3;
  if (!output.finish()) return CydMusicState::PlaybackError;
  return radio ? CydMusicState::RadioEnded : CydMusicState::Idle;
}

CydMusicState streamMp3(File &file, const String &path) {
  if (!skipMp3Tag(file)) return CydMusicState::InvalidMp3;
  size_t remaining = file.size() - file.position();
  return decodeMp3(path, [&](uint8_t *buffer, size_t capacity) -> int {
    const size_t count = std::min(remaining, capacity);
    if (!count) return 0;
    CydSpiLock card(CydSpiDevice::Sd);
    if (file.read(buffer, count) != count) return -1;
    remaining -= count;
    return count;
  });
}

#if DESKBUDDY_RADIO
constexpr size_t maxStationUrl = 384;
constexpr uint32_t radioConnectTimeoutMs = 3500;

int readRadioSocket(int socket, uint8_t *data, size_t length, uint32_t started) {
  while (!trackInterrupted() && millis() - started < playbackTimeoutMs) {
    // Read directly into the caller's buffer to avoid WiFiClient's extra RX allocation.
    const int count = recv(socket, data, length, MSG_DONTWAIT);
    if (count >= 0) return count;
    if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) return -1;
    vTaskDelay(pdMS_TO_TICKS(5));
  }
  return -1;
}

bool readRadioLine(int socket, char *line, size_t capacity, uint32_t started, size_t &budget) {
  size_t used = 0;
  while (budget) {
    uint8_t byte;
    if (readRadioSocket(socket, &byte, 1, started) != 1) return false;
    --budget;
    if (byte == '\n') {
      if (used && line[used - 1] == '\r') --used;
      line[used] = '\0';
      return true;
    }
    if (byte == 0 || used + 1 >= capacity) return false;
    line[used++] = static_cast<char>(byte);
  }
  return false;
}

bool readRadioHeaders(int socket, char *line, size_t capacity) {
  size_t budget = 8192;
  const uint32_t started = millis();
  if (!readRadioLine(socket, line, capacity, started, budget)) return false;
  if (strncmp(line, "HTTP/1.0 ", 9) && strncmp(line, "HTTP/1.1 ", 9) && strncmp(line, "ICY ", 4)) return false;
  const char *status = strchr(line, ' ') + 1;
  if (strncmp(status, "200", 3) || (status[3] != ' ' && status[3] != '\0')) return false;
  while (readRadioLine(socket, line, capacity, started, budget)) {
    if (!*line) return true;
    char *value = strchr(line, ':');
    if (!value) continue;
    *value++ = '\0';
    while (*value == ' ' || *value == '\t') ++value;
    size_t length = strlen(value);
    while (length && (value[length - 1] == ' ' || value[length - 1] == '\t')) value[--length] = '\0';
    // The request asks for an uncompressed HTTP/1.0 body without ICY metadata.
    if ((!strcasecmp(line, "Transfer-Encoding") || !strcasecmp(line, "Content-Encoding")) &&
        strcasecmp(value, "identity")) return false;
    if (!strcasecmp(line, "icy-metaint") && strcmp(value, "0")) return false;
  }
  return false;
}

CydMusicState openRadio(File &file, WiFiClient &client) {
  auto *scratch = reinterpret_cast<char *>(mp3Input);
  size_t bytes;
  {
    CydSpiLock card(CydSpiDevice::Sd);
    const size_t count = std::min<size_t>(file.size(), maxStationUrl + 1);
    bytes = file.read(reinterpret_cast<uint8_t *>(scratch), count);
    file.close();
    if (!bytes || bytes != count) return CydMusicState::InvalidStation;
  }
  if (const char *newline = static_cast<const char *>(memchr(scratch, '\n', bytes))) bytes = newline - scratch;
  if (bytes > maxStationUrl || memchr(scratch, '\0', bytes)) return CydMusicState::InvalidStation;
  scratch[bytes] = '\0';
  const char *first = scratch;
  while (*first == ' ' || *first == '\t') ++first;
  while (bytes && (scratch[bytes - 1] == '\r' || scratch[bytes - 1] == ' ' || scratch[bytes - 1] == '\t')) {
    scratch[--bytes] = '\0';
  }
  if (strncasecmp(first, "http://", 7)) return CydMusicState::InvalidStation;
  const char *authority = first + 7;
  const char *target = authority + strcspn(authority, "/?");
  const char *portStart = static_cast<const char *>(memchr(authority, ':', target - authority));
  const char *hostEnd = portStart ? portStart : target;
  if (hostEnd == authority || hostEnd - authority > 253) return CydMusicState::InvalidStation;
  for (const char *p = authority; p < hostEnd; ++p) {
    const char c = *p;
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
          c == '.' || c == '-')) return CydMusicState::InvalidStation;
  }
  unsigned port = 80;
  if (portStart) {
    port = 0;
    if (portStart + 1 == target || target - portStart > 6) return CydMusicState::InvalidStation;
    for (const char *p = portStart + 1; p < target; ++p) {
      if (*p < '0' || *p > '9') return CydMusicState::InvalidStation;
      port = port * 10 + (*p - '0');
    }
    if (!port || port > 65535) return CydMusicState::InvalidStation;
  }
  for (const char *p = target; *p; ++p) {
    if (*p <= ' ' || *p >= 127 || *p == '#' || *p == '\\') return CydMusicState::InvalidStation;
  }
  if (WiFi.status() != WL_CONNECTED) return CydMusicState::RadioOffline;
  if (trackInterrupted()) return CydMusicState::Idle;

  // Temporarily terminate the host without allocating a second URL buffer.
  char *hostBoundary = scratch + (hostEnd - scratch);
  const char saved = *hostBoundary;
  *hostBoundary = '\0';
  const bool connected = client.connect(authority, static_cast<uint16_t>(port), radioConnectTimeoutMs);
  *hostBoundary = saved;
  if (!connected || trackInterrupted()) return CydMusicState::RadioUnavailable;
  const size_t authorityLength = target - authority;
  char *request = scratch + maxStationUrl + 1;
  const size_t capacity = sizeof(mp3Input) - (maxStationUrl + 1);
  const int length = snprintf(request, capacity,
      "GET %s%s HTTP/1.0\r\nHost: %.*s\r\nUser-Agent: DeskBuddy\r\n"
      "Icy-MetaData: 0\r\nAccept: audio/mpeg, */*\r\nConnection: close\r\n\r\n",
      *target == '/' ? "" : "/", target, static_cast<int>(authorityLength), authority);
  if (length <= 0 || static_cast<size_t>(length) >= capacity ||
      client.write(reinterpret_cast<const uint8_t *>(request), length) != static_cast<size_t>(length) ||
      !readRadioHeaders(client.fd(), scratch, sizeof(mp3Input))) return CydMusicState::RadioUnavailable;
  Serial.printf("Radio: stream connected, %u data bytes free\n",
                static_cast<unsigned>(heap_caps_get_free_size(decoderHeapCaps)));
  return CydMusicState::Idle;
}

CydMusicState streamRadio(File &file, const String &path) {
  WiFiClient client;
  const CydMusicState opened = openRadio(file, client);
  if (opened != CydMusicState::Idle || trackInterrupted()) return opened;
  const bool preferredBluetooth = esp_coex_preference_set(ESP_COEX_PREFER_BT) == ESP_OK;
  Serial.println(preferredBluetooth ? "Radio: Bluetooth RF preference active" : "Radio: Bluetooth RF preference unavailable");
  const auto result = decodeMp3(path, [&](uint8_t *buffer, size_t capacity) -> int {
    return readRadioSocket(client.fd(), buffer, capacity, millis());
  }, true);
  if (preferredBluetooth) esp_coex_preference_set(ESP_COEX_PREFER_BALANCE);
  return result;
}
#endif
#endif

CydMusicState playTrack(const String &path) {
  File file;
  const bool radio = isRadioPath(path);
  uint32_t dataLength = 0;
  {
    CydSpiLock card(CydSpiDevice::Sd);
    file = SD.open(path, FILE_READ);
    if (!file || file.isDirectory()) {
      file.close();
      return CydMusicState::NoTrack;
    }
    if (hasExtension(path, ".wav")) dataLength = readWavHeader(file);
  }

#if DESKBUDDY_SD_MP3
  const bool mp3 = hasExtension(path, ".mp3");
#else
  constexpr bool mp3 = false;
#endif
  CydMusicState result = CydMusicState::InvalidTrack;
  if ((dataLength || mp3 || radio) && !trackInterrupted()) {
    publishTrack(path);
    portENTER_CRITICAL(&bufferLock);
    ringHead = 0;
    ringUsed = 0;
    pcmRequests = 0;
    pcmShortRequests = 0;
    pcmEnding = false;
    portEXIT_CRITICAL(&bufferLock);
#if DESKBUDDY_RADIO
    if (radio) {
      result = streamRadio(file, path);
    } else
#endif
#if DESKBUDDY_SD_MP3
    result = mp3 ? streamMp3(file, path) : streamWav(file, dataLength, path);
#else
    result = streamWav(file, dataLength, path);
#endif
    portENTER_CRITICAL(&bufferLock);
    const unsigned requests = pcmRequests;
    const unsigned shortRequests = pcmShortRequests;
    const unsigned queued = ringUsed;
    portEXIT_CRITICAL(&bufferLock);
    Serial.printf("SD audio: %u PCM requests, %u short before end, %u frames queued, %u bytes of stack unused\n",
                  requests, shortRequests, queued, static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
  }

  if (file) {
    CydSpiLock card(CydSpiDevice::Sd);
    file.close();
  }
  return result;
}

void musicTask(void *) {
  bool mounted;
  {
    CydSpiLock card(CydSpiDevice::Sd);
    mounted = mountCydSdCard(card);
  }

  CydMusicState result = mounted ? CydMusicState::Idle : CydMusicState::NoCard;
  if (mounted) {
    String path = std::move(requestedPath);
    bool playedFirst = false;
    while (!path.isEmpty() && !trackInterrupted()) {
      result = playTrack(path);
      state = CydMusicState::Opening;
      paused = false;
      MusicCommand skip = MusicCommand::Skip;
      const bool skipped = command.compare_exchange_strong(skip, MusicCommand::Play);
      if (skipped) {
        result = CydMusicState::Idle;
      } else if (trackInterrupted()) {
        break;
      }
      if (result == CydMusicState::Idle) {
        playedFirst = true;
      } else if (playedFirst && (result == CydMusicState::InvalidTrack || result == CydMusicState::InvalidMp3 ||
                                result == CydMusicState::NoTrack)) {
        Serial.printf("SD audio: skipping %s\n", path.c_str());
        result = CydMusicState::Idle;
      } else {
        break;
      }
      path = nextTrack(path, skipped);
    }
  }

  const bool canceled = command.load() == MusicCommand::Stop;
  paused = false;
  state = canceled ? CydMusicState::Idle : result;
  Serial.print("SD audio: ");
  Serial.println(canceled ? "stopped" : result == CydMusicState::Idle ? "finished" : cydMusicStatusText(result));
  vTaskDelete(nullptr);
}
}  // namespace

bool requestCydMusicPage(const String &folder, size_t first) {
  if (page.loading || !folder.startsWith("/")) return false;
  // Reuse the visible rows and keep reading from the saved directory cursor.
  if (pageDirectory && !pageLookahead.isEmpty() && folder == listingFolder &&
      first > page.first && first - page.first <= page.count) {
    const size_t step = first - page.first;
    page.count -= step;
    for (size_t i = 0; i < page.count; ++i) {
      page.paths[i] = std::move(page.paths[i + step]);
      page.directories[i] = page.directories[i + step];
    }
    page.paths[page.count] = std::move(pageLookahead);
    page.directories[page.count++] = pageLookaheadDirectory;
    page.first = first;
    page.hasMore = false;
    page.loading = true;
    return true;
  }

  listingFolder = folder;
  if (listingFolder != folder) return false;
  page = CydMusicPage{};
  page.first = first;
  page.loading = true;
  listingIndex = 0;
  resetPageDirectory = true;
  return true;
}

void updateCydMusicPage() {
  const bool playing = state.load() == CydMusicState::Playing;
  if (!page.loading && (!pageDirectory || playing)) return;
  if (playing && bufferedFrames() < ringFrames / 2) return;

  CydSpiLock card(CydSpiDevice::Sd, 0);
  if (!card) return;
  if (resetPageDirectory || !page.loading) {
    pageDirectory.close();
    pageLookahead = "";
    resetPageDirectory = false;
    if (!page.loading) return;
  }
  if (!pageDirectory) {
    if (mountCydSdCard(card)) pageDirectory = SD.open(listingFolder, FILE_READ);
    if (!pageDirectory || !pageDirectory.isDirectory()) {
      pageDirectory.close();
      page.loading = false;
      return;
    }
    page.available = true;
  }

  const int batchSize = playing ? 1 : 6;
  for (int entry = 0; entry < batchSize; ++entry) {
    bool directory = false;
    String path = pageDirectory.getNextFileName(&directory);
    if (path.isEmpty()) break;
    const char *name = path.c_str() + path.lastIndexOf('/') + 1;
    const bool browsable = directory ? strcmp(name, ".") && strcmp(name, "..") : isMusicPath(path) || isRadioPath(path);
    if (browsable && listingIndex++ >= page.first) {
      if (page.count == cydMusicPageSize) {
        page.hasMore = true;
        if (playing) {
          pageLookahead = std::move(path);
          pageLookaheadDirectory = directory;
          page.loading = false;
          return;
        }
        break;
      }
      page.directories[page.count] = directory;
      page.paths[page.count++] = std::move(path);
    }
    if (entry + 1 == batchSize) return;
  }
  pageDirectory.close();
  pageLookahead = "";
  page.loading = false;
}

const CydMusicPage &cydMusicPage() {
  return page;
}

size_t copyCydMusicCurrentTrack(char *destination, size_t capacity) {
  portENTER_CRITICAL(&trackLock);
  const size_t length = strlcpy(destination, currentTrack, capacity);
  portEXIT_CRITICAL(&trackLock);
  return length;
}

String cydMusicCurrentTrack() {
  char name[sizeof(currentTrack)];
  copyCydMusicCurrentTrack(name, sizeof(name));
  return String(name);
}

void playCydMusic(const String &path) {
  const CydMusicState current = state.load();
  if (page.loading || path.isEmpty() || current == CydMusicState::StartingAudio || current == CydMusicState::Opening || current == CydMusicState::Playing ||
      current == CydMusicState::Stopping) return;
  requestedPath = path;
  if (requestedPath.isEmpty()) {
    state = CydMusicState::OutOfMemory;
    return;
  }
  paused = false;
  command = MusicCommand::Play;
  requestedMs = millis();
  state = CydMusicState::StartingAudio;
}

void updateCydMusicStart(bool receivingAudioRequests) {
  if (state.load() != CydMusicState::StartingAudio) return;
  if (!receivingAudioRequests) {
    if (millis() - requestedMs >= playbackTimeoutMs) {
      Serial.println("SD audio: Bluetooth did not request audio frames");
      state = CydMusicState::AudioUnavailable;
    }
    return;
  }
  state = CydMusicState::Opening;
#if DESKBUDDY_SD_MP3
  Serial.printf("SD audio: dashboard stack has %u bytes unused\n",
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
#endif
  // WAV refills share the dashboard core and should run as soon as they are ready.
  const UBaseType_t playbackPriority = uxTaskPriorityGet(nullptr) + (DESKBUDDY_SD_MP3 ? 0 : 1);
  constexpr unsigned stackBytes = 4096;
  constexpr BaseType_t playbackCore = DESKBUDDY_SD_MP3 ? 0 : 1;
  if (xTaskCreatePinnedToCore(musicTask, "sd-music", stackBytes, nullptr, playbackPriority, nullptr, playbackCore) != pdPASS) {
    Serial.println("SD audio: could not allocate the playback task");
    state = CydMusicState::OutOfMemory;
  }
}

void stopCydMusic() {
  const CydMusicState current = state.load();
  if (current == CydMusicState::StartingAudio) {
    requestedPath = "";
    state = CydMusicState::Idle;
  } else if (current == CydMusicState::Opening || current == CydMusicState::Playing) {
    command = MusicCommand::Stop;
  }
}

void pauseCydMusic(bool pause) {
  if (state.load() == CydMusicState::Playing && !trackInterrupted()) paused = pause;
}

void skipCydMusic() {
  if (state.load() != CydMusicState::Playing) return;
  MusicCommand playing = MusicCommand::Play;
  command.compare_exchange_strong(playing, MusicCommand::Skip);
}

CydMusicState cydMusicState() {
  const auto current = state.load();
  if (current == CydMusicState::Playing || current == CydMusicState::Opening) {
    const auto pending = command.load();
    if (pending == MusicCommand::Stop) return CydMusicState::Stopping;
    if (pending == MusicCommand::Skip) return CydMusicState::Opening;
    if (current == CydMusicState::Playing && paused.load()) return CydMusicState::Paused;
  }
  return current;
}

const char *cydMusicStatusText(CydMusicState current) {
  switch (current) {
    case CydMusicState::Idle: return "Ready to play";
    case CydMusicState::StartingAudio: return "Starting Bluetooth audio...";
    case CydMusicState::Opening: return "Opening track...";
    case CydMusicState::Playing: return "Playing";
    case CydMusicState::Paused: return "Paused";
    case CydMusicState::Stopping: return "Stopping...";
    case CydMusicState::NoCard: return "SD card unavailable";
    case CydMusicState::NoTrack: return "Track unavailable";
    case CydMusicState::InvalidTrack: return "Use 44.1 kHz stereo 16-bit PCM";
    case CydMusicState::InvalidMp3: return "Unsupported or damaged MP3";
    case CydMusicState::OutOfMemory: return "Not enough memory to play";
    case CydMusicState::AudioUnavailable: return "Speaker did not start audio";
    case CydMusicState::PlaybackError: return "Playback interrupted";
    case CydMusicState::InvalidStation: return "Use a direct http:// MP3 URL";
    case CydMusicState::RadioOffline: return "Enable Wi-Fi for radio";
    case CydMusicState::RadioUnavailable: return "Radio unavailable or unsupported";
    case CydMusicState::RadioEnded: return "Radio stream ended";
  }
  return "";
}

size_t readCydMusicPcm(void *destination, size_t length) {
  if (cydMusicState() != CydMusicState::Playing) return 0;
  uint8_t *pcm = static_cast<uint8_t *>(destination);
  portENTER_CRITICAL(&bufferLock);
  const size_t requested = length / frameBytes;
  const size_t count = std::min(ringUsed, requested);
  ++pcmRequests;
  if (count < requested && !pcmEnding) ++pcmShortRequests;
  for (size_t i = 0; i < count; ++i) {
    const uint32_t frame = ringSample(ringHead);
    memcpy(pcm + i * frameBytes, &frame, frameBytes);
    if (++ringHead == ringFrames) ringHead = 0;
  }
  ringUsed -= count;
  portEXIT_CRITICAL(&bufferLock);
  return count * frameBytes;
}
#endif
