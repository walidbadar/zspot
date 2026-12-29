/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/*
 * C API facade over the protocol core.
 */

#include <zspot/zspot.h>

#include <zephyr/kernel.h>
#include <zephyr/net/net_event.h>
#include <zephyr/net/net_mgmt.h>
#if CONFIG_ZSPOT_EXTERNAL_TLS_HEAP_SIZE > 0
#include <mbedtls/memory_buffer_alloc.h>
#endif

#include <atomic>
#include <cerrno>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/Context.h"
#include "core/LoginBlob.h"
#include "core/MercurySession.h"
#include "core/SpircHandler.h"
#include "core/TrackPlayer.h"
#include "core/TrackQueue.h"
#include "port/http.h"
#include "port/log.h"
#include "port/mem.h"
#include "port/sync.h"
#include "port/thread.h"

#ifdef CONFIG_ZSPOT_MDNS
#include "port/mdns.h"
#endif
#ifdef CONFIG_ZSPOT_ZEROCONF
#include "port/zeroconf.h"
#endif

ZSPOT_LOG_MODULE_DECLARE();

namespace
{

class SessionTask;

struct state {
	bool initialised = false;
	std::string device_name;
	AudioFormat audio_format = AudioFormat_OGG_VORBIS_160;
	uint16_t initial_volume = 0;

	/*
	 * Credentials in three places, so that a hand-over that arrives at any
	 * time does not reach into a session that is running:
	 *  - blob: what the next zspot_connect() signs in with
	 *  - zeroconf_blob: the key exchange of the hand-over, and what the
	 *    Spotify app handed over last
	 *  - session_blob: what the running session signed in with, and
	 *    reconnects with
	 * The first two are guarded by lock.
	 */
	zspot::Mutex lock;
	std::shared_ptr<cspot::LoginBlob> blob;
	std::shared_ptr<cspot::LoginBlob> zeroconf_blob;
	std::shared_ptr<cspot::LoginBlob> session_blob;
	std::shared_ptr<cspot::Context> ctx;
	std::shared_ptr<cspot::SpircHandler> handler;
	std::unique_ptr<SessionTask> task;

	zspot_event_cb_t event_cb = nullptr;
	zspot_pcm_cb_t pcm_cb = nullptr;
	void *user_data = nullptr;

	std::atomic<bool> running = false;
	std::atomic<bool> connected = false;
	std::atomic<bool> have_credentials = false;
	/* The Spotify app handed credentials over and zspot_zeroconf_wait() has not said so yet */
	std::atomic<bool> handover = false;

	/* Set by the network events, passed on by the session thread */
	std::atomic<bool> network_down = false;
	std::atomic<bool> network_up = false;

	/* Track boundary detection in on_pcm() */
	std::atomic<bool> track_restarted = false;
	std::string pcm_track_id;

