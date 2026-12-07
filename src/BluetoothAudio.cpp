#include "DeskBuddyFeatures.hpp"

#if DESKBUDDY_BLUETOOTH
#include <Arduino.h>
#include <BluetoothA2DPSource.h>
#include <Preferences.h>
#include <atomic>
#include <math.h>

#include "BluetoothAudio.hpp"
#if DESKBUDDY_SD_WAV
#include "CydMusic.hpp"
#endif

namespace {
constexpr uint32_t sampleRate = 44100;
constexpr uint32_t noteFrames = sampleRate / 5;
constexpr uint32_t gapFrames = sampleRate / 12;
constexpr uint32_t chimeFrames = 2 * noteFrames + gapFrames;
constexpr uint32_t fadeFrames = sampleRate / 100;
constexpr uint32_t streamDrainMs = 300;
constexpr uint32_t mediaRetryMs = 1000;
constexpr uint32_t pcmRequestWindowMs = 250;
constexpr uint32_t chimeTimeoutMs = 8000;
constexpr uint32_t discoveryTimeoutMs = 25000;
constexpr uint32_t connectionTimeoutMs = 65000;

String targetName;
struct SpeakerRecord {
  char name[ESP_BT_GAP_MAX_BDNAME_LEN + 1] = {};
  esp_bd_addr_t address = {};
};
portMUX_TYPE speakerLock = portMUX_INITIALIZER_UNLOCKED;
esp_bd_addr_t connectedAddress = {};
bool saveAddressPending = false;
SpeakerRecord savedSpeaker;
std::atomic<bool> connected{false};
std::atomic<bool> clearRemoteSuspend{false};

bool isTargetSpeaker(const char *name, size_t length) {
  while (length && (name[length - 1] == '\0' || name[length - 1] == ' ')) --length;
  return length == targetName.length() && strncasecmp(name, targetName.c_str(), length) == 0;
}

class DeskBuddyAudioSource : public BluetoothA2DPSource {
 public:
  bool retrySpeaker(esp_bd_addr_t *address);

 protected:
  void filter_inquiry_scan_result(esp_bt_gap_cb_param_t *param) override {
    if (s_a2d_state != APP_AV_STATE_DISCOVERING || is_end) return;
    for (int i = 0; i < param->disc_res.num_prop; ++i) {
      const auto &property = param->disc_res.prop[i];
      if (property.len <= 0 || !property.val) continue;
      if (property.type == ESP_BT_GAP_DEV_PROP_BDNAME &&
          isTargetSpeaker(static_cast<const char *>(property.val), property.len)) {
        selectDiscoveredSpeaker(param->disc_res.bda);
        return;
      }
      if (property.type == ESP_BT_GAP_DEV_PROP_EIR) {
        uint8_t name[ESP_BT_GAP_MAX_BDNAME_LEN + 1] = {};
        uint8_t length = 0;
        if (get_name_from_eir(static_cast<uint8_t *>(property.val), name, &length) &&
            isTargetSpeaker(reinterpret_cast<const char *>(name), length)) {
          selectDiscoveredSpeaker(param->disc_res.bda);
          return;
        }
      }
    }
  }

