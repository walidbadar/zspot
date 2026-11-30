/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "provisioning.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/dhcpv4_server.h>
#include <zephyr/net/http/server.h>
#include <zephyr/net/http/service.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/tls_credentials.h>
#include <zephyr/net/wifi_mgmt.h>

#include "ui.h"
#include "wifi.h"

LOG_MODULE_DECLARE(zspot_player, LOG_LEVEL_INF);

/* The network of the player while it is set up; the name ends in the MAC address */
#define SSID_PREFIX "zspot-"
#define ADDRESS     "192.168.4.1"
#define NETMASK     "255.255.255.0"
#define FIRST_LEASE "192.168.4.2"
#define PAGE_URL    "https://" ADDRESS

/* How long the access point stays: without a network entered, and once one is */
#define TIMEOUT     K_SECONDS(CONFIG_ZSPOT_PROVISIONING_TIMEOUT_SECONDS)
#define LEAVE_DELAY K_SECONDS(3)
/* How long the screen keeps a notice about the end of the setup */
#define NOTICE_TIMEOUT_MS 10000

/* The form as the browser sends it ("ssid=...&password=..."), and the page */
#define FORM_MAX 256
#define PAGE_MAX 1024

/* The certificate of the page, made by the build (CMakeLists.txt), under a tag after the roots' */
#define TLS_TAG 110

#define PAGE_HEAD                                                                                  \
	"<!doctype html><html><head><meta charset=\"utf-8\">"                                      \
	"<meta name=\"viewport\" content=\"width=device-width\"><title>zspot</title>"               \
	"<style>body{font-family:sans-serif;margin:2em}"                                           \
	"input,button{font-size:1.2em;margin:.3em 0 1em;display:block}</style>"                    \
	"</head><body>"
#define PAGE_TAIL "</body></html>"

#define FORM_HTML                                                                                  \
	"<form method=\"post\">"                                                                   \
	"<label>Network<input name=\"ssid\" maxlength=\"32\" required autofocus></label>"          \
	"<label>Password<input name=\"password\" type=\"password\" maxlength=\"63\"></label>"      \
	"<button>Join</button></form>"
#define NOT_UNDERSTOOD_HTML "<p>The form was not understood.</p><p><a href=\"/\">Back</a></p>"
#define REDIRECT_HTML       "<p><a href=\"" PAGE_URL "/\">The page is here.</a></p>"
#define JOINING_HTML                                                                               \
	"<p>The player stores the network and connects to it; this access point goes in a moment.</p>"

static const struct device *const button = DEVICE_DT_GET(DT_ALIAS(zspot_button));
static uint16_t https_port = 443;
static uint16_t http_port = 80;
static const sec_tag_t tls_tags[] = {TLS_TAG};
static const unsigned char certificate[] = {
#include "certs/provisioning.der.inc"
};
static const unsigned char certificate_key[] = {
#include "certs/provisioning_key.der.inc"
};

/* The access point and the network entered on its page */
static char ssid[WIFI_SSID_MAX_LEN + 1];
static char network[WIFI_SSID_MAX_LEN + 1];
static char password[WIFI_PSK_MAX_LEN + 1];
static bool active;
static bool entered;

/* The form, received in pieces, and the page sent back */
static char form[FORM_MAX + 1];
static size_t form_len;
static char page[PAGE_MAX];

static void start(struct k_work *work);
static void stop(struct k_work *work);
static K_WORK_DEFINE(start_work, start);
static K_WORK_DELAYABLE_DEFINE(stop_work, stop);

/* --- The page ------------------------------------------------------------- */

static void page_set(const char *headline, const char *body)
{
	snprintf(page, sizeof(page), PAGE_HEAD "<h1>%s</h1>%s" PAGE_TAIL, headline, body);
}

/* Where the value of a field starts in the form, or NULL */
static const char *form_find(const char *name)
{
	const size_t name_len = strlen(name);
	const char *field = form;

	while (field != NULL) {
		if (strncmp(field, name, name_len) == 0 && field[name_len] == '=') {
			return field + name_len + 1;
		}
		field = strchr(field, '&');
		if (field != NULL) {
			field++;
		}
	}
	return NULL;
}

/* The value as the browser encodes it: "+" for a space, "%XX" for a byte; false when too long */
static bool form_decode(const char *value, char *out, size_t size)
{
	size_t n = 0;

	while (*value != '\0' && *value != '&') {
		if (n == size - 1) {
			return false;
		}
		if (*value == '+') {
			out[n++] = ' ';
			value++;
		} else if (*value == '%' && isxdigit((unsigned char)value[1]) &&
			   isxdigit((unsigned char)value[2])) {
			char hex[3] = {value[1], value[2], '\0'};

			out[n++] = (char)strtoul(hex, NULL, 16);
			value += 3;
		} else {
			out[n++] = *value++;
		}
	}
	out[n] = '\0';
	return true;
}