	struct k_sem credentials_sem;
	struct k_sem connect_sem;
	int connect_result = 0;
};

/*
 * The state is constructed in storage of its own and never destroyed. As a
 * global object it was destroyed by exit(), which only a player that is a
 * process of a host reaches: its destructor joins the session thread, and a
 * kernel call that waits has no kernel left to return to there.
 */
alignas(state) unsigned char g_storage[sizeof(state)];
state &g = *new (g_storage) state;

AudioFormat to_audio_format(enum zspot_audio_format format)
{
	switch (format) {
	case ZSPOT_FORMAT_OGG_VORBIS_96:
		return AudioFormat_OGG_VORBIS_96;
	case ZSPOT_FORMAT_OGG_VORBIS_320:
		return AudioFormat_OGG_VORBIS_320;
	case ZSPOT_FORMAT_OGG_VORBIS_160:
	default:
		return AudioFormat_OGG_VORBIS_160;
	}
}

void emit(const struct zspot_event &event)
{
	if (g.event_cb != nullptr) {
		g.event_cb(&event, g.user_data);
	}
}

void on_spirc_event(std::unique_ptr<cspot::SpircHandler::Event> ev)
{
	using EventType = cspot::SpircHandler::EventType;
	struct zspot_event out = {};

	switch (ev->eventType) {
	case EventType::PLAY_PAUSE:
		out.type = ZSPOT_EVENT_PLAY_PAUSE;
		out.paused = std::get<bool>(ev->data);
		break;
	case EventType::VOLUME:
		out.type = ZSPOT_EVENT_VOLUME;
		out.volume = static_cast<uint16_t>(std::get<int>(ev->data));
		break;
	case EventType::TRACK_INFO: {
		const auto &info = std::get<cspot::TrackInfo>(ev->data);

		out.type = ZSPOT_EVENT_TRACK_INFO;
		out.track.name = info.name.c_str();
		out.track.album = info.album.c_str();
		out.track.artist = info.artist.c_str();
		out.track.image_url = info.imageUrl.c_str();
		out.track.track_id = info.trackId.c_str();
		out.track.uri = info.uri.c_str();
		out.track.duration_ms = info.duration;
		out.track.number = info.number;
		out.track.disc_number = info.discNumber;
		break;
	}
	case EventType::DISC:
		out.type = ZSPOT_EVENT_DISCONNECT;
		break;
	case EventType::NEXT:
		out.type = ZSPOT_EVENT_NEXT;
		break;
	case EventType::PREV:
		out.type = ZSPOT_EVENT_PREV;
		break;
	case EventType::SEEK:
		out.type = ZSPOT_EVENT_SEEK;
		out.position_ms = static_cast<uint32_t>(std::get<int>(ev->data));
		break;
	case EventType::DEPLETED:
		out.type = ZSPOT_EVENT_DEPLETED;
		break;
	case EventType::FLUSH:
		out.type = ZSPOT_EVENT_FLUSH;
		break;
	case EventType::PLAYBACK_START:
		out.type = ZSPOT_EVENT_PLAYBACK_START;
		out.position_ms = static_cast<uint32_t>(std::get<int>(ev->data));
		g.track_restarted = true;
		break;
	case EventType::REPEAT:
		out.type = ZSPOT_EVENT_REPEAT;
		out.repeat = static_cast<enum zspot_repeat>(std::get<int>(ev->data));
		break;
	case EventType::QUEUE:
		out.type = ZSPOT_EVENT_QUEUE_CHANGED;
		out.context_uri = std::get<std::string>(ev->data).c_str();
		break;
	default:
		return;
	}
	emit(out);
}

void on_connection_state(bool connected)
{
	struct zspot_event event = {};

	g.connected = connected;
	event.type = connected ? ZSPOT_EVENT_CONNECTION_RESTORED : ZSPOT_EVENT_CONNECTION_LOST;
	emit(event);
}

#if defined(CONFIG_NET_MGMT_EVENT)
/*
 * A link that goes down takes the connection with it, which the session would
 * only notice at the ping timeout. An interface or an address that appears
 * ends the wait between two reconnection attempts.
 */
struct net_mgmt_event_callback iface_cb;
struct net_mgmt_event_callback ipv4_cb;

void on_net_event(struct net_mgmt_event_callback *cb, uint64_t event, struct net_if *iface)
{
	ARG_UNUSED(cb);
	ARG_UNUSED(iface);

	if (event == NET_EVENT_IF_DOWN) {
		g.network_down = true;
	} else {
		g.network_up = true;
	}
}
#endif

size_t on_pcm(uint8_t *data, size_t len, std::string_view track_id)
{
	/*
	 * Gapless transitions carry no event of their own: the track id of the
	 * PCM changes. A freshly loaded track may keep the id (restart), which
	 * PLAYBACK_START covers.
	 */
	if (g.track_restarted.exchange(false) || track_id != g.pcm_track_id) {
		struct zspot_event event = {};

		g.pcm_track_id = track_id;
		event.type = ZSPOT_EVENT_TRACK_BEGIN;
		emit(event);
	}

	if (g.pcm_cb == nullptr) {
		return len; /* nobody listening: discard */
	}
	return g.pcm_cb(data, len, g.user_data);
}

/*
 * Owns the session: connects and authenticates (reported back through
 * connect_sem), then dispatches Mercury packets until disconnected.
 */
class SessionTask : public zspot::Task
{
public:
	SessionTask() : zspot::Task("zspot_main", CONFIG_ZSPOT_MAIN_STACK_SIZE, 1)
	{
	}

protected:
	void runTask() override
	{
		g.connect_result = connect();
		k_sem_give(&g.connect_sem);
		if (g.connect_result != 0) {
			return;
		}

		while (g.running) {
			if (g.network_down.exchange(false)) {
				g.ctx->session->notifyNetworkState(false);
			}
			if (g.network_up.exchange(false)) {
				g.ctx->session->notifyNetworkState(true);
			}

			try {
				g.ctx->session->handlePacket();
			} catch (const std::exception &e) {
				LOG_ERR("Mercury dispatch error: %s", e.what());
			}
		}
	}

private:
	int connect()
	{
		try {
			g.ctx = cspot::Context::createFromBlob(g.session_blob);
			g.ctx->config.audioFormat = g.audio_format;
			g.ctx->config.volume = g.initial_volume;

			LOG_INF("Connecting to Spotify as %s", g.session_blob->getUserName().c_str());
			g.ctx->session->connectWithRandomAp();

			auto token = g.ctx->session->authenticate(g.session_blob);

			if (token.empty()) {
				LOG_ERR("Spotify rejected the credentials");
				return -EACCES;
			}

			/* Keep the reusable credentials for login5 and for persisting. */
			g.ctx->config.authData = token;

			g.network_down = false;
			g.network_up = false;
			g.ctx->session->setConnectionStateHandler(on_connection_state);
			g.ctx->session->startTask();

			g.handler = std::make_shared<cspot::SpircHandler>(g.ctx);
			g.handler->setEventHandler(on_spirc_event);
			g.handler->getTrackPlayer()->setDataCallback(on_pcm);

			g.connected = true;
			LOG_INF("Spotify session established");
			{
				/* Whom the device answers the Spotify app it plays for */
				std::scoped_lock lock(g.lock);

				if (g.zeroconf_blob) {
					g.zeroconf_blob->username = g.session_blob->username;
				}
			}
			return 0;
		} catch (const std::exception &e) {
			LOG_ERR("Connection failed: %s", e.what());
			return -EIO;
		}
	}
};

} /* namespace */