  void app_gap_callback(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param) override {
    // Recover a bond from earlier firmware after verifying the speaker name.
    if (event == ESP_BT_GAP_DISC_STATE_CHANGED_EVT &&
        param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED &&
        s_a2d_state == APP_AV_STATE_DISCOVERING && !is_end && !checkedBond) {
      checkedBond = true;
      int count = esp_bt_gap_get_bond_device_num();
      if (count == 1 && esp_bt_gap_get_bond_device_list(&count, &bondCandidate) == ESP_OK &&
          count == 1 && esp_bt_gap_read_remote_name(bondCandidate) == ESP_OK) {
        discovery_active = false;
        return;
      }
    }
    if (event == ESP_BT_GAP_READ_REMOTE_NAME_EVT &&
        s_a2d_state == APP_AV_STATE_DISCOVERING && !is_end &&
        memcmp(param->read_rmt_name.bda, bondCandidate, sizeof(bondCandidate)) == 0) {
      const auto &remote = param->read_rmt_name;
      const auto *name = reinterpret_cast<const char *>(remote.rmt_name);
      if (remote.stat == ESP_BT_STATUS_SUCCESS &&
          isTargetSpeaker(name, strnlen(name, sizeof(remote.rmt_name)))) {
        Serial.println("Bluetooth audio: retrying a matching bonded speaker");
        memcpy(peer_bd_addr, remote.bda, sizeof(peer_bd_addr));
        set_auto_reconnect(peer_bd_addr, 1);
        is_autoreconnect_allowed = true;
        s_a2d_state = APP_AV_STATE_CONNECTING;
        connect_to(peer_bd_addr);
      } else {
        esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);
      }
      return;
    }
    if (event == ESP_BT_GAP_AUTH_CMPL_EVT) {
      Serial.printf("Bluetooth audio: authentication status %d\n", param->auth_cmpl.stat);
    }
    BluetoothA2DPSource::app_gap_callback(event, param);
  }

  void process_user_state_callbacks(uint16_t event, void *param) override {
    if (event == ESP_A2D_CONNECTION_STATE_EVT && param) {
      const auto &connection = static_cast<esp_a2d_cb_param_t *>(param)->conn_stat;
      if (connection.state == ESP_A2D_CONNECTION_STATE_CONNECTED &&
          memcmp(connection.remote_bda, peer_bd_addr, sizeof(peer_bd_addr)) == 0) {
        set_auto_reconnect(peer_bd_addr, 1);
        is_autoreconnect_allowed = true;
        portENTER_CRITICAL(&speakerLock);
        memcpy(connectedAddress, connection.remote_bda, sizeof(connectedAddress));
        saveAddressPending = true;
        portEXIT_CRITICAL(&speakerLock);
      }
    }
    if (event == ESP_A2D_MEDIA_CTRL_ACK_EVT && param) {
      const auto &ack = static_cast<esp_a2d_cb_param_t *>(param)->media_ctrl_stat;
      if (ack.cmd == ESP_A2D_MEDIA_CTRL_START && ack.status == ESP_A2D_MEDIA_CTRL_ACK_FAILURE) {
        // The stack uses SUSPEND on a stopped stream to clear a remote suspend.
        clearRemoteSuspend = true;
        Serial.println("Bluetooth audio: start rejected, clearing remote suspend");
      }
    }
    BluetoothA2DPSource::process_user_state_callbacks(event, param);
  }

 private:
  bool checkedBond = false;
  esp_bd_addr_t bondCandidate = {};

  void selectDiscoveredSpeaker(esp_bd_addr_t address) {
    Serial.println("Bluetooth audio: found the configured speaker");
    s_a2d_state = APP_AV_STATE_DISCOVERED;
    memcpy(peer_bd_addr, address, sizeof(peer_bd_addr));
    set_last_connection(peer_bd_addr);
    esp_bt_gap_cancel_discovery();
  }
};

