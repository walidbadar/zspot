/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "library.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <lvgl.h>
#include <lvgl_zephyr.h>

#include <zspot/zspot.h>

#include "json_scan.h"
#include "ui.h"
#include "webapi.h"

LOG_MODULE_DECLARE(zspot_player, LOG_LEVEL_INF);

#define API "https://api.spotify.com/v1"

/* Liked Songs come with complete album objects, about 4 KB per track */
#define RESPONSE_MAX (160 * 1024)
#define BODY_MAX     2048
#define TOP_HEADING  "Your Library"

/* Hits asked for of each kind; Spotify caps the number per request */
#define SEARCH_LIMIT 10
/* Rows of the search results given to each kind: UI_LIST_MAX in all */
#define SONG_ROWS     10
#define ARTIST_ROWS   4
#define ALBUM_ROWS    8
#define PLAYLIST_ROWS 8
#define QUERY_MAX    68
#define BULLET       "\xE2\x80\xA2"

enum request_type {
	REQUEST_OPEN,
	REQUEST_BACK,
	REQUEST_SELECT,
	REQUEST_SEARCH,
	REQUEST_SEARCH_SELECT,
};

struct request {
	enum request_type type;
	int index;
	char query[QUERY_MAX];
};

struct collection {
	char name[64];
	char subtitle[64];
	/* Playlist id; empty for Liked Songs, which is not a playable context */
	char id[40];
};

/* What the listings on screen refer to; owned by the thread of the Web API. */
struct model {
	struct collection collections[UI_LIST_MAX];
	int collection_count;
	bool collections_loaded;

	/* Track listing of collections[current] while one is open */
	int current;
	char track_uris[UI_LIST_MAX][48];
	int track_count;
	bool tracks_shown;

	/* Hits of the last search: the songs first, then what is played as a whole */
	char search_uris[UI_LIST_MAX][48];
	int search_count;
	char context_uris[UI_LIST_MAX][48];
	int context_count;
};

static void library_handler(struct k_work *work);

K_MSGQ_DEFINE(library_requests, sizeof(struct request), 4, 4);

/* The requests are served on the thread of the Web API */
static K_WORK_DEFINE(library_work, library_handler);
static struct model *model;
static uint32_t generation;

/*
 * Runs a Web API request. The NUL terminated response is returned in a buffer
 * from the LVGL pool that the caller releases with response_free(); NULL when
 * the request failed, with a text for the user in @p error and the HTTP status
 * (or negative errno) in @p status when that is not NULL.
 */
static char *request(const char *method, const char *url, const char *body, char *error,
		     size_t error_size, int *status_out)
{
	size_t len = 0;
	char *response;
	int status;

	lvgl_lock();
	response = lv_malloc(RESPONSE_MAX);
	lvgl_unlock();
	if (response == NULL) {
		snprintf(error, error_size, "Out of memory");
		if (status_out != NULL) {
			*status_out = -ENOMEM;
		}
		return NULL;
	}

	status = webapi_request(method, url, body, (uint8_t *)response, RESPONSE_MAX - 1, &len);
	if (status_out != NULL) {
		*status_out = status;
	}
	if (status >= 200 && status < 300) {
		response[len] = '\0';
		return response;
	}

	if (status == -ENOENT) {
		snprintf(error, error_size, "Library access is not set up (see the README)");
	} else if (status == -EACCES) {
		snprintf(error, error_size, "Spotify rejected the application credentials");
	} else if (status < 0) {
		snprintf(error, error_size, "Spotify could not be reached (%d)", status);
	} else {
		response[MIN(len, 200)] = '\0';
		LOG_WRN("%s %s: HTTP %d %s", method, url, status, response);
		snprintf(error, error_size, "Spotify refused the request (HTTP %d)", status);
	}

	lvgl_lock();
	lv_free(response);
	lvgl_unlock();
	return NULL;
}

static void response_free(char *response)
{
	lvgl_lock();
	lv_free(response);
	lvgl_unlock();
}

static void show_collections(void)
{
	model->tracks_shown = false;

	ui_list_reset(UI_LIST_LIBRARY, ++generation, TOP_HEADING, true, NULL);
	for (int i = 0; i < model->collection_count; i++) {
		ui_list_add(UI_LIST_LIBRARY, generation, model->collections[i].name,
			    model->collections[i].subtitle, 0);
	}
}