/* Lifecycle --------------------------------------------------------------- */

int zspot_init(const struct zspot_config *config)
{
	if (g.initialised) {
		return -EALREADY;
	}

	g.device_name = (config != nullptr && config->device_name != nullptr)
				? config->device_name
				: CONFIG_ZSPOT_DEVICE_NAME;
	g.audio_format = to_audio_format(config != nullptr ? config->audio_format
							   : ZSPOT_FORMAT_OGG_VORBIS_160);
	g.initial_volume = config != nullptr ? config->initial_volume : 0;

	k_sem_init(&g.credentials_sem, 0, 1);
	k_sem_init(&g.connect_sem, 0, 1);

#if CONFIG_ZSPOT_EXTERNAL_TLS_HEAP_SIZE > 0
	/*
	 * Move the Mbed TLS buffer allocator to external memory; the static
	 * heap configured with CONFIG_MBEDTLS_HEAP_SIZE is then only a stub.
	 */
	static void *tls_heap = zspot_mem_alloc(CONFIG_ZSPOT_EXTERNAL_TLS_HEAP_SIZE);

	if (tls_heap != nullptr) {
		mbedtls_memory_buffer_alloc_free();
		mbedtls_memory_buffer_alloc_init(static_cast<unsigned char *>(tls_heap),
						 CONFIG_ZSPOT_EXTERNAL_TLS_HEAP_SIZE);
	} else {
		LOG_WRN("No external memory for the TLS heap, using the static one");
	}
#endif

	try {
		g.blob = std::make_shared<cspot::LoginBlob>(g.device_name);
	} catch (const std::exception &e) {
		LOG_ERR("Initialisation failed: %s", e.what());
		return -EIO;
	}

#if defined(CONFIG_NET_MGMT_EVENT)
	net_mgmt_init_event_callback(&iface_cb, on_net_event, NET_EVENT_IF_DOWN | NET_EVENT_IF_UP);
	net_mgmt_add_event_callback(&iface_cb);
	net_mgmt_init_event_callback(&ipv4_cb, on_net_event, NET_EVENT_IPV4_ADDR_ADD);
	net_mgmt_add_event_callback(&ipv4_cb);
#endif

	g.initialised = true;
	LOG_INF("zspot initialised, device id %s", g.blob->getDeviceId().c_str());
	return 0;
}

