/*
 * Copyright (c) 2020-2024 Filip Krzywda (feelfreelinux) and cspot contributors
 * Copyright (c) 2026 Muhammad Waleed Badar (Zephyr port)
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once

#include <stddef.h>  // for size_t
#include <atomic>
#include <deque>
#include <functional>
#include <mutex>

#include "port/thread.h"
#include "core/PlaybackState.h"
#include "core/TrackReference.h"

#include "protobuf/metadata.pb.h"  // for Track, _Track, AudioFile, Episode

#include "port/sync.h"
namespace cspot {
struct Context;
class AccessKeyFetcher;
class CDNAudioFile;

// Used in got track info event
struct TrackInfo {
  std::string name, album, artist, imageUrl, trackId;
  // "spotify:track:..." or "spotify:episode:..."
  std::string uri;
  uint32_t duration, number, discNumber;

  void loadPbTrack(Track* pbTrack, const std::vector<uint8_t>& gid);
  void loadPbEpisode(Episode* pbEpisode, const std::vector<uint8_t>& gid);
};

/**
 * The audio keys of a queue. Spotify hands out only so many in a short time
 * and refuses the rest, so the ones it gave are kept for the tracks that are
 * played again, and after a refusal no track asks for a while.
 *
 * All but heldUntil is guarded by the mutex of the track list.
 */
struct AudioKeys {
  // No key is asked for before this uptime, in ms
  std::atomic<uint32_t> heldUntil = 0;
  // Refusals in a row
  int refusals = 0;
  // Uptime of the last refusal, in ms, and whether there was one
  uint32_t refusedAt = 0;
  bool refused = false;
  // File ID and key, the newest first
  std::deque<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>> known;
};

class QueuedTrack {
 public:
  QueuedTrack(TrackReference& ref, std::shared_ptr<cspot::Context> ctx,
              uint32_t requestedPosition = 0);
  ~QueuedTrack();

  enum class State {
    QUEUED,
    PENDING_META,
    KEY_REQUIRED,
    PENDING_KEY,
    CDN_REQUIRED,
    READY,
    FAILED
  };

  std::shared_ptr<zspot::Semaphore> loadedSemaphore;

  State state = State::QUEUED;  // Current state of the track
  TrackReference ref;           // Holds GID, URI and Context
  TrackInfo trackInfo;  // Full track information fetched from spotify, name etc

  uint32_t requestedPosition;
  std::string identifier;
  bool loading = false;
  // The player waits for this track: it is the next to be heard
  bool wanted = false;
  // Times Spotify refused the audio key of this track
  int keyRefusals = 0;

  // Position in the play queue this entry plays
  int index = -1;
  // Tells two plays of the same track apart, e.g. with repeat one
  const uint32_t playNumber;

  // Will return nullptr if the track is not ready
  std::shared_ptr<cspot::CDNAudioFile> getAudioFile();

  // --- Steps ---
  void stepLoadMetadata(
      Track* pbTrack, Episode* pbEpisode, zspot::Mutex& trackListMutex,
      std::shared_ptr<zspot::Semaphore> updateSemaphore);

  void stepParseMetadata(Track* pbTrack, Episode* pbEpisode);

  // Takes the key from @p keys when it is known; returns false when it has
  // to be asked for
  bool stepUseKnownKey(zspot::Mutex& trackListMutex, AudioKeys& keys);

  // Asks for the key. A refused one is asked for again, a few times.
  void stepLoadAudioFile(
      zspot::Mutex& trackListMutex,
      std::shared_ptr<zspot::Semaphore> updateSemaphore, AudioKeys& keys);

  void stepLoadCDNUrl(const std::string& accessKey);

  void expire();

 private:
  std::shared_ptr<cspot::Context> ctx;

  uint64_t pendingMercuryRequest = 0;
  uint32_t pendingAudioKeyRequest = 0;

  std::vector<uint8_t> trackId, fileId, audioKey;
  std::string cdnUrl;
};

class TrackQueue : public zspot::Task {
 public:
  TrackQueue(std::shared_ptr<cspot::Context> ctx,
             std::shared_ptr<cspot::PlaybackState> playbackState);
  ~TrackQueue();

  enum class SkipDirection { NEXT, PREV };
  enum class RepeatMode { OFF, CONTEXT, TRACK };

  std::shared_ptr<zspot::Semaphore> playableSemaphore;
  std::atomic<bool> notifyPending = false;

  void runTask() override;
  void stopTask();

  bool hasTracks();
  bool isFinished();
  bool skipTrack(SkipDirection dir, bool expectNotify = true);
  // Takes a track that cannot be played out of the queue; what follows it
  // takes its place. Returns false when nothing does.
  bool dropTrack(std::shared_ptr<QueuedTrack> track);
  bool updateTracks(uint32_t requestedPosition = 0, bool initial = false);
  TrackInfo getTrackInfo(std::string_view identifier);

  // Play queue as handed over by the controlling app
  typedef std::function<void(const TrackInfo*)> TrackInfoCallback;

  size_t getTrackCount();
  int getCurrentIndex();
  // Fetches the metadata of a queue entry; the callback receives nullptr when
  // that failed. Returns false for an index outside of the queue.
  bool requestTrackInfo(int index, TrackInfoCallback callback);
  // Makes a queue entry the current track
  bool jumpTo(int index);

  // Changes what follows the current track; the tracks the player already
  // decodes stay as they are
  void setRepeat(RepeatMode mode);
  RepeatMode getRepeat();

  /**
   * Puts the tracks after the current one into a random order; the current
   * one becomes the first of the queue. It is the device that shuffles: the
   * controlling app only asks for it and shows the order it is told.
   */
  void shuffle();
  std::shared_ptr<QueuedTrack> consumeTrack(
      std::shared_ptr<QueuedTrack> prevSong, int& offset);

 private:
  static const int MAX_TRACKS_PRELOAD = 3;

  std::shared_ptr<cspot::AccessKeyFetcher> accessKeyFetcher;
  std::shared_ptr<PlaybackState> playbackState;
  std::shared_ptr<cspot::Context> ctx;
  std::shared_ptr<zspot::Semaphore> processSemaphore;

  std::deque<std::shared_ptr<QueuedTrack>> preloadedTracks;
  std::vector<TrackReference> currentTracks;
  zspot::Mutex tracksMutex, runningMutex;

  // PB data
  Track pbTrack;
  Episode pbEpisode;

  std::string accessKey;

  int16_t currentTracksIndex = -1;
  RepeatMode repeatMode = RepeatMode::OFF;

  bool isRunning = false;

  AudioKeys audioKeys;

  // Whether @p track may ask for its audio key now
  bool keyAllowed(const std::shared_ptr<QueuedTrack>& track);
  void processTrack(std::shared_ptr<QueuedTrack> track);

  // Queue positions before and after @p index in the repeat mode, -1 at the
  // ends of the queue. Called with tracksMutex held, as the ones below.
  int followingIndex(int index);
  int precedingIndex(int index);
  bool queueTrackAt(int index, bool front, uint32_t positionMs = 0);
  // Puts the current track at the head again, from @p positionMs
  bool requeueCurrent(uint32_t positionMs = 0);
  // Preloads the track that follows the last preloaded one
  bool queueFollowing();
  // Drops preloaded tracks that no longer follow in the repeat mode and
  // preloads what follows instead. @p keepPlaying keeps the ones the player
  // decodes, for when it is not about to restart.
  void refreshPreloaded(bool keepPlaying);
};
}  // namespace cspot