static void load_collections(void)
{
	struct collection *collection = &model->collections[0];
	char error[72];
	char owner[40];
	char url[80];
	char *response;

	ui_list_reset(UI_LIST_LIBRARY, ++generation, TOP_HEADING, true, "Loading...");

	/* One row is taken by Liked Songs. */
	snprintf(url, sizeof(url), API "/me/playlists?limit=%d", UI_LIST_MAX - 1);
	response = request("GET", url, NULL, error, sizeof(error), NULL);
	if (response == NULL) {
		ui_list_reset(UI_LIST_LIBRARY, ++generation, TOP_HEADING, true, error);
		return;
	}

	*collection = (struct collection){.name = "Liked Songs", .subtitle = "Playlist"};
	model->collection_count = 1;

	for (const char *item = json_first(json_member(response, "items"));
	     item != NULL && model->collection_count < UI_LIST_MAX; item = json_next(item)) {
		collection = &model->collections[model->collection_count];

		if (!json_string(json_member(item, "id"), collection->id, sizeof(collection->id)) ||
		    !json_string(json_member(item, "name"), collection->name,
				 sizeof(collection->name))) {
			continue;
		}

		if (json_string(json_member(json_member(item, "owner"), "display_name"), owner,
				sizeof(owner))) {
			snprintf(collection->subtitle, sizeof(collection->subtitle),
				 "Playlist \xE2\x80\xA2 %s", owner);
		} else {
			strcpy(collection->subtitle, "Playlist");
		}
		model->collection_count++;
	}
	response_free(response);

	model->collections_loaded = true;
	show_collections();
}

static void open_collection(int index)
{
	const struct collection *collection = &model->collections[index];
	bool liked = collection->id[0] == '\0';
	/* Spotify renamed a playlist's "tracks" to "items"; try the old name too. */
	static const char *const names[][2] = {{"items", "item"}, {"tracks", "track"}};
	char url[200];
	char error[72];
	char title[96];
	char artist[96];
	char *response = NULL;
	int status;

	model->current = index;
	model->track_count = 0;
	model->tracks_shown = true;
	ui_list_reset(UI_LIST_LIBRARY, ++generation, collection->name, false, "Loading...");

	if (liked) {
		snprintf(url, sizeof(url), API "/me/tracks?market=from_token&limit=%d",
			 UI_LIST_MAX);
		response = request("GET", url, NULL, error, sizeof(error), NULL);
	}
	for (size_t i = 0; !liked && response == NULL && i < ARRAY_SIZE(names); i++) {
		snprintf(url, sizeof(url),
			 API "/playlists/%s/%s?market=from_token&limit=%d"
			 "&fields=items(%s(name,uri,duration_ms,artists(name)))",
			 collection->id, names[i][0], UI_LIST_MAX, names[i][1]);
		response = request("GET", url, NULL, error, sizeof(error), &status);
		/* Only an unknown endpoint is worth the other spelling. */
		if (status != 403 && status != 404 && status != 410) {
			break;
		}
	}
	if (response == NULL) {
		ui_list_reset(UI_LIST_LIBRARY, ++generation, collection->name, false, error);
		return;
	}

	ui_list_reset(UI_LIST_LIBRARY, ++generation, collection->name, false, NULL);
	for (const char *item = json_first(json_member(response, "items"));
	     item != NULL && model->track_count < UI_LIST_MAX; item = json_next(item)) {
		const char *track = json_member(item, "track");

		if (track == NULL) {
			track = json_member(item, "item");
		}
		/* Entries that are no longer available come as null. */
		if (!json_string(json_member(track, "uri"), model->track_uris[model->track_count],
				 sizeof(model->track_uris[0])) ||
		    !json_string(json_member(track, "name"), title, sizeof(title))) {
			continue;
		}
		json_string(json_member(json_first(json_member(track, "artists")), "name"), artist,
			    sizeof(artist));

		ui_list_add(UI_LIST_LIBRARY, generation, title, artist,
			    json_uint(json_member(track, "duration_ms"), 0));
		model->track_count++;
	}
	response_free(response);

	if (model->track_count == 0) {
		ui_list_reset(UI_LIST_LIBRARY, ++generation, collection->name, false, "Nothing to play here");
	}
}

/*
 * Sends a play request for this device; @p body is the JSON of what to play.
 * Returns whether Spotify accepted it.
 */
/* Play request for a list of tracks, starting with the one at @p index. */
static void uris_body(char *body, const char (*uris)[48], int count, int index)
{
	int len = snprintf(body, BODY_MAX, "{\"uris\":[");

	for (int i = 0; i < count; i++) {
		len += snprintf(&body[len], BODY_MAX - len, "%s\"%s\"", i > 0 ? "," : "", uris[i]);
	}
	snprintf(&body[len], BODY_MAX - len, "],\"offset\":{\"position\":%d}}", index);
}

