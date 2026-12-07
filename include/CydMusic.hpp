#pragma once

#include <WString.h>
#include <stddef.h>

enum class CydMusicState {
  Idle, StartingAudio, Opening, Playing, Paused, Stopping, NoCard, NoTrack, InvalidTrack, InvalidMp3, OutOfMemory,
  AudioUnavailable, PlaybackError, InvalidStation, RadioOffline, RadioUnavailable, RadioEnded
};

constexpr size_t cydMusicPageSize = 5;

struct CydMusicPage {
  String paths[cydMusicPageSize];
  bool directories[cydMusicPageSize] = {};
  size_t first = 0;
  size_t count = 0;
  bool hasMore = false;
  bool loading = false;
  bool available = false;
};

bool requestCydMusicPage(const String &folder, size_t first);
void updateCydMusicPage();
const CydMusicPage &cydMusicPage();
size_t copyCydMusicCurrentTrack(char *destination, size_t capacity);
String cydMusicCurrentTrack();
void playCydMusic(const String &path);
void pauseCydMusic(bool pause);
void skipCydMusic();
void updateCydMusicStart(bool receivingAudioRequests);
void stopCydMusic();
CydMusicState cydMusicState();
const char *cydMusicStatusText(CydMusicState state);
size_t readCydMusicPcm(void *destination, size_t length);