DeskBuddyAudioSource source;
bool DeskBuddyAudioSource::retrySpeaker(esp_bd_addr_t *address) {
  return bt_app_work_dispatch([](uint16_t, void *param) {
    if (connected.load() || source.s_a2d_state == APP_AV_STATE_CONNECTING ||
        source.s_a2d_state == APP_AV_STATE_DISCOVERED) return;

    source.is_end = false;
    source.checkedBond = false;
    if (param) {
      memcpy(source.peer_bd_addr, param, sizeof(source.peer_bd_addr));
      source.set_auto_reconnect(source.peer_bd_addr, 1);
      source.is_autoreconnect_allowed = true;
      source.s_connecting_heatbeat_count = 0;
      Serial.println("Bluetooth audio: LCD reconnect to the saved speaker");
      if (source.discovery_active) {
        // The library connects to peer_bd_addr when inquiry stops in this state.
        source.s_a2d_state = APP_AV_STATE_DISCOVERED;
        esp_bt_gap_cancel_discovery();
        return;
      }
      source.s_a2d_state = APP_AV_STATE_CONNECTING;
      if (source.connect_to(source.peer_bd_addr)) return;
      source.set_auto_reconnect(false);
    }

    source.s_a2d_state = APP_AV_STATE_DISCOVERING;
    // If cancellation is still in progress, its stop event restarts discovery.
    if (!source.discovery_active) esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);
    Serial.println("Bluetooth audio: speaker search restarted from the LCD");
  }, 0, address, address ? sizeof(*address) : 0, nullptr);
}

bool initFailed = false;
std::atomic<bool> streaming{false};
std::atomic<uint32_t> lastPcmRequestMs{0};
std::atomic<uint32_t> streamChangedMs{0};
std::atomic<uint32_t> nextChimeFrame{chimeFrames};
#if DESKBUDDY_SD_WAV
std::atomic<unsigned> musicVolume{100};
#endif
uint32_t lastAudioMs = 0;
uint32_t lastMediaCommandMs = 0;
uint32_t chimeRequestedMs = 0;
uint32_t discoveryStartedMs = 0;
std::atomic<uint32_t> inquiryStartedMs{0};
bool discoveryExpired = false;
bool wasStreaming = false;
bool wasConnected = false;
constexpr uint32_t startingMarker = 0xA2D0B007;
RTC_NOINIT_ATTR volatile uint32_t startupState;

int32_t fillAudio(Frame *frames, int32_t count) {
  if (count <= 0) return 0;
  lastPcmRequestMs.store(millis());
  const size_t bytes = static_cast<size_t>(count) * sizeof(Frame);
#if DESKBUDDY_SD_WAV
  const size_t copied = readCydMusicPcm(frames, bytes);
  const unsigned volume = musicVolume.load(std::memory_order_relaxed);
  if (volume == 0) {
    memset(frames, 0, copied);
  } else if (volume < 100) {
    const int gain = volume * 256 / 100;
    for (size_t i = 0; i < copied / sizeof(Frame); ++i) {
      frames[i].channel1 = int(frames[i].channel1) * gain / 256;
      frames[i].channel2 = int(frames[i].channel2) * gain / 256;
    }
  }
#else
  const size_t copied = 0;
#endif
  memset(reinterpret_cast<uint8_t *>(frames) + copied, 0, bytes - copied);
  uint32_t start = nextChimeFrame.load();
  const uint32_t end = std::min(chimeFrames, start + static_cast<uint32_t>(count));
  if (start == chimeFrames || !nextChimeFrame.compare_exchange_strong(start, end)) return count;

  for (uint32_t frame = start; frame < end; ++frame) {
    if (frame >= noteFrames && frame < noteFrames + gapFrames) continue;
    const bool secondNote = frame >= noteFrames + gapFrames;
    const uint32_t position = secondNote ? frame - noteFrames - gapFrames : frame;
    const uint32_t fade = std::min(fadeFrames, std::min(position, noteFrames - 1 - position));
    const float phase = 2.0f * PI * (secondNote ? 1047.0f : 784.0f) * position / sampleRate;
    const int sample = static_cast<int>(4500.0f * fade / fadeFrames * sinf(phase));
    Frame &output = frames[frame - start];
    output.channel1 = constrain(int(output.channel1) + sample, -32768, 32767);
    output.channel2 = constrain(int(output.channel2) + sample, -32768, 32767);
  }
  return count;
}
}  // namespace