/*
 * Starts playback on this device: of a track of the open collection, within
 * that collection, or of a search hit, followed by the hits after it.
 */
static void play_track(bool search_hit, int index)
{
	const struct collection *collection = &model->collections[model->current];
	char *body;

	lvgl_lock();
	body = lv_malloc(BODY_MAX);
	lvgl_unlock();
	if (body == NULL) {
		return;
	}

	if (search_hit) {
		uris_body(body, model->search_uris, model->search_count, index);
	} else if (collection->id[0] != '\0') {
		snprintf(body, BODY_MAX,
			 "{\"context_uri\":\"spotify:playlist:%s\",\"offset\":{\"uri\":\"%s\"}}",
			 collection->id, model->track_uris[index]);
	} else {
		/* Liked Songs: hand over the listed tracks themselves. */
		uris_body(body, model->track_uris, model->track_count, index);
	}
	(void)webapi_start_playback(body);

	lvgl_lock();
	lv_free(body);
	lvgl_unlock();
}

/* Starts playback of an artist, album or playlist on this device. */
static void play_context(const char *uri)
{
	char body[96];

	snprintf(body, sizeof(body), "{\"context_uri\":\"%s\"}", uri);
	(void)webapi_start_playback(body);
}

/* Appends @p text to @p url, percent-encoded. */
static void append_encoded(char *url, size_t size, const char *text)
{
	size_t len = strlen(url);

	for (; *text != '\0' && len + 4 < size; text++) {
		if (isalnum((unsigned char)*text) || strchr("-_.~", *text) != NULL) {
			url[len++] = *text;
		} else {
			len += snprintf(&url[len], size - len, "%%%02X", (unsigned char)*text);
		}
	}
	url[len] = '\0';
}

/*
 * Adds an artist, album or playlist to the search results. @p by is who it
 * is by, or empty.
 */
static void add_context(const char *item, const char *label, const char *by)
{
	char name[96];
	char subtitle[96];
	char *uri = model->context_uris[model->context_count];
	size_t uri_size = sizeof(model->context_uris[0]);
	bool has_uri;
	bool has_name;

	/* Hits that are not available come as null. */
	has_uri = json_string(json_member(item, "uri"), uri, uri_size);
	has_name = json_string(json_member(item, "name"), name, sizeof(name));
	if (!has_uri || !has_name) {
		return;
	}

	if (by[0] != '\0') {
		snprintf(subtitle, sizeof(subtitle), "%s " BULLET " %s", label, by);
	} else {
		snprintf(subtitle, sizeof(subtitle), "%s", label);
	}

	ui_list_add(UI_LIST_SEARCH, generation, name, subtitle, 0);
	model->context_count++;
}

static void list_songs(const char *response)
{
	const char *tracks = json_member(response, "tracks");
	const char *track = json_first(json_member(tracks, "items"));
	const char *first_artist;
	char title[96];
	char artist[80];
	char subtitle[96];
	char *uri;
	size_t uri_size = sizeof(model->search_uris[0]);
	uint32_t duration_ms;
	bool has_uri;
	bool has_title;

	while (track != NULL && model->search_count < SONG_ROWS) {
		uri = model->search_uris[model->search_count];
		has_uri = json_string(json_member(track, "uri"), uri, uri_size);
		has_title = json_string(json_member(track, "name"), title, sizeof(title));

		if (has_uri && has_title) {
			first_artist = json_first(json_member(track, "artists"));
			json_string(json_member(first_artist, "name"), artist, sizeof(artist));
			if (artist[0] != '\0') {
				snprintf(subtitle, sizeof(subtitle), "Song " BULLET " %s", artist);
			} else {
				snprintf(subtitle, sizeof(subtitle), "Song");
			}

			duration_ms = json_uint(json_member(track, "duration_ms"), 0);
			ui_list_add(UI_LIST_SEARCH, generation, title, subtitle, duration_ms);
			model->search_count++;
		}
		track = json_next(track);
	}
}

static void list_artists(const char *response)
{
	const char *artists = json_member(response, "artists");
	const char *artist = json_first(json_member(artists, "items"));
	int last = model->context_count + ARTIST_ROWS;

	while (artist != NULL && model->context_count < last) {
		add_context(artist, "Artist", "");
		artist = json_next(artist);
	}
}

static void list_albums(const char *response)
{
	const char *albums = json_member(response, "albums");
	const char *album = json_first(json_member(albums, "items"));
	const char *first_artist;
	char artist[64];
	int last = model->context_count + ALBUM_ROWS;

	while (album != NULL && model->context_count < last) {
		first_artist = json_first(json_member(album, "artists"));
		json_string(json_member(first_artist, "name"), artist, sizeof(artist));
		add_context(album, "Album", artist);
		album = json_next(album);
	}
}

