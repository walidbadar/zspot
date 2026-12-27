/*
 * Copyright (c) 2020-2024 Filip Krzywda (feelfreelinux) and cspot contributors
 * Copyright (c) 2026 Muhammad Waleed Badar (Zephyr port)
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once

#include <atomic>       // for atomic
#include <cstdint>      // for uint8_t, int64_t
#include <ctime>        // for size_t, time
#include <functional>   // for function
#include <memory>       // for shared_ptr, unique_ptr
#include <mutex>        // for mutex
#include <string_view>  // for string_view
#include <vector>       // for vector

#include "port/thread.h"
#include "core/CDNAudioFile.h"
#include "core/TrackQueue.h"

#include "port/sync.h"

#include "ivorbisfile.h"  // for OggVorbis_File, ov_callbacks

namespace cspot {
class TrackProvider;
class TrackQueue;
struct Context;
struct TrackReference;

class TrackPlayer : zspot::Task {
 public:
  // Callback types
  typedef std::function<void(std::shared_ptr<QueuedTrack>, bool)>
      TrackLoadedCallback;
  typedef std::function<size_t(uint8_t*, size_t, std::string_view)>
      DataCallback;
  typedef std::function<void()> EOFCallback;

  TrackPlayer(std::shared_ptr<cspot::Context> ctx,
              std::shared_ptr<cspot::TrackQueue> trackQueue,
              EOFCallback eofCallback, TrackLoadedCallback loadedCallback);
  ~TrackPlayer();

  void loadTrackFromRef(TrackReference& ref, size_t playbackMs,
                        bool startAutomatically);
  void setDataCallback(DataCallback callback);

  // CDNTrackStream::TrackInfo getCurrentTrackInfo();
  void seekMs(size_t ms);
  void resetState(bool paused = false);
  // The queue went to another track. The one that plays goes on until that
  // one has loaded, so that a skip leaves no silence while it does.
  void switchTrack();

  // Vorbis codec callbacks
  size_t _vorbisRead(void* ptr, size_t size, size_t nmemb);
  size_t _vorbisClose();
  int _vorbisSeek(int64_t offset, int whence);
  long _vorbisTell();

  void stop();
  void start();

 private:
  std::shared_ptr<cspot::Context> ctx;
  std::shared_ptr<cspot::TrackQueue> trackQueue;
  std::shared_ptr<cspot::CDNAudioFile> currentTrackStream;

  std::unique_ptr<zspot::Semaphore> playbackSemaphore;

  TrackLoadedCallback trackLoaded;
  DataCallback dataCallback = nullptr;
  EOFCallback eofCallback;

  // Playback control
  std::atomic<bool> currentSongPlaying;
  zspot::Mutex playbackMutex;
  zspot::Mutex dataOutMutex;

  // Vorbis related
  OggVorbis_File vorbisFile;
  ov_callbacks vorbisCallbacks;
  int currentSection;

  std::vector<uint8_t> pcmBuffer = std::vector<uint8_t>(1024);

  bool autoStart = false;

  std::atomic<bool> isRunning = false;
  std::atomic<bool> pendingReset = false;
  // A skip waits for the track it goes to; see switchTrack()
  std::atomic<bool> pendingSwitch = false;
  std::atomic<bool> inFuture = false;
  // The last track of the queue was decoded to its end: nothing is read any more
  std::atomic<bool> endOfQueueReached = false;
  std::atomic<size_t> pendingSeekPositionMs = 0;
  std::atomic<bool> startPaused = false;

  zspot::Mutex runningMutex;

  void runTask() override;

  // Whether the track a skip goes to is there to be played
  bool switchReady();

  // Takes @p track, at @p offset in the queue and after @p previous, out of
  // the queue because it cannot be played. Returns the track the player
  // goes on from.
  std::shared_ptr<QueuedTrack> giveUp(std::shared_ptr<QueuedTrack> track,
                                      std::shared_ptr<QueuedTrack> previous,
                                      int offset);
};
}  // namespace cspot
