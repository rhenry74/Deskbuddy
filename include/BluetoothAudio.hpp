#pragma once

void startBluetoothAudio(const char *speakerName);
void updateBluetoothAudio();
bool bluetoothAudioReady();
bool canReconnectBluetoothAudio();
bool reconnectBluetoothAudio();
bool playBluetoothChime();
const char *bluetoothAudioStatus();
unsigned bluetoothMusicVolume();
void setBluetoothMusicVolume(unsigned percent);
