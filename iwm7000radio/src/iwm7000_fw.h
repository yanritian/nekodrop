// SPDX-License-Identifier: GPL-2.0-only
// Intel 7000-series (iwlwifi-3168-29 / iwlwifi-7265D-29) TLV firmware parser.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct Iwm7000FwSect {
  uint32_t devoff = 0;
  const uint8_t *data = nullptr;
  uint32_t len = 0;
};

struct Iwm7000FwImage {
  std::vector<uint8_t> raw;
  std::string version_str;
  uint32_t api_ver = 0;
  uint32_t build = 0;
  uint32_t phy_config = 0;
  uint32_t paging_mem_size = 0;
  uint32_t tlv_flags = 0;
  uint32_t num_cpu = 1;

  std::vector<Iwm7000FwSect> regular;
  std::vector<Iwm7000FwSect> init;

  uint32_t calib_flow[2]{};
  uint32_t calib_event[2]{};

  std::array<uint32_t, 4> api_bits{};
  std::array<uint32_t, 4> capa_bits{};
  std::string sha256_hex;

  bool has_api(unsigned bit) const {
    return (bit < 128) && ((api_bits[bit / 32] & (1u << (bit % 32))) != 0);
  }
  bool has_capa(unsigned bit) const {
    return (bit < 128) && ((capa_bits[bit / 32] & (1u << (bit % 32))) != 0);
  }
};

/* Expected SHA-256 of the pinned linux-firmware files (fetch-deps.ps1 -Iwm7000Only). */
extern const char *const kIwm7000Sha3168;
extern const char *const kIwm7000Sha7265D;

std::string iwm7000_sha256_hex(const uint8_t *data, size_t len);

/* Verify SHA-256 when expected_sha is non-empty. Returns false on mismatch. */
bool iwm7000_load_firmware_file(const std::string &path, const std::string &expected_sha,
                                Iwm7000FwImage &out, std::string &error);
