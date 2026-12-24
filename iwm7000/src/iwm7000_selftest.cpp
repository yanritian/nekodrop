// SPDX-License-Identifier: GPL-2.0-only
// Offline self-test for 7000-series firmware TLV parsing, SHA-256, and wire structs.
#include <cstdio>
#include <cstring>
#include <string>

#include "iwm7000_fw.h"
#include "iwm7000reg.h"

int main(int argc, char **argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: iwm7000_selftest --fw-dir DIR\n");
    return 2;
  }
  std::string dir = argv[argc - 1];
  while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();

  /* SHA-256 known-answer test ("abc") */
  static constexpr char kAbc[] = "abc";
  const std::string sha = iwm7000_sha256_hex(reinterpret_cast<const uint8_t *>(kAbc), 3);
  if (sha != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") {
    std::fprintf(stderr, "SHA-256 self-test failed: %s\n", sha.c_str());
    return 1;
  }

  struct Case { const char *file; const char *sha; uint32_t phy_sku; };
  const Case cases[] = {
      {"iwlwifi-3168-29.ucode", kIwm7000Sha3168, 0x00110018u},
      {"iwlwifi-7265D-29.ucode", kIwm7000Sha7265D, 0x00330018u},
  };
  for (const auto &c : cases) {
    Iwm7000FwImage img;
    std::string err;
    const std::string path = dir + "\\" + c.file;
    if (!iwm7000_load_firmware_file(path, c.sha, img, err)) {
      std::fprintf(stderr, "FAIL %s: %s\n", c.file, err.c_str());
      return 1;
    }
    if (img.api_ver != 29 || img.phy_config != c.phy_sku || img.paging_mem_size != 0 ||
        !img.has_capa(IWM_UCODE_TLV_CAPA_DQA_SUPPORT) ||
        img.has_api(IWM_UCODE_TLV_API_STA_TYPE) || img.init.size() < 3 || img.regular.size() < 3) {
      std::fprintf(stderr, "FAIL %s: unexpected TLV parse\n", c.file);
      return 1;
    }
    std::printf("OK %s: API=%u PHY_SKU=0x%08X pages=%u DQA=%u STA_TYPE=%u SHA=%s\n",
                c.file, img.api_ver, img.phy_config, img.paging_mem_size,
                unsigned(img.has_capa(IWM_UCODE_TLV_CAPA_DQA_SUPPORT)),
                unsigned(img.has_api(IWM_UCODE_TLV_API_STA_TYPE)), img.sha256_hex.c_str());
  }
  std::printf("struct sizes: tfd=%zu add_sta_v7=%zu phy_ctxt_v1=%zu binding_v1=%zu rx_phy=%zu tx_cmd=%zu\n",
              sizeof(iwm_tfd), sizeof(iwm_add_sta_cmd_v7), sizeof(iwm_phy_context_cmd_v1),
              sizeof(iwm_binding_cmd_v1), sizeof(iwl_rx_phy_info), sizeof(iwm_tx_cmd));
  return 0;
}
