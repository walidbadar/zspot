/*
 * Copyright (c) 2020-2024 Filip Krzywda (feelfreelinux) and cspot contributors
 * Copyright (c) 2026 Muhammad Waleed Badar (Zephyr port)
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include <exception>  // for exception
#include "core/TrackPlayer.h"

#include <mutex>        // for mutex, scoped_lock
#include <string>       // for string
#include <type_traits>  // for remove_extent_t
#include <vector>       // for vector, vector<>::value_type

#include "port/sync.h"
#include "port/log.h"
#include "core/Context.h"
#include "core/MercurySession.h"
#include "core/Packet.h"            // for cspot
#include "core/TrackQueue.h"        // for CDNTrackStream, CDNTrackStream::TrackInfo
#include "port/sync.h"

ZSPOT_LOG_MODULE_DECLARE();

#define VORBIS_SEEK(file, position) (ov_time_seek(file, position))
#define VORBIS_READ(file, buffer, bufferSize, section) \
  (ov_read(file, buffer, bufferSize, section))

namespace cspot {
struct Context;
struct TrackReference;
}  // namespace cspot

using namespace cspot;

// A request to the audio CDN that fails is repeated before the track is given up
static const int STREAM_ATTEMPTS = 3;
static const int STREAM_RETRY_DELAY_MS = 1000;
static const int TRACK_LOAD_TIMEOUT_MS = 5000;

static size_t vorbisReadCb(void* ptr, size_t size, size_t nmemb,
                           TrackPlayer* self) {
  return self->_vorbisRead(ptr, size, nmemb);
}

static int vorbisCloseCb(TrackPlayer* self) {
  return self->_vorbisClose();
}

static int vorbisSeekCb(TrackPlayer* self, int64_t offset, int whence) {

  return self->_vorbisSeek(offset, whence);
}

static long vorbisTellCb(TrackPlayer* self) {
  return self->_vorbisTell();
}

TrackPlayer::TrackPlayer(std::shared_ptr<cspot::Context> ctx,
                         std::shared_ptr<cspot::TrackQueue> trackQueue,
                         EOFCallback eof, TrackLoadedCallback trackLoaded)
    : zspot::Task("zspot_player", CONFIG_ZSPOT_PLAYER_STACK_SIZE, 5) {
  this->ctx = ctx;
  this->eofCallback = eof;
  this->trackLoaded = trackLoaded;
  this->trackQueue = trackQueue;
  this->playbackSemaphore = std::make_unique<zspot::Semaphore>(5);

  // Initialize vorbis callbacks
  vorbisFile = {};
  vorbisCallbacks = {
      (decltype(ov_callbacks::read_func))&vorbisReadCb,
      (decltype(ov_callbacks::seek_func))&vorbisSeekCb,
      (decltype(ov_callbacks::close_func))&vorbisCloseCb,
      (decltype(ov_callbacks::tell_func))&vorbisTellCb,
  };
}

TrackPlayer::~TrackPlayer() {
  isRunning = false;
  resetState();
  std::scoped_lock lock(runningMutex);
}

void TrackPlayer::start() {
  if (!isRunning) {
    isRunning = true;
    startTask();
  }
}

void TrackPlayer::stop() {
  isRunning = false;
  resetState();
  std::scoped_lock lock(runningMutex);
}

void TrackPlayer::switchTrack() {
  if (currentSongPlaying) {
    pendingSwitch = true;
  } else {
    // Nothing plays that could go on
    resetState();
  }
}

bool TrackPlayer::switchReady() {
  int offset = 0;
  auto next = trackQueue->consumeTrack(nullptr, offset);

  if (next == nullptr) {
    return true;
  }

  if (next->state == QueuedTrack::State::FAILED) {
    // It cannot be played: on to the one after it, when there is one
    return !trackQueue->dropTrack(next);
  }

  return next->state == QueuedTrack::State::READY;
}

void TrackPlayer::resetState(bool paused) {
  // Mark for reset
  this->pendingSwitch = false;
  this->pendingReset = true;
  this->currentSongPlaying = false;
  this->startPaused = paused;

  std::scoped_lock lock(dataOutMutex);

  CSPOT_LOG(info, "Resetting state");
}

void TrackPlayer::seekMs(size_t ms) {
  if (inFuture || endOfQueueReached) {
    // We're in the middle of the next track, or through with the last one
    // while its end still plays: the track has to be loaded again to seek in
    resetState();
  }

  CSPOT_LOG(info, "Seeking...");
  // 0 means "no seek pending", so the very start is requested as 1 ms
  this->pendingSeekPositionMs = ms > 0 ? ms : 1;
}

std::shared_ptr<QueuedTrack> TrackPlayer::giveUp(
    std::shared_ptr<QueuedTrack> track, std::shared_ptr<QueuedTrack> previous,
    int offset) {
  if (!trackQueue->dropTrack(track)) {
    // Nothing follows it
    this->eofCallback();
    return track;
  }

  // The queue has another track in its place: at its head when it was the
  // current one, after the one before it otherwise
  return offset == 0 ? nullptr : previous;
}

void TrackPlayer::runTask() {
  std::scoped_lock lock(runningMutex);

  std::shared_ptr<QueuedTrack> track, previousTrack, newTrack = nullptr;

  int trackOffset = 0;
  bool eof = false;

  endOfQueueReached = false;

  while (isRunning) {
    // Ensure we even have any tracks to play
    if (!this->trackQueue->hasTracks() ||
        (!pendingReset && endOfQueueReached && trackQueue->isFinished())) {
      this->trackQueue->playableSemaphore->twait(300);
      continue;
    }

    // Last track was interrupted, reset to default
    if (pendingReset) {
      track = nullptr;
      pendingReset = false;
      inFuture = false;
    }

    endOfQueueReached = false;

    // Wait 800ms. If next reset is requested in meantime, restart the queue.
    // Gets rid of excess actions during rapid queueing
    k_msleep(50);

    if (pendingReset) {
      continue;
    }

    newTrack = trackQueue->consumeTrack(track, trackOffset);

    if (newTrack == nullptr) {
      if (trackOffset == -1) {
        // Reset required
        track = nullptr;
      }

      k_msleep(100);
      continue;
    }

    previousTrack = track;
    track = newTrack;

    inFuture = trackOffset > 0;
    if (trackOffset == 0) {
      // The player got to the track a skip went to by itself
      pendingSwitch = false;
    }

    if (track->state != QueuedTrack::State::READY) {
      // The time without a connection does not count: the track loads on
      // once the connection is back. Neither does the time it waits for its
      // turn to ask for the audio key.
      int waitedMs = 0;

      track->wanted = true;
      while (track->state != QueuedTrack::State::READY &&
             track->state != QueuedTrack::State::FAILED && !pendingReset &&
             isRunning && waitedMs < TRACK_LOAD_TIMEOUT_MS) {
        track->loadedSemaphore->twait(250);
        if (!ctx->session->isConnected()) {
          waitedMs = 0;
        } else if (track->state != QueuedTrack::State::KEY_REQUIRED) {
          waitedMs += 250;
        }
      }

      if (pendingReset) {
        continue;
      }

      if (track->state != QueuedTrack::State::READY) {
        CSPOT_LOG(error, "Track failed to load, skipping it");
        track = giveUp(track, previousTrack, trackOffset);
        continue;
      }
    }

    CSPOT_LOG(info, "Got track ID=%s", track->identifier.c_str());

    // The PCM is tagged per play, so that the start of a repeated track
    // counts as a new track
    const std::string pcmId =
        track->identifier + "#" + std::to_string(track->playNumber);

    currentSongPlaying = true;

    {
      std::scoped_lock lock(playbackMutex);

      currentTrackStream = track->getAudioFile();

      // Open the stream; the CDN may be unreachable for a moment
      bool opened = false;
      for (int attempt = 0;
           attempt < STREAM_ATTEMPTS && !opened && !pendingReset &&
           currentSongPlaying;
           attempt++) {
        try {
          currentTrackStream->openStream();
          opened = true;
        } catch (const std::exception& e) {
          CSPOT_LOG(error, "Cannot open the audio stream: %s", e.what());
          k_msleep(STREAM_RETRY_DELAY_MS);
        }
      }

      if (pendingReset || !currentSongPlaying) {
        continue;
      }

      if (!opened) {
        CSPOT_LOG(error, "Giving up on this track, skipping it");
        currentTrackStream = nullptr;
        track = giveUp(track, previousTrack, trackOffset);
        continue;
      }

      if (trackOffset == 0 && pendingSeekPositionMs == 0) {
        this->trackLoaded(track, startPaused);
        startPaused = false;
      }

      [[maybe_unused]] int32_t r =
          ov_open_callbacks(this, &vorbisFile, NULL, 0, vorbisCallbacks);

      if (pendingSeekPositionMs > 0) {
        track->requestedPosition = pendingSeekPositionMs;
      }

      if (track->requestedPosition > 0) {
        VORBIS_SEEK(&vorbisFile, track->requestedPosition);
      }

      eof = false;
      track->loading = true;

      CSPOT_LOG(info, "Playing");

      while (!eof && currentSongPlaying) {
        if (pendingSwitch && switchReady()) {
          resetState();
          break;
        }

        // Execute seek if needed
        if (pendingSeekPositionMs > 0) {
          uint32_t seekPosition = pendingSeekPositionMs;

          // Reset the pending seek position
          pendingSeekPositionMs = 0;

          // Seek to the new position
          VORBIS_SEEK(&vorbisFile, seekPosition);
        }

        long ret = VORBIS_READ(&vorbisFile, (char*)&pcmBuffer[0],
                               pcmBuffer.size(), &currentSection);

        if (ret == 0) {
          CSPOT_LOG(info, "EOF");
          // and done :)
          eof = true;
        } else if (ret < 0) {
          CSPOT_LOG(error, "An error has occured in the stream %ld", ret);
          currentSongPlaying = false;
        } else {
          if (this->dataCallback != nullptr) {
            auto toWrite = ret;

            while (!eof && currentSongPlaying && !pendingReset && toWrite > 0) {
              int written = 0;
              {
                std::scoped_lock dataOutLock(dataOutMutex);
                // If reset happened during playback, return
                if (!currentSongPlaying || pendingReset)
                  break;

                written = dataCallback(pcmBuffer.data() + (ret - toWrite),
                                       toWrite, pcmId);
              }
              if (written == 0) {
                k_msleep(50);
              }
              toWrite -= written;
            }
          }
        }
      }
      ov_clear(&vorbisFile);

      CSPOT_LOG(info, "Playing done");

      // always move back to LOADING (ensure proper seeking after last track has been loaded)
      currentTrackStream = nullptr;
      track->loading = false;
    }

    if (eof) {
      if (trackQueue->isFinished()) {
        endOfQueueReached = true;
      }

      this->eofCallback();
    }
  }
}

size_t TrackPlayer::_vorbisRead(void* ptr, size_t size, size_t nmemb) {
  if (this->currentTrackStream == nullptr) {
    return 0;
  }

  // Called by the C decoder, which an exception must not unwind through.
  // After the last attempt the track ends here, as if the file did.
  for (int attempt = 0; attempt < STREAM_ATTEMPTS; attempt++) {
    try {
      return this->currentTrackStream->readBytes((uint8_t*)ptr, nmemb * size);
    } catch (const std::exception& e) {
      CSPOT_LOG(error, "Audio stream read failed: %s", e.what());
      if (pendingReset || !currentSongPlaying) {
        break;
      }
      k_msleep(STREAM_RETRY_DELAY_MS);
    }
  }
  return 0;
}

size_t TrackPlayer::_vorbisClose() {
  return 0;
}

int TrackPlayer::_vorbisSeek(int64_t offset, int whence) {
  if (this->currentTrackStream == nullptr) {
    return 0;
  }
  switch (whence) {
    case 0:
      this->currentTrackStream->seek(offset);  // Spotify header offset
      break;
    case 1:
      this->currentTrackStream->seek(this->currentTrackStream->getPosition() +
                                     offset);
      break;
    case 2:
      this->currentTrackStream->seek(this->currentTrackStream->getSize() +
                                     offset);
      break;
  }

  return 0;
}

long TrackPlayer::_vorbisTell() {
  if (this->currentTrackStream == nullptr) {
    return 0;
  }
  return this->currentTrackStream->getPosition();
}

void TrackPlayer::setDataCallback(DataCallback callback) {
  this->dataCallback = callback;
}
