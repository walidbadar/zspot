/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

#include <zephyr/kernel.h>
#include <zephyr/net/socket.h>
#include <zephyr/ztest.h>

#include "port/http.h"

/* The server of the test, on the loopback interface */
#define SERVER_PORT 8099
#define SERVER_URL  "http://127.0.0.1:8099/"
/* The body is sent in pieces of this size */
#define PIECE_SIZE  256

/* What the server answers the next request with */
static struct {
	size_t body_len;
	bool announce; /* Content-Length in the head, or the length told by the close */
} answer;

static K_SEM_DEFINE(listening, 0, 1);

static void serve(int client)
{
	char request[512];
	std::string head = "HTTP/1.1 200 OK\r\n";
	char piece[PIECE_SIZE];
	size_t sent = 0;

	/* The request head, which is small */
	for (size_t got = 0; got < sizeof(request) - 1;) {
		const ssize_t n = zsock_recv(client, request + got, sizeof(request) - 1 - got, 0);

		if (n <= 0) {
			return;
		}
		got += n;
		request[got] = '\0';
		if (strstr(request, "\r\n\r\n") != NULL) {
			break;
		}
	}

	if (answer.announce) {
		head += "Content-Length: " + std::to_string(answer.body_len) + "\r\n";
	}
	head += "Connection: close\r\n\r\n";
	(void)zsock_send(client, head.data(), head.size(), 0);

	memset(piece, 'x', sizeof(piece));
	while (sent < answer.body_len) {
		const size_t len = MIN(sizeof(piece), answer.body_len - sent);

		/* A client that has given up closes the connection: nothing to do */
		const ssize_t n = zsock_send(client, piece, len, 0);

		if (n <= 0) {
			return;
		}
		/* A send takes what the window has room for, not always the piece */
		sent += n;
	}
}

static void server_thread(void *, void *, void *)
{
	struct sockaddr_in local = {.sin_family = AF_INET, .sin_port = htons(SERVER_PORT)};
	const int one = 1;
	int listen_fd = zsock_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

	zassert_true(listen_fd >= 0, "No listening socket");
	zsock_setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	zassert_ok(zsock_bind(listen_fd, (struct sockaddr *)&local, sizeof(local)));
	zassert_ok(zsock_listen(listen_fd, 2));
	k_sem_give(&listening);

	while (true) {
		/*
		 * A client that has given up stops reading: a send to it ends
		 * instead of waiting. Long enough for the acknowledgements of a
		 * client that reads, which are delayed.
		 */
		struct timeval timeout = {.tv_sec = 2, .tv_usec = 0};
		const int client = zsock_accept(listen_fd, NULL, NULL);

		if (client < 0) {
			k_msleep(10);
			continue;
		}
		zsock_setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
		serve(client);
		zsock_close(client);
	}
}

K_THREAD_DEFINE(server, 4096, server_thread, NULL, NULL, NULL, 5, 0, 0);

static void *wait_for_server(void)
{
	zassert_ok(k_sem_take(&listening, K_SECONDS(5)), "The server does not listen");
	return NULL;
}

/* Whether a request with this limit on the body is refused */
static bool refused(size_t body_max, uint8_t *into = nullptr, size_t into_size = 0)
{
	try {
		(void)zspot::HttpConnection::fetch("GET", SERVER_URL, {}, {}, nullptr, into,
						   into_size, body_max);
	} catch (const std::runtime_error &) {
		return true;
	}
	return false;
}

/* A body within the limit arrives whole, announced or not */
ZTEST(zspot_http, test_body_within_limit)
{
	answer = {.body_len = 600, .announce = true};
	auto response = zspot::HttpConnection::fetch("GET", SERVER_URL);

	zassert_equal(response.status, 200);
	zassert_equal(response.body.size(), 600);
	zassert_equal(response.body.front(), 'x');
	zassert_equal(response.body.back(), 'x');

	answer = {.body_len = 600, .announce = false};
	response = zspot::HttpConnection::fetch("GET", SERVER_URL);
	zassert_equal(response.body.size(), 600);
}

/* A body beyond the configured limit is refused, by its announced length or as it comes */
ZTEST(zspot_http, test_body_beyond_limit)
{
	answer = {.body_len = CONFIG_ZSPOT_HTTP_BODY_MAX_SIZE + 1, .announce = true};
	zassert_true(refused(0));

	answer = {.body_len = CONFIG_ZSPOT_HTTP_BODY_MAX_SIZE + 1, .announce = false};
	zassert_true(refused(0));

	answer = {.body_len = CONFIG_ZSPOT_HTTP_BODY_MAX_SIZE, .announce = false};
	zassert_false(refused(0));
}

/* The size a request names is its limit */
ZTEST(zspot_http, test_body_limit_of_request)
{
	answer = {.body_len = 600, .announce = true};
	zassert_true(refused(599));
	zassert_false(refused(600));

	answer = {.body_len = 600, .announce = false};
	zassert_true(refused(599));
	zassert_false(refused(600));
}

/* A buffer of the caller is the limit, and what does not fit is reported, not refused */
ZTEST(zspot_http, test_body_into_buffer)
{
	uint8_t buffer[256];

	answer = {.body_len = 600, .announce = true};
	zassert_false(refused(0, buffer, sizeof(buffer)));

	auto response = zspot::HttpConnection::fetch("GET", SERVER_URL, {}, {}, nullptr, buffer,
						     sizeof(buffer));
	zassert_equal(response.status, 200);
	zassert_equal(response.stored, sizeof(buffer));
	zassert_true(response.overflow);
	zassert_true(response.body.empty());
}

ZTEST_SUITE(zspot_http, NULL, wait_for_server, NULL, NULL, NULL);
