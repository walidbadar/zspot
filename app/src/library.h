/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/*
 * "Your Library" and the search: lists the user's Liked Songs and playlists
 * through the Spotify Web API, the tracks of the one that is picked, or the
 * songs, artists, albums and playlists that match a search, and starts
 * playback on this device. The listings are shown with
 * ui_list_reset() / ui_list_add(); the functions below are the matching
 * struct ui_ops hooks and only queue work for the thread of the Web API.
 */

#ifndef ZSPOT_SAMPLE_LIBRARY_H_
#define ZSPOT_SAMPLE_LIBRARY_H_

#include <stdbool.h>
#include <stdint.h>

/** Sets the library up. Call after ui_init() succeeded and webapi_init(). */
int library_init(void);

/** Loads and shows the top level: Liked Songs and the playlists. */
void library_open(void);

/** Returns from a track listing to the top level without reloading it. */
void library_back(void);

/**
 * Row @p index of the current listing was picked: opens that collection, or
 * plays that track of the open collection.
 */
void library_select(int index);

/** Searches for songs, artists, albums and playlists and lists the hits (UI_LIST_SEARCH). */
void library_search(const char *query);

/**
 * Plays the hit @p index of the last search: a song followed by the songs
 * after it, or the artist, album or playlist as a whole.
 */
void library_search_select(int index);

#endif /* ZSPOT_SAMPLE_LIBRARY_H_ */