const char *zspot_device_id(void)
{
	return g.blob ? g.blob->getDeviceId().c_str() : "";
}

const char *zspot_device_name(void)
{
	return g.device_name.c_str();
}

/* Credentials ------------------------------------------------------------- */

int zspot_credentials_set_user_pass(const char *username, const char *password)
{
	if (!g.initialised || username == nullptr || password == nullptr) {
		return -EINVAL;
	}
	{
		std::scoped_lock lock(g.lock);

		g.blob->loadUserPass(username, password);
	}
	g.have_credentials = true;
	return 0;
}

int zspot_credentials_load_json(const char *json)
{
	if (!g.initialised || json == nullptr) {
		return -EINVAL;
	}
	std::scoped_lock lock(g.lock);

	try {
		g.blob->loadJson(json);
	} catch (const std::exception &e) {
		LOG_ERR("Invalid credentials: %s", e.what());
		return -EINVAL;
	}
	g.have_credentials = !g.blob->authData.empty();
	return g.have_credentials ? 0 : -EINVAL;
}

int zspot_credentials_save_json(char *buf, size_t size)
{
	std::string json;

	if (!g.initialised || buf == nullptr) {
		return -EINVAL;
	}
	if (g.connected && g.ctx) {
		json = g.ctx->getCredentialsJson();
	} else if (g.have_credentials) {
		std::scoped_lock lock(g.lock);

		json = g.blob->toJson();
	} else {
		return -ENOENT;
	}
	if (json.size() + 1 > size) {
		return -ENOMEM;
	}
	memcpy(buf, json.c_str(), json.size() + 1);
	return static_cast<int>(json.size());
}

bool zspot_credentials_available(void)
{
	return g.have_credentials;
}

void zspot_credentials_clear(void)
{
	std::scoped_lock lock(g.lock);

	g.have_credentials = false;
	g.handover = false;
	if (g.blob) {
		g.blob->authData.clear();
		g.blob->username.clear();
	}
	k_sem_reset(&g.credentials_sem);
}

/* Zeroconf ---------------------------------------------------------------- */

int zspot_zeroconf_start(void)
{
	if (!g.initialised) {
		return -EINVAL;
	}
#ifdef CONFIG_ZSPOT_ZEROCONF
	try {
		std::scoped_lock lock(g.lock);

		/* A blob of its own: its key pair answers the Spotify app at any time */
		g.zeroconf_blob = std::make_shared<cspot::LoginBlob>(g.device_name);
		if (g.session_blob) {
			g.zeroconf_blob->username = g.session_blob->username;
		}
	} catch (const std::exception &e) {
		LOG_ERR("Cannot prepare the hand-over: %s", e.what());
		return -EIO;
	}

	int ret = zspot::zeroconf_start(g.zeroconf_blob, &g.lock, []() {
		{
			std::scoped_lock lock(g.lock);

			g.blob->username = g.zeroconf_blob->username;
			g.blob->authData = g.zeroconf_blob->authData;
			g.blob->authType = g.zeroconf_blob->authType;
		}
		g.have_credentials = true;
		g.handover = true;
		k_sem_give(&g.credentials_sem);
	});

	if (ret < 0) {
		g.zeroconf_blob.reset();
		return ret;
	}
#ifdef CONFIG_ZSPOT_MDNS
	ret = zspot_mdns_advertise(g.device_name.c_str(), CONFIG_ZSPOT_ZEROCONF_PORT);
	if (ret < 0) {
		return ret;
	}
#endif
	return 0;
#else
	return -ENOTSUP;
#endif
}