static bool form_field(const char *name, char *out, size_t size)
{
	const char *value = form_find(name);

	return value != NULL && form_decode(value, out, size);
}

/* The whole form is in: store the network and leave the access point */
static void form_received(void)
{
	if (!form_field("ssid", network, sizeof(network)) || network[0] == '\0' ||
	    !form_field("password", password, sizeof(password))) {
		page_set("zspot Wi-Fi", NOT_UNDERSTOOD_HTML);
		return;
	}

	entered = true;
	LOG_INF("Network \"%s\" entered over the access point", network);
	page_set("Joining", JOINING_HTML);
	wifi_join(network, password);
	memset(password, 0, sizeof(password));
	k_work_reschedule(&stop_work, LEAVE_DELAY);
}

static int page_handler(struct http_client_ctx *client, enum http_transaction_status status,
			const struct http_request_ctx *request, struct http_response_ctx *response,
			void *user_data)
{
	ARG_UNUSED(user_data);

	if (status == HTTP_SERVER_TRANSACTION_ABORTED || status == HTTP_SERVER_TRANSACTION_COMPLETE) {
		form_len = 0;
		return 0;
	}

	if (client->method == HTTP_GET) {
		page_set("zspot Wi-Fi", FORM_HTML);
	} else {
		const size_t take = MIN(request->data_len, FORM_MAX - form_len);

		memcpy(form + form_len, request->data, take);
		form_len += take;
		if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
			return 0; /* More of the form to come */
		}
		form[form_len] = '\0';
		form_len = 0;
		form_received();
	}

	response->body = (const uint8_t *)page;
	response->body_len = strlen(page);
	response->final_chunk = true;
	return 0;
}

static struct http_resource_detail_dynamic page_detail = {
	.common = {
		.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		.bitmask_of_supported_http_methods = BIT(HTTP_GET) | BIT(HTTP_POST),
	},
	.cb = page_handler,
};

HTTPS_SERVICE_DEFINE(provisioning_service, NULL, &https_port, 1, 2, NULL, NULL, NULL, tls_tags,
		     sizeof(tls_tags));
HTTP_RESOURCE_DEFINE(provisioning_page, provisioning_service, "/", &page_detail);

/* Browsers try plain HTTP first: port 80 sends them on to the page, whatever the path */
static int redirect_handler(struct http_client_ctx *client, enum http_transaction_status status,
			    const struct http_request_ctx *request,
			    struct http_response_ctx *response, void *user_data)
{
	static const struct http_header location = {.name = "Location", .value = PAGE_URL "/"};

	ARG_UNUSED(client);
	ARG_UNUSED(request);
	ARG_UNUSED(user_data);

	if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
		return 0;
	}

	response->status = HTTP_302_FOUND;
	response->headers = &location;
	response->header_count = 1;
	response->body = (const uint8_t *)REDIRECT_HTML;
	response->body_len = sizeof(REDIRECT_HTML) - 1;
	response->final_chunk = true;
	return 0;
}

static struct http_resource_detail_dynamic redirect_detail = {
	.common = {
		.type = HTTP_RESOURCE_TYPE_DYNAMIC,
		.bitmask_of_supported_http_methods = BIT(HTTP_GET) | BIT(HTTP_POST),
	},
	.cb = redirect_handler,
};

HTTP_SERVICE_DEFINE(redirect_service, NULL, &http_port, 1, 2, NULL, &redirect_detail.common, NULL);

/* --- The access point ----------------------------------------------------- */

static int certificate_add(void)
{
	static bool added;
	int ret;

	if (added) {
		return 0;
	}
	ret = tls_credential_add(TLS_TAG, TLS_CREDENTIAL_PUBLIC_CERTIFICATE, certificate,
				 sizeof(certificate));
	if (ret == 0) {
		ret = tls_credential_add(TLS_TAG, TLS_CREDENTIAL_PRIVATE_KEY, certificate_key,
					 sizeof(certificate_key));
	}
	added = ret == 0;
	return ret;
}

static struct net_in_addr address_of(const char *text)
{
	struct net_in_addr addr;

	(void)net_addr_pton(NET_AF_INET, text, &addr);
	return addr;
}

