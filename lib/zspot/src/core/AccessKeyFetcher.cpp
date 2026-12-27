/*
 * Copyright (c) 2020-2024 Filip Krzywda (feelfreelinux) and cspot contributors
 * Copyright (c) 2026 Muhammad Waleed Badar (Zephyr port)
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "core/AccessKeyFetcher.h"

#include <cstring>           // for strrchr
#include <initializer_list>  // for initializer_list
#include <map>               // for operator!=, operator==
#include <type_traits>       // for remove_extent_t
#include <vector>            // for vector

#include "core/Context.h"
#include "port/http.h"
#include "port/log.h"
#include "core/MercurySession.h"    // for MercurySession, MercurySession::Res...
#include "port/protobuf.h"
#include "port/protobuf.h"
#include "core/Packet.h"            // for cspot
#include "core/TimeProvider.h"      // for TimeProvider
#include "core/Utils.h"             // for string_format

#include "protobuf/login5.pb.h"  // for LoginRequest

ZSPOT_LOG_MODULE_DECLARE();

using namespace cspot;

static std::string CLIENT_ID =
    "65b708073fc0480ea92a077233ca87bd";  // Spotify web client's client id

// After a request that failed the next one waits this long. The track queue
// asks for the key ten times a second, and each request tries four times.
static const long long RETRY_DELAY_MS = 5000;

static std::string SCOPES =
    "streaming,user-library-read,user-library-modify,user-top-read,user-read-"
    "recently-played";  // Required access scopes

AccessKeyFetcher::AccessKeyFetcher(std::shared_ptr<cspot::Context> ctx)
    : ctx(ctx) {}

bool AccessKeyFetcher::isExpired() {
  if (accessKey.empty()) {
    return true;
  }

  if (ctx->timeProvider->getSyncedTimestamp() > static_cast<unsigned long long>(expiresAt)) {
    return true;
  }

  return false;
}

std::string AccessKeyFetcher::getAccessKey() {
  if (!isExpired()) {
    return accessKey;
  }

  if (static_cast<long long>(ctx->timeProvider->getSyncedTimestamp()) <
      retryAt) {
    return accessKey;
  }

  updateAccessKey();

  return accessKey;
}

void AccessKeyFetcher::updateAccessKey() {
  if (keyPending) {
    // Already pending refresh request
    return;
  }

  keyPending = true;

  // Prepare a protobuf login request
  static LoginRequest loginRequest = LoginRequest_init_zero;
  static LoginResponse loginResponse = LoginResponse_init_zero;

  // Assign necessary request fields
  loginRequest.client_info.client_id.funcs.encode = &zspot::nanopb::encodeString;
  loginRequest.client_info.client_id.arg = &CLIENT_ID;

  loginRequest.client_info.device_id.funcs.encode = &zspot::nanopb::encodeString;
  loginRequest.client_info.device_id.arg = &ctx->config.deviceId;

  loginRequest.login_method.stored_credential.username.funcs.encode =
      &zspot::nanopb::encodeString;
  loginRequest.login_method.stored_credential.username.arg =
      &ctx->config.username;

  // Set login method to stored credential
  loginRequest.which_login_method = LoginRequest_stored_credential_tag;
  loginRequest.login_method.stored_credential.data.funcs.encode =
      &zspot::nanopb::encodeVector;
  loginRequest.login_method.stored_credential.data.arg = &ctx->config.authData;

  // Max retry of 3, can receive different hash cat types
  int retryCount = 3;
  bool success = false;

  do {
    auto encodedRequest = pbEncode(LoginRequest_fields, &loginRequest);
    CSPOT_LOG(info, "Access token expired, fetching new one... %d",
              encodedRequest.size());

    // Perform a login5 request, containing the encoded protobuf data
    std::vector<uint8_t> responseBytes;
    int status = 0;
    try {
      auto response = zspot::HttpConnection::fetch(
          "POST", "https://login5.spotify.com/v3/login", {}, encodedRequest,
          "application/x-protobuf");
      status = response.status;
      responseBytes = std::move(response.body);
    } catch (const std::exception& e) {
      // Not reachable right now: the caller asks again later
      CSPOT_LOG(error, "Access token request failed: %s", e.what());
      break;
    }

    // Deserialize the response
    pbDecode(loginResponse, LoginResponse_fields, responseBytes);

    if (loginResponse.which_response == LoginResponse_ok_tag) {
      // Successfully received an auth token
      CSPOT_LOG(info, "Access token sucessfully fetched");
      success = true;

      accessKey = std::string(loginResponse.response.ok.access_token);

      // Expire in ~30 minutes
      int expiresIn = 3600 / 2;

      if (loginResponse.response.ok.has_access_token_expires_in) {
        expiresIn = loginResponse.response.ok.access_token_expires_in / 2;
      }

      this->expiresAt =
          ctx->timeProvider->getSyncedTimestamp() + (expiresIn * 1000);
    } else {
      CSPOT_LOG(error,
                "Failed to fetch access token: HTTP %d, %u bytes, response %d, "
                "error %d",
                status, static_cast<unsigned>(responseBytes.size()),
                static_cast<int>(loginResponse.which_response),
                loginResponse.which_response == LoginResponse_error_tag
                    ? static_cast<int>(loginResponse.response.error)
                    : -1);
    }

    // Free up allocated memory for response
    pb_release(LoginResponse_fields, &loginResponse);

    retryCount--;
  } while (retryCount >= 0 && !success);

  if (!success) {
    retryAt = ctx->timeProvider->getSyncedTimestamp() + RETRY_DELAY_MS;
  }

  keyPending = false;
}