void startBluetoothAudio(const char *speakerName) {
  targetName = speakerName;
  const bool interrupted = startupState == startingMarker;
  startupState = 0;
  if (targetName.isEmpty()) return;
  if (interrupted) {
    initFailed = true;
    Serial.println("Bluetooth audio: skipped after interrupted startup");
    return;
  }

  startupState = startingMarker;
  esp_bt_controller_config_t config = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
  config.mode = ESP_BT_MODE_CLASSIC_BT;
  config.bt_max_acl_conn = 1;  // DeskBuddy connects to one speaker at a time.
  if (esp_bt_controller_mem_release(ESP_BT_MODE_BLE) != ESP_OK ||
      esp_bt_controller_init(&config) != ESP_OK ||
      esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT) != ESP_OK) {
    startupState = 0;
    initFailed = true;
    Serial.println("Bluetooth audio: controller initialization failed");
    return;
  }

  source.set_local_name("DeskBuddy");
  source.set_ssp_enabled(true);
  Preferences audioPrefs;
  if (audioPrefs.begin("btAudio", true) &&
      audioPrefs.getBytes("speaker", &savedSpeaker, sizeof(savedSpeaker)) == sizeof(savedSpeaker)) {
    savedSpeaker.name[sizeof(savedSpeaker.name) - 1] = '\0';
  } else {
    savedSpeaker = SpeakerRecord{};
  }
  if (targetName == savedSpeaker.name) {
    source.set_auto_reconnect(savedSpeaker.address, 1);
    Serial.println("Bluetooth audio: reconnecting to the saved speaker");
  } else {
    source.set_auto_reconnect(false);
  }
  audioPrefs.end();
  source.set_on_connection_state_changed([](esp_a2d_connection_state_t state, void *) {
    connected = state == ESP_A2D_CONNECTION_STATE_CONNECTED;
    if (connected) {
      Serial.println("Bluetooth audio: speaker connected");
      inquiryStartedMs = 0;
    } else {
      if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) Serial.println("Bluetooth audio: speaker disconnected");
      streaming = false;
      lastPcmRequestMs = 0;
      nextChimeFrame = chimeFrames;
    }
  });
  source.set_discovery_mode_callback([](esp_bt_gap_discovery_state_t state) {
    if (state == ESP_BT_GAP_DISCOVERY_STARTED) {
      uint32_t notStarted = 0;
      inquiryStartedMs.compare_exchange_strong(notStarted, millis());
    }
  });
  source.set_on_audio_state_changed([](esp_a2d_audio_state_t state, void *) {
    streamChangedMs = millis();
    const bool started = state == ESP_A2D_AUDIO_STATE_STARTED;
    // Wait for a PCM request from this stream before starting the SD task.
    lastPcmRequestMs = 0;
    if (started) clearRemoteSuspend = false;
    streaming = started;
    Serial.printf("Bluetooth audio: media state %d\n", state);
  });
  source.start(fillAudio);
  initFailed = esp_bluedroid_get_status() != ESP_BLUEDROID_STATUS_ENABLED;
  discoveryStartedMs = millis();
  startupState = 0;
}