int zspot_zeroconf_wait(int32_t timeout_ms)
{
	const k_timeout_t timeout = timeout_ms < 0 ? K_FOREVER : K_MSEC(timeout_ms);

	/* The semaphore may be left over from a hand-over that was reported already */
	while (!g.handover.exchange(false)) {
		if (k_sem_take(&g.credentials_sem, timeout) != 0) {
			return -EAGAIN;
		}
	}
	return 0;
}

void zspot_zeroconf_stop(void)
{
#ifdef CONFIG_ZSPOT_MDNS
	zspot_mdns_withdraw();
#endif
#ifdef CONFIG_ZSPOT_ZEROCONF
	zspot::zeroconf_stop();
	{
		std::scoped_lock lock(g.lock);

		g.zeroconf_blob.reset();
	}
#endif
}

/* Session ----------------------------------------------------------------- */

int zspot_connect(zspot_event_cb_t event_cb, zspot_pcm_cb_t pcm_cb, void *user_data)
{
	if (!g.initialised || !g.have_credentials) {
		return -EINVAL;
	}
	if (g.running) {
		return -EALREADY;
	}

	try {
		/* The session keeps what it signed in with, whatever is handed over later */
		std::scoped_lock lock(g.lock);
		auto snapshot = std::make_shared<cspot::LoginBlob>(g.device_name);

		snapshot->username = g.blob->username;
		snapshot->authData = g.blob->authData;
		snapshot->authType = g.blob->authType;
		g.session_blob = snapshot;
	} catch (const std::exception &e) {
		LOG_ERR("Cannot prepare the session: %s", e.what());
		return -EIO;
	}

	g.event_cb = event_cb;
	g.pcm_cb = pcm_cb;
	g.user_data = user_data;
	g.running = true;

	k_sem_reset(&g.connect_sem);
	g.task = std::make_unique<SessionTask>();
	if (!g.task->startTask()) {
		g.running = false;
		g.task.reset();
		return -ENOMEM;
	}

	k_sem_take(&g.connect_sem, K_FOREVER);
	if (g.connect_result != 0) {
		g.running = false;
		g.task.reset();
		g.handler.reset();
		g.ctx.reset();
		g.session_blob.reset();
	}
	return g.connect_result;
}

void zspot_disconnect(void)
{
	if (!g.running) {
		return;
	}
	g.running = false;
	g.connected = false;

	if (g.handler) {
		g.handler->disconnect();
	}
	g.task.reset(); /* joins the session thread */
	g.handler.reset();
	g.ctx.reset();
	g.session_blob.reset();
	LOG_INF("Disconnected from Spotify");
}

bool zspot_is_connected(void)
{
	return g.connected;
}

/* Playback control -------------------------------------------------------- */

void zspot_set_pause(bool paused)
{
	if (g.handler) {
		g.handler->setPause(paused);
	}
}

bool zspot_next(void)
{
	return g.handler ? g.handler->nextSong() : false;
}

bool zspot_previous(void)
{
	return g.handler ? g.handler->previousSong() : false;
}

void zspot_set_volume(uint16_t volume)
{
	if (g.handler) {
		g.handler->setRemoteVolume(volume);
	}
}

void zspot_seek(uint32_t position_ms)
{
	if (g.handler) {
		g.handler->seekMs(position_ms);
	}
}

/* The values of enum zspot_repeat follow TrackQueue::RepeatMode */
static_assert(static_cast<int>(cspot::TrackQueue::RepeatMode::OFF) == ZSPOT_REPEAT_OFF);
static_assert(static_cast<int>(cspot::TrackQueue::RepeatMode::CONTEXT) == ZSPOT_REPEAT_ALL);
static_assert(static_cast<int>(cspot::TrackQueue::RepeatMode::TRACK) == ZSPOT_REPEAT_TRACK);

