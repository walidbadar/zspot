/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/**
 * @file
 * @brief HTTP(S) client built on Zephyr BSD sockets, TLS sockets and the
 *        Zephyr HTTP client library (subsys/net/lib/http).
 */

#ifndef ZSPOT_PORT_HTTP_H_
#define ZSPOT_PORT_HTTP_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zspot
{

struct HttpUrl {
	bool tls = false;
	std::string host;
	uint16_t port = 80;
	std::string path = "/";

	static HttpUrl parse(const std::string &url);
};

struct HttpResponse {
	int status = 0;

	bool has_content_length = false;
	size_t content_length = 0;

	bool has_content_range = false;
	size_t range_start = 0;
	size_t range_end = 0;
	size_t range_total = 0;

	std::vector<uint8_t> body;

	/**
	 * Where the body went instead of into @ref body, for a request that
	 * named a buffer: how much of it was stored, and whether there was
	 * more than the buffer holds.
	 */
	size_t stored = 0;
	bool overflow = false;

	/** Total size reported by Content-Range, or Content-Length otherwise. */
	size_t totalLength() const
	{
		return has_content_range ? range_total : content_length;
	}
};

/**
 * @brief A keep-alive HTTP connection.
 *
 * Requests are executed synchronously; the body is collected into
 * HttpResponse::body, or stored in the buffer that the request names. The
 * latter saves a response of unknown size from being held twice.
 *
 * A body that is collected is held to a limit: the size the request names
 * as @p body_max, or CONFIG_ZSPOT_HTTP_BODY_MAX_SIZE without one. A server
 * that sends more, or announces more, ends the request before the memory
 * is spent on it.
 */
class HttpConnection
{
public:
	/** Header lines without the trailing CRLF, e.g. "Range: bytes=0-100". */
	using Headers = std::vector<std::string>;

	HttpConnection() = default;
	~HttpConnection();

	HttpConnection(const HttpConnection &) = delete;
	HttpConnection &operator=(const HttpConnection &) = delete;

	void open(const HttpUrl &url);
	void close();

	/**
	 * Whether the certificate of a TLS server has to be one that the
	 * registered authorities vouch for (CONFIG_ZSPOT_TLS_SEC_TAG). On by
	 * default; takes effect with the next connection.
	 */
	void setVerify(bool verify)
	{
		verify_ = verify;
	}
	bool isOpen() const
	{
		return sock_ >= 0;
	}

	/**
	 * Performs a request on this connection, opening or re-opening it when
	 * necessary. Throws std::runtime_error when the transfer fails, or when
	 * the body collected would pass @p body_max (0: the configured limit).
	 */
	HttpResponse request(const char *method, const std::string &url,
			     const Headers &headers = {}, const std::vector<uint8_t> &payload = {},
			     const char *content_type = nullptr, uint8_t *into = nullptr,
			     size_t into_size = 0, size_t body_max = 0);

	HttpResponse get(const std::string &url, const Headers &headers = {},
			 size_t body_max = 0)
	{
		return request("GET", url, headers, {}, nullptr, nullptr, 0, body_max);
	}

	/** One-shot helper: connect, request, close. */
	static HttpResponse fetch(const char *method, const std::string &url,
				  const Headers &headers = {},
				  const std::vector<uint8_t> &payload = {},
				  const char *content_type = nullptr, uint8_t *into = nullptr,
				  size_t into_size = 0, size_t body_max = 0);

	static std::string rangeHeader(size_t from, size_t to);
	static std::string lastBytesHeader(size_t bytes);

private:
	int execute(const char *method, const HttpUrl &url, const Headers &headers,
		    const std::vector<uint8_t> &payload, const char *content_type,
		    uint8_t *into, size_t into_size, size_t body_max, HttpResponse &response);

	int sock_ = -1;
	HttpUrl url_;
	bool used_ = false;
	bool verify_ = true;
};

} /* namespace zspot */

#endif /* ZSPOT_PORT_HTTP_H_ */