static void list_playlists(const char *response)
{
	const char *playlists = json_member(response, "playlists");
	const char *playlist = json_first(json_member(playlists, "items"));
	const char *owner;
	char owner_name[64];
	int last = model->context_count + PLAYLIST_ROWS;

	while (playlist != NULL && model->context_count < last) {
		owner = json_member(playlist, "owner");
		json_string(json_member(owner, "display_name"), owner_name, sizeof(owner_name));
		add_context(playlist, "Playlist", owner_name);
		playlist = json_next(playlist);
	}
}

/* Lists the songs, artists, albums and playlists that match @p query. */
static void search(const char *query)
{
	/* Fewer when Spotify turns the first number down as too many */
	static const int limits[] = {SEARCH_LIMIT, 5};
	char url[360];
	char error[72];
	char *response = NULL;
	int status;
	int hits;

	model->search_count = 0;
	model->context_count = 0;
	ui_list_reset(UI_LIST_SEARCH, ++generation, query, false, "Searching...");

	for (size_t i = 0; response == NULL && i < ARRAY_SIZE(limits); i++) {
		/*
		 * No "market=from_token" here: for the search that needs a scope
		 * the authorisation does not ask for (HTTP 403).
		 */
		snprintf(url, sizeof(url),
			 API "/search?type=track%%2Cartist%%2Calbum%%2Cplaylist&limit=%d&q=",
			 limits[i]);
		append_encoded(url, sizeof(url), query);
		response = request("GET", url, NULL, error, sizeof(error), &status);
		if (status != 400) {
			break;
		}
	}
	if (response == NULL) {
		ui_list_reset(UI_LIST_SEARCH, ++generation, query, false, error);
		return;
	}

	ui_list_reset(UI_LIST_SEARCH, ++generation, query, false, NULL);
	list_songs(response);
	list_artists(response);
	list_albums(response);
	list_playlists(response);
	response_free(response);

	hits = model->search_count + model->context_count;
	if (hits == 0) {
		ui_list_reset(UI_LIST_SEARCH, ++generation, query, false, "Nothing found");
	}
}

static void library_handler(struct k_work *work)
{
	struct request req;
	int context;

	ARG_UNUSED(work);

	while (k_msgq_get(&library_requests, &req, K_NO_WAIT) == 0) {
		switch (req.type) {
		case REQUEST_OPEN:
			load_collections();
			break;
		case REQUEST_BACK:
			if (model->collections_loaded) {
				show_collections();
			} else {
				load_collections();
			}
			break;
		case REQUEST_SELECT:
			if (model->tracks_shown) {
				if (req.index >= 0 && req.index < model->track_count) {
					play_track(false, req.index);
				}
			} else if (req.index >= 0 && req.index < model->collection_count) {
				open_collection(req.index);
			}
			break;
		case REQUEST_SEARCH:
			search(req.query);
			break;
		case REQUEST_SEARCH_SELECT:
			context = req.index - model->search_count;
			if (req.index >= 0 && req.index < model->search_count) {
				play_track(true, req.index);
			} else if (context >= 0 && context < model->context_count) {
				play_context(model->context_uris[context]);
			}
			break;
		}
	}
}

int library_init(void)
{
	/* Like the rest of the UI, lives in the LVGL pool. */
	lvgl_lock();
	model = lv_zalloc(sizeof(*model));
	lvgl_unlock();
	if (model == NULL) {
		LOG_ERR("LVGL memory pool too small for the library");
		return -ENOMEM;
	}
	return 0;
}

static void submit(enum request_type type, int index, const char *query)
{
	struct request req = {.type = type, .index = index};

	if (query != NULL) {
		snprintf(req.query, sizeof(req.query), "%s", query);
	}

	if (model == NULL) {
		return;
	}
	if (k_msgq_put(&library_requests, &req, K_NO_WAIT) != 0) {
		LOG_WRN("Library busy, request dropped");
	}
	(void)webapi_submit(&library_work);
}

void library_open(void)
{
	submit(REQUEST_OPEN, 0, NULL);
}

void library_back(void)
{
	submit(REQUEST_BACK, 0, NULL);
}

void library_select(int index)
{
	submit(REQUEST_SELECT, index, NULL);
}

void library_search(const char *query)
{
	submit(REQUEST_SEARCH, 0, query);
}

void library_search_select(int index)
{
	submit(REQUEST_SEARCH_SELECT, index, NULL);
}