void zspot_set_repeat(enum zspot_repeat mode)
{
	if (g.handler) {
		g.handler->setRepeat(static_cast<cspot::TrackQueue::RepeatMode>(mode));
	}
}

enum zspot_repeat zspot_get_repeat(void)
{
	return g.handler ? static_cast<enum zspot_repeat>(g.handler->getRepeat())
			 : ZSPOT_REPEAT_OFF;
}

void zspot_notify_audio_reached_playback(void)
{
	if (g.handler) {
		g.handler->notifyAudioReachedPlayback();
	}
}

void zspot_notify_audio_ended(void)
{
	if (g.handler) {
		g.handler->notifyAudioEnded();
	}
}

void zspot_update_position_ms(uint32_t position_ms)
{
	if (g.handler) {
		g.handler->updatePositionMs(position_ms);
	}
}

/* Play queue -------------------------------------------------------------- */

int zspot_queue_size(void)
{
	return g.handler ? static_cast<int>(g.handler->getTrackQueue()->getTrackCount()) : 0;
}

int zspot_queue_position(void)
{
	return g.handler ? g.handler->getTrackQueue()->getCurrentIndex() : -1;
}

int zspot_queue_get_track(int index, zspot_queue_track_cb_t cb, void *user_data)
{
	if (cb == nullptr) {
		return -EINVAL;
	}
	if (!g.handler) {
		return -ENOTCONN;
	}

	bool sent = g.handler->getTrackQueue()->requestTrackInfo(
		index, [index, cb, user_data](const cspot::TrackInfo *info) {
			struct zspot_track_info track = {};

			if (info == nullptr) {
				cb(index, nullptr, user_data);
				return;
			}
			track.name = info->name.c_str();
			track.album = info->album.c_str();
			track.artist = info->artist.c_str();
			track.image_url = info->imageUrl.c_str();
			track.track_id = info->trackId.c_str();
			track.uri = info->uri.c_str();
			track.duration_ms = info->duration;
			track.number = info->number;
			track.disc_number = info->discNumber;
			cb(index, &track, user_data);
		});

	return sent ? 0 : -EINVAL;
}

bool zspot_queue_play(int index)
{
	return g.handler ? g.handler->playIndex(index) : false;
}

/* Utilities --------------------------------------------------------------- */

int zspot_http_get(const char *url, uint8_t *buf, size_t size)
{
	if (url == nullptr || buf == nullptr) {
		return -EINVAL;
	}

	try {
		/* Straight into the buffer of the caller: nothing is held twice */
		auto response = zspot::HttpConnection::fetch("GET", url, {}, {}, nullptr, buf, size);

		if (response.status != 200) {
			LOG_WRN("GET %s: HTTP %d", url, response.status);
			return -EIO;
		}
		if (response.overflow) {
			return -ENOMEM;
		}
		return static_cast<int>(response.stored);
	} catch (const std::exception &e) {
		LOG_WRN("GET %s failed: %s", url, e.what());
		return -EIO;
	}
}

int zspot_http_request(const char *method, const char *url, const char *const *headers,
		       const char *content_type, const char *body, uint8_t *buf, size_t size,
		       size_t *len)
{
	if (method == nullptr || url == nullptr || buf == nullptr || len == nullptr) {
		return -EINVAL;
	}

	try {
		zspot::HttpConnection::Headers header_lines;
		std::vector<uint8_t> payload;

		for (; headers != nullptr && *headers != nullptr; headers++) {
			header_lines.emplace_back(*headers);
		}
		if (body != nullptr) {
			payload.assign(body, body + strlen(body));
		}

		auto response = zspot::HttpConnection::fetch(method, url, header_lines, payload,
							     content_type, buf, size);

		if (response.overflow) {
			return -ENOMEM;
		}
		*len = response.stored;
		return response.status;
	} catch (const std::exception &e) {
		LOG_WRN("%s %s failed: %s", method, url, e.what());
		return -EIO;
	}
}