void updateBluetoothAudio() {
  const uint32_t now = millis();
  if (!connected.load()) {
#if DESKBUDDY_SD_WAV
    stopCydMusic();
#endif
    wasStreaming = false;
    if (wasConnected) {
      wasConnected = false;
      discoveryStartedMs = now;
      discoveryExpired = false;
    }
    const uint32_t inquiryStart = inquiryStartedMs.load();
    if (!targetName.isEmpty() && !initFailed && !discoveryExpired &&
        (now - discoveryStartedMs >= connectionTimeoutMs ||
         (inquiryStart && millis() - inquiryStart >= discoveryTimeoutMs))) {
      source.cancel_discovery();
      discoveryExpired = true;
      Serial.println("Bluetooth audio: speaker connection timed out");
    }
    return;
  }
  wasConnected = true;

  bool save;
  esp_bd_addr_t peer;
  portENTER_CRITICAL(&speakerLock);
  save = saveAddressPending;
  if (save) memcpy(peer, connectedAddress, sizeof(peer));
  saveAddressPending = false;
  portEXIT_CRITICAL(&speakerLock);
  if (save && (targetName != savedSpeaker.name || memcmp(peer, savedSpeaker.address, sizeof(peer)))) {
    SpeakerRecord record;
    targetName.toCharArray(record.name, sizeof(record.name));
    memcpy(record.address, peer, sizeof(peer));
    Preferences audioPrefs;
    if (audioPrefs.begin("btAudio", false) && audioPrefs.putBytes("speaker", &record, sizeof(record)) == sizeof(record)) {
      savedSpeaker = record;
    }
  }

  const bool active = streaming.load();
  const uint32_t lastPcm = lastPcmRequestMs.load();
  const bool receivingAudioRequests = active && lastPcm != 0 && now - lastPcm <= pcmRequestWindowMs;
#if DESKBUDDY_SD_WAV
  updateCydMusicStart(receivingAudioRequests);
#endif
  if (active && !wasStreaming) lastAudioMs = now;
  wasStreaming = active;

  bool hasChime = nextChimeFrame.load() < chimeFrames;
  if (hasChime && now - chimeRequestedMs >= chimeTimeoutMs) {
    nextChimeFrame = chimeFrames;
    hasChime = false;
  }
#if DESKBUDDY_SD_WAV
  const CydMusicState music = cydMusicState();
  const bool needsStream = hasChime || music == CydMusicState::StartingAudio ||
      music == CydMusicState::Opening || music == CydMusicState::Playing || music == CydMusicState::Paused;
#else
  const bool needsStream = hasChime;
#endif
  if (active && needsStream) lastAudioMs = now;
  if (now - lastMediaCommandMs < mediaRetryMs) return;

  if (needsStream && !active) {
    lastMediaCommandMs = now;
    esp_a2d_media_ctrl(clearRemoteSuspend.exchange(false) ? ESP_A2D_MEDIA_CTRL_SUSPEND : ESP_A2D_MEDIA_CTRL_START);
  } else if (needsStream && !receivingAudioRequests && now - streamChangedMs.load() >= mediaRetryMs) {
    lastMediaCommandMs = now;
    Serial.println("Bluetooth audio: restarting a stream with no PCM requests");
    esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_SUSPEND);
  } else if (active && !needsStream && now - lastAudioMs >= streamDrainMs) {
    lastMediaCommandMs = now;
    esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_SUSPEND);
  }
}

bool bluetoothAudioReady() {
  return connected.load();
}

bool canReconnectBluetoothAudio() {
  return !targetName.isEmpty() && !initFailed && !bluetoothAudioReady() && discoveryExpired;
}

bool reconnectBluetoothAudio() {
  if (!canReconnectBluetoothAudio()) return false;
  inquiryStartedMs = 0;
  esp_bd_addr_t *address = targetName == savedSpeaker.name ? &savedSpeaker.address : nullptr;
  if (!source.retrySpeaker(address)) return false;
  discoveryStartedMs = millis();
  discoveryExpired = false;
  return true;
}

bool playBluetoothChime() {
  if (!bluetoothAudioReady()) return false;
  chimeRequestedMs = millis();
  nextChimeFrame = 0;
  return true;
}

#if DESKBUDDY_SD_WAV
unsigned bluetoothMusicVolume() {
  return musicVolume.load(std::memory_order_relaxed);
}

void setBluetoothMusicVolume(unsigned percent) {
  musicVolume.store(std::min(percent, 100u), std::memory_order_relaxed);
}
#endif

const char *bluetoothAudioStatus() {
  if (targetName.isEmpty()) return "Disabled";
  if (initFailed) return "Bluetooth initialization failed";
  if (bluetoothAudioReady()) return "Ready";
  if (discoveryExpired) return "Speaker unavailable";
  return "Waiting for speaker";
}
#endif
