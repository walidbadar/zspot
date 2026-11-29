/*
 * Copyright (c) 2020-2024 Filip Krzywda (feelfreelinux) and cspot contributors
 * Copyright (c) 2026 Muhammad Waleed Badar (Zephyr port)
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "core/LoginBlob.h"

#include <stdio.h>  // for snprintf
#include <functional>
#include <stdexcept>

#include "core/ConstantParameters.h"     // for brandName, cspot, protoc...
#include "port/json.h"
#include "port/log.h"
#include "protobuf/authentication.pb.h"  // for AuthenticationType_AUTHE...

ZSPOT_LOG_MODULE_DECLARE();

using namespace cspot;

LoginBlob::LoginBlob(std::string name) {
  char hash[32];
  snprintf(hash, sizeof(hash), "%016zu", std::hash<std::string>{}(name));
  // base is 142137fd329622137a14901634264e6f332e2411
  this->deviceId = std::string("142137fd329622137a149016") + std::string(hash);
  this->crypto = std::make_unique<zspot::Crypto>();
  this->name = name;

  this->crypto->dhInit();
}

std::vector<uint8_t> LoginBlob::decodeBlob(
    const std::vector<uint8_t>& blob, const std::vector<uint8_t>& sharedKey) {
  if (blob.size() < 16 + 20) {
    throw std::runtime_error("Zeroconf blob too short");
  }

  // 0:16 - iv; 17:-20 - blob; -20:0 - checksum
  auto iv = std::vector<uint8_t>(blob.begin(), blob.begin() + 16);
  auto encrypted = std::vector<uint8_t>(blob.begin() + 16, blob.end() - 20);
  auto checksum = std::vector<uint8_t>(blob.end() - 20, blob.end());

  // baseKey = sha1(sharedKey) 0:16
  crypto->sha1Init();

  crypto->sha1Update(sharedKey);
  auto baseKey = crypto->sha1FinalBytes();
  baseKey = std::vector<uint8_t>(baseKey.begin(), baseKey.begin() + 16);

  auto checksumMessage = std::string("checksum");
  auto checksumKey = crypto->sha1HMAC(
      baseKey,
      std::vector<uint8_t>(checksumMessage.begin(), checksumMessage.end()));

  auto encryptionMessage = std::string("encryption");
  auto encryptionKey = crypto->sha1HMAC(
      baseKey,
      std::vector<uint8_t>(encryptionMessage.begin(), encryptionMessage.end()));

  auto mac = crypto->sha1HMAC(checksumKey, encrypted);

  // Check checksum
  if (mac != checksum) {
    CSPOT_LOG(error, "Mac doesn't match!");
    throw std::runtime_error("Zeroconf blob checksum mismatch");
  }

  encryptionKey =
      std::vector<uint8_t>(encryptionKey.begin(), encryptionKey.begin() + 16);
  crypto->aesCTRXcrypt(encryptionKey, iv, encrypted.data(), encrypted.size());

  return encrypted;
}

// A number of one byte, or of two when the top bit of the first is set. The
// blob comes from whoever is on the network, so the bytes are checked to be
// there before they are read.
uint32_t LoginBlob::readBlobInt(const std::vector<uint8_t>& data) {
  const size_t pos = static_cast<size_t>(blobSkipPosition);

  if (pos >= data.size()) {
    throw std::runtime_error("Zeroconf blob truncated");
  }
  auto lo = data[pos];
  if ((int)(lo & 0x80) == 0) {
    this->blobSkipPosition += 1;
    return lo;
  }

  if (pos + 1 >= data.size()) {
    throw std::runtime_error("Zeroconf blob truncated");
  }
  auto hi = data[pos + 1];
  this->blobSkipPosition += 2;

  return (uint32_t)((lo & 0x7f) | (hi << 7));
}

std::vector<uint8_t> LoginBlob::decodeBlobSecondary(
    const std::vector<uint8_t>& blob, const std::string& username,
    const std::string& deviceId) {
  auto encryptedString = std::string(blob.begin(), blob.end());
  auto blobData = crypto->base64Decode(encryptedString);

  crypto->sha1Init();
  crypto->sha1Update(std::vector<uint8_t>(deviceId.begin(), deviceId.end()));
  auto secret = crypto->sha1FinalBytes();
  auto pkBaseKey = crypto->pbkdf2HmacSha1(
      secret, std::vector<uint8_t>(username.begin(), username.end()), 256, 20);

  crypto->sha1Init();
  crypto->sha1Update(pkBaseKey);
  auto key = std::vector<uint8_t>({0x00, 0x00, 0x00, 0x14});  // len of base key
  auto baseKeyHashed = crypto->sha1FinalBytes();
  key.insert(key.begin(), baseKeyHashed.begin(), baseKeyHashed.end());

  crypto->aesECBdecrypt(key, blobData);

  auto l = blobData.size();

  for (size_t i = 0; i + 16 < l; i++) {
    blobData[l - i - 1] ^= blobData[l - i - 17];
  }

  return blobData;
}

void LoginBlob::loadZeroconf(const std::vector<uint8_t>& blob,
                             const std::vector<uint8_t>& sharedKey,
                             const std::string& deviceId,
                             const std::string& username) {

  auto partDecoded = this->decodeBlob(blob, sharedKey);
  auto loginData = this->decodeBlobSecondary(partDecoded, username, deviceId);

  // Parse blob
  blobSkipPosition = 1;
  blobSkipPosition += readBlobInt(loginData);
  blobSkipPosition += 1;
  this->authType = readBlobInt(loginData);
  blobSkipPosition += 1;
  auto authSize = readBlobInt(loginData);
  if (blobSkipPosition + authSize > loginData.size()) {
    throw std::runtime_error("Zeroconf blob truncated");
  }
  this->username = username;
  this->authData =
      std::vector<uint8_t>(loginData.begin() + blobSkipPosition,
                           loginData.begin() + blobSkipPosition + authSize);
}

void LoginBlob::loadUserPass(const std::string& username,
                             const std::string& password) {
  this->username = username;
  this->authData = std::vector<uint8_t>(password.begin(), password.end());
  this->authType =
      static_cast<uint32_t>(AuthenticationType_AUTHENTICATION_USER_PASS);
}

void LoginBlob::loadJson(const std::string& json) {
  zspot::json::Credentials credentials;
  if (!zspot::json::parseCredentials(json, credentials)) {
    throw std::runtime_error("Invalid credentials json");
  }
  this->authType = credentials.auth_type;
  this->username = credentials.username;
  this->authData = crypto->base64Decode(credentials.auth_data);
}

std::string LoginBlob::toJson() {
  zspot::json::Credentials credentials;
  credentials.auth_data = crypto->base64Encode(authData);
  credentials.auth_type = this->authType;
  credentials.username = this->username;
  return zspot::json::encodeCredentials(credentials);
}

void LoginBlob::loadZeroconfQuery(
    std::map<std::string, std::string>& queryParams) {
  // Get all urlencoded params
  auto username = queryParams["userName"];
  auto blobString = queryParams["blob"];
  auto clientKeyString = queryParams["clientKey"];

  if (username.empty() || blobString.empty() || clientKeyString.empty()) {
    throw std::runtime_error("Missing zeroconf parameters");
  }

  // client key and bytes are urlencoded
  auto clientKeyBytes = crypto->base64Decode(clientKeyString);
  auto blobBytes = crypto->base64Decode(blobString);

  // Generated secret based on earlier generated DH
  auto secretKey = crypto->dhCalculateShared(clientKeyBytes);

  this->loadZeroconf(blobBytes, secretKey, deviceId, username);
}

std::string LoginBlob::buildZeroconfInfo() {
  zspot::json::ZeroconfInfo info;
  info.version = cspot::protocolVersion;
  info.library_version = cspot::swVersion;
  info.brand_display_name = cspot::brandName;
  info.model_display_name = name;
  info.availability = this->username;
  info.device_id = deviceId;
  info.remote_name = name;
  info.public_key = crypto->base64Encode(crypto->publicKey);
  return zspot::json::encodeZeroconfInfo(info);
}

const std::string& LoginBlob::getDeviceId() {
  return this->deviceId;
}
const std::string& LoginBlob::getDeviceName() {
  return this->name;
}
const std::string& LoginBlob::getUserName() {
  return this->username;
}