static int access_point_enable(struct net_if *sap, const struct net_linkaddr *mac)
{
	struct wifi_connect_req_params params = {
		.ssid = (const uint8_t *)ssid,
		.band = WIFI_FREQ_BAND_2_4_GHZ,
		.channel = WIFI_CHANNEL_ANY,
		.security = WIFI_SECURITY_TYPE_NONE,
	};

	snprintf(ssid, sizeof(ssid), SSID_PREFIX "%02x%02x", mac->addr[mac->len - 2],
		 mac->addr[mac->len - 1]);
	params.ssid_length = strlen(ssid);

	if (sizeof(CONFIG_ZSPOT_PROVISIONING_PASSWORD) > 1) {
		params.security = WIFI_SECURITY_TYPE_PSK;
		params.psk = (const uint8_t *)CONFIG_ZSPOT_PROVISIONING_PASSWORD;
		params.psk_length = sizeof(CONFIG_ZSPOT_PROVISIONING_PASSWORD) - 1;
	}

	return net_mgmt(NET_REQUEST_WIFI_AP_ENABLE, sap, &params, sizeof(params));
}

/* The player's address on its network, and the ones it leases */
static int addresses_add(struct net_if *sap)
{
	struct net_in_addr addr = address_of(ADDRESS);
	struct net_in_addr mask = address_of(NETMASK);
	struct net_in_addr first = address_of(FIRST_LEASE);

	if (net_if_ipv4_addr_add(sap, &addr, NET_ADDR_MANUAL, 0) == NULL) {
		return -ENOMEM;
	}
	(void)net_if_ipv4_set_netmask_by_addr(sap, &addr, &mask);
	return net_dhcpv4_server_start(sap, &first);
}

static void addresses_remove(struct net_if *sap)
{
	struct net_in_addr addr = address_of(ADDRESS);

	(void)net_dhcpv4_server_stop(sap);
	(void)net_if_ipv4_addr_rm(sap, &addr);
}

/* On the system workqueue, from the button */
static void start(struct k_work *work)
{
	struct net_if *sap = net_if_get_wifi_sap();
	struct net_if *sta = net_if_get_wifi_sta();
	int ret;

	ARG_UNUSED(work);

	if (active) {
		return;
	}
	if (sap == NULL || sta == NULL) {
		LOG_ERR("No access point interface: cannot set Wi-Fi up this way");
		return;
	}

	ret = access_point_enable(sap, net_if_get_link_addr(sta));
	if (ret != 0) {
		LOG_ERR("Cannot start the access point (%d)", ret);
		return;
	}
	ret = addresses_add(sap);
	if (ret != 0) {
		/* Without an address and leases nobody reaches the page: not worth an access point */
		LOG_ERR("Cannot give the access point its addresses (%d)", ret);
		(void)net_mgmt(NET_REQUEST_WIFI_AP_DISABLE, sap, NULL, 0);
		ui_show_notice("Wi-Fi setup failed: the access point has no addresses",
			       NOTICE_TIMEOUT_MS);
		return;
	}
	ret = certificate_add();
	if (ret != 0) {
		LOG_ERR("Cannot register the certificate of the page (%d)", ret);
	} else {
		ret = http_server_start();
		if (ret != 0) {
			LOG_ERR("Cannot start the page (%d)", ret);
		}
	}

	active = true;
	entered = false;
	LOG_INF("Wi-Fi setup: join %s and open " PAGE_URL, ssid);
	snprintf(page, sizeof(page), "Wi-Fi setup: join %s and open " PAGE_URL, ssid);
	ui_show_notice(page, 0);
	k_work_reschedule(&stop_work, TIMEOUT);
}

/* On the system workqueue, from the timeout or the form */
static void stop(struct k_work *work)
{
	struct net_if *sap = net_if_get_wifi_sap();

	ARG_UNUSED(work);

	if (!active) {
		return;
	}

	(void)http_server_stop();
	addresses_remove(sap);
	(void)net_mgmt(NET_REQUEST_WIFI_AP_DISABLE, sap, NULL, 0);
	active = false;

	if (entered) {
		LOG_INF("Wi-Fi setup ended, joining the network entered");
		ui_show_notice("Joining the network entered", NOTICE_TIMEOUT_MS);
	} else {
		LOG_INF("Wi-Fi setup ended");
		ui_hide_notice();
	}
}

/* --- The button ----------------------------------------------------------- */

static void on_input(struct input_event *event, void *user_data)
{
	ARG_UNUSED(user_data);

	if (event->type == INPUT_EV_KEY && event->code == INPUT_KEY_WLAN && event->value != 0) {
		k_work_submit(&start_work);
	}
}

INPUT_CALLBACK_DEFINE(button, on_input, NULL);
