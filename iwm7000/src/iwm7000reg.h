// SPDX-License-Identifier: GPL-2.0-only
// Intel 7000-series (Wireless-AC 3168 / 7265D, PCI 8086:24FB, API 29)
// CSR, PRPH/APMG, legacy FH DMA, SCD, and MVM wire definitions.
// Derived from Linux iwlwifi v5.15 (iwl-csr.h, iwl-prph.h, iwl-fh.h, iwl-scd.h,
// fw/api/*) and OpenBSD if_iwmreg.h / if_iwm.c.
#pragma once

#include <cstddef>
#include <cstdint>

static inline uint16_t htole16(uint16_t v) { return v; }
static inline uint32_t htole32(uint32_t v) { return v; }
static inline uint64_t htole64(uint64_t v) { return v; }
static inline uint16_t le16toh(uint16_t v) { return v; }
static inline uint32_t le32toh(uint32_t v) { return v; }
static inline uint64_t le64toh(uint64_t v) { return v; }
static inline uint8_t iwm_get_dma_hi_addr(uint64_t pa) {
  return static_cast<uint8_t>((pa >> 32) & 0xFu);
}

/* ---- CSR Registers (BAR0 direct, BAR0 = 0x2000 on 3168) ---- */
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG        = 0x000;
constexpr uint32_t IWM_CSR_INT_COALESCING          = 0x004;
constexpr uint32_t IWM_CSR_INT_PERIODIC_REG        = 0x005;
constexpr uint32_t IWM_CSR_INT                     = 0x008;
constexpr uint32_t IWM_CSR_INT_MASK                = 0x00C;
constexpr uint32_t IWM_CSR_FH_INT_STATUS           = 0x010;
constexpr uint32_t IWM_CSR_GPIO_IN                 = 0x018;
constexpr uint32_t IWM_CSR_RESET                   = 0x020;
constexpr uint32_t IWM_CSR_GP_CNTRL                = 0x024;
constexpr uint32_t IWM_CSR_HW_REV                  = 0x028;
constexpr uint32_t IWM_CSR_GIO_REG                 = 0x03C;
constexpr uint32_t IWM_CSR_MBOX_SET_REG            = 0x088;
constexpr uint32_t IWM_CSR_HW_RF_ID                = 0x09C;
constexpr uint32_t IWM_CSR_MAC_SHADOW_REG_CTRL     = 0x0A8;
constexpr uint32_t IWM_CSR_GIO_CHICKEN_BITS        = 0x100;
constexpr uint32_t IWM_CSR_ANA_PLL_CFG             = 0x20C;
constexpr uint32_t IWM_CSR_DBG_HPET_MEM_REG        = 0x240;
constexpr uint32_t IWM_CSR_DBG_LINK_PWR_MGMT_REG   = 0x250;

constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_MSK_MAC_DASH       = 0x00000003u;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_MSK_MAC_STEP       = 0x0000000Cu;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_MSK_PHY_TYPE       = 0x00000C00u;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_MSK_PHY_DASH       = 0x00003000u;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_MSK_PHY_STEP       = 0x0000C000u;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_POS_MAC_DASH       = 0;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_POS_MAC_STEP       = 2;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_POS_PHY_TYPE       = 10;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_POS_PHY_DASH       = 12;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_POS_PHY_STEP       = 14;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_BIT_MAC_SI         = 0x00000100u;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_BIT_RADIO_SI       = 0x00000200u;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_BIT_HAP_WAKE_L1A   = 0x00080000u;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY      = 0x00400000u;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_PREPARE            = 0x08000000u;
constexpr uint32_t IWM_CSR_HW_IF_CONFIG_REG_ENABLE_PME         = 0x10000000u;
constexpr uint32_t IWM_CSR_MBOX_SET_REG_OS_ALIVE               = 0x20;

constexpr uint32_t IWM_CSR_RESET_REG_FLAG_SW_RESET             = 0x00000080u;
constexpr uint32_t IWM_CSR_RESET_REG_FLAG_MASTER_DISABLED      = 0x00000100u;
constexpr uint32_t IWM_CSR_RESET_REG_FLAG_STOP_MASTER          = 0x00000200u;
constexpr uint32_t IWM_CSR_RESET_LINK_PWR_MGMT_DISABLED        = 0x80000000u;

constexpr uint32_t IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY   = 0x00000001u;
constexpr uint32_t IWM_CSR_GP_CNTRL_REG_FLAG_INIT_DONE         = 0x00000004u;
constexpr uint32_t IWM_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ    = 0x00000008u;
constexpr uint32_t IWM_CSR_GP_CNTRL_REG_FLAG_GOING_TO_SLEEP    = 0x00000010u;
constexpr uint32_t IWM_CSR_GP_CNTRL_REG_VAL_MAC_ACCESS_EN      = 0x00000001u;
constexpr uint32_t IWM_CSR_GP_CNTRL_REG_FLAG_HW_RF_KILL_SW     = 0x08000000u;

constexpr uint32_t IWM_CSR_GIO_REG_VAL_L0S_DISABLED            = 0x00000002u;
constexpr uint32_t IWM_CSR_GIO_CHICKEN_BITS_REG_BIT_DIS_L0S_EXIT_TIMER = 0x20000000u;
constexpr uint32_t IWM_CSR_GIO_CHICKEN_BITS_REG_BIT_L1A_NO_L0S_RX = 0x00800000u;
constexpr uint32_t IWM_CSR_DBG_HPET_MEM_REG_VAL                = 0xFFFF0000u;
constexpr uint8_t  IWM_HOST_INT_TIMEOUT_DEF                    = 0x40;

constexpr uint32_t IWM_CSR_INT_BIT_FH_RX                       = 1u << 31;
constexpr uint32_t IWM_CSR_INT_BIT_HW_ERR                      = 1u << 29;
constexpr uint32_t IWM_CSR_INT_BIT_RX_PERIODIC                 = 1u << 28;
constexpr uint32_t IWM_CSR_INT_BIT_FH_TX                       = 1u << 27;
constexpr uint32_t IWM_CSR_INT_BIT_SCD                         = 1u << 26;
constexpr uint32_t IWM_CSR_INT_BIT_SW_ERR                      = 1u << 25;
constexpr uint32_t IWM_CSR_INT_BIT_RF_KILL                     = 1u << 7;
constexpr uint32_t IWM_CSR_INT_BIT_CT_KILL                     = 1u << 6;
constexpr uint32_t IWM_CSR_INT_BIT_SW_RX                       = 1u << 3;
constexpr uint32_t IWM_CSR_INT_BIT_WAKEUP                      = 1u << 1;
constexpr uint32_t IWM_CSR_INT_BIT_ALIVE                       = 1u << 0;

constexpr uint32_t IWM_CSR_FH_INT_BIT_ERR                      = 1u << 31;
constexpr uint32_t IWM_CSR_FH_INT_BIT_HI_PRIOR                 = 1u << 30;
constexpr uint32_t IWM_CSR_FH_INT_BIT_RX_CHNL1                 = 1u << 17;
constexpr uint32_t IWM_CSR_FH_INT_BIT_RX_CHNL0                 = 1u << 16;
constexpr uint32_t IWM_CSR_FH_INT_BIT_TX_CHNL1                 = 1u << 1;
constexpr uint32_t IWM_CSR_FH_INT_BIT_TX_CHNL0                 = 1u << 0;
constexpr uint32_t IWM_CSR_FH_INT_RX_MASK =
    IWM_CSR_FH_INT_BIT_HI_PRIOR | IWM_CSR_FH_INT_BIT_RX_CHNL1 | IWM_CSR_FH_INT_BIT_RX_CHNL0;
constexpr uint32_t IWM_CSR_FH_INT_TX_MASK =
    IWM_CSR_FH_INT_BIT_TX_CHNL1 | IWM_CSR_FH_INT_BIT_TX_CHNL0;
constexpr uint32_t IWM_CSR_INI_SET_MASK =
    IWM_CSR_INT_BIT_FH_RX | IWM_CSR_INT_BIT_HW_ERR | IWM_CSR_INT_BIT_FH_TX |
    IWM_CSR_INT_BIT_SW_ERR | IWM_CSR_INT_BIT_RF_KILL | IWM_CSR_INT_BIT_SW_RX |
    IWM_CSR_INT_BIT_WAKEUP | IWM_CSR_INT_BIT_ALIVE | IWM_CSR_INT_BIT_RX_PERIODIC;

static inline uint32_t iwm_hw_rev_step(uint32_t v) { return (v & 0xCu) >> 2; }
static inline uint32_t iwm_hw_rev_dash(uint32_t v) { return v & 0x3u; }

/* ---- HBUS (PRPH / SRAM indirect access) ---- */
constexpr uint32_t IWM_HBUS_BASE             = 0x400;
constexpr uint32_t IWM_HBUS_TARG_MEM_RADDR   = IWM_HBUS_BASE + 0x00C;
constexpr uint32_t IWM_HBUS_TARG_MEM_WADDR   = IWM_HBUS_BASE + 0x010;
constexpr uint32_t IWM_HBUS_TARG_MEM_WDAT    = IWM_HBUS_BASE + 0x018;
constexpr uint32_t IWM_HBUS_TARG_MEM_RDAT    = IWM_HBUS_BASE + 0x01C;
constexpr uint32_t IWM_HBUS_TARG_PRPH_WADDR  = IWM_HBUS_BASE + 0x044;
constexpr uint32_t IWM_HBUS_TARG_PRPH_RADDR  = IWM_HBUS_BASE + 0x048;
constexpr uint32_t IWM_HBUS_TARG_PRPH_WDAT   = IWM_HBUS_BASE + 0x04C;
constexpr uint32_t IWM_HBUS_TARG_PRPH_RDAT   = IWM_HBUS_BASE + 0x050;
constexpr uint32_t IWM_HBUS_TARG_WRPTR       = IWM_HBUS_BASE + 0x060;

/* ---- APMG / WFPM / LMPM PRPH (7000-specific power management) ---- */
constexpr uint32_t IWM_APMG_BASE                       = 0x3000;
constexpr uint32_t IWM_APMG_CLK_EN_REG                 = IWM_APMG_BASE + 0x004;
constexpr uint32_t IWM_APMG_CLK_DIS_REG                = IWM_APMG_BASE + 0x008;
constexpr uint32_t IWM_APMG_PS_CTRL_REG                = IWM_APMG_BASE + 0x00C;
constexpr uint32_t IWM_APMG_PCIDEV_STT_REG             = IWM_APMG_BASE + 0x010;
constexpr uint32_t IWM_APMG_RTC_INT_STT_REG            = IWM_APMG_BASE + 0x01C;
constexpr uint32_t IWM_APMG_CLK_VAL_DMA_CLK_RQT        = 0x00000200u;
constexpr uint32_t IWM_APMG_PS_CTRL_MSK_PWR_SRC        = 0x03000000u;
constexpr uint32_t IWM_APMG_PS_CTRL_VAL_PWR_SRC_VMAIN  = 0x00000000u;
constexpr uint32_t IWM_APMG_PS_CTRL_EARLY_PWR_OFF_RESET_DIS = 0x00400000u;
constexpr uint32_t IWM_APMG_PCIDEV_STT_VAL_L1_ACT_DIS  = 0x00000800u;
constexpr uint32_t IWM_APMG_PCIDEV_STT_VAL_WAKE_ME     = 0x00004000u;
constexpr uint32_t IWM_APMG_RTC_INT_STT_RFKILL         = 0x10000000u;

constexpr uint32_t IWM_WFPM_CTRL_REG                   = 0xA03030;
constexpr uint32_t IWM_WFMP_MAC_ADDR_0                 = 0xA03080;
constexpr uint32_t IWM_WFMP_MAC_ADDR_1                 = 0xA03084;
constexpr uint32_t IWM_UREG_CHICK                      = 0xA05C00;
constexpr uint32_t IWM_UREG_CHICK_MSI_ENABLE           = 1u << 24;
constexpr uint32_t IWM_LMPM_CHICK                      = 0xA01FF8;
constexpr uint32_t IWM_LMPM_CHICK_EXTENDED_ADDR_SPACE  = 0x01u;
constexpr uint32_t IWM_FW_MEM_EXTENDED_START           = 0x40000;
constexpr uint32_t IWM_FW_MEM_EXTENDED_END             = 0x57FFF;
constexpr uint32_t IWM_LMPM_SECURE_CPU2_HDR_MEM_SPACE  = 0x420400;

/* ---- Legacy Flow Handler (FH) DMA registers (BAR0 direct) ---- */
constexpr uint32_t IWM_FH_MEM_LOWER_BOUND              = 0x1000;
constexpr uint32_t IWM_FH_TFDIB_LOWER_BOUND            = IWM_FH_MEM_LOWER_BOUND + 0x900;
constexpr uint32_t IWM_FH_KW_MEM_ADDR_REG              = IWM_FH_MEM_LOWER_BOUND + 0x97C;
constexpr uint32_t IWM_FH_MEM_RSCSR_LOWER_BOUND        = IWM_FH_MEM_LOWER_BOUND + 0xBC0;
constexpr uint32_t IWM_FH_MEM_RCSR_LOWER_BOUND         = IWM_FH_MEM_LOWER_BOUND + 0xC00;
constexpr uint32_t IWM_FH_MEM_RSSR_LOWER_BOUND         = IWM_FH_MEM_LOWER_BOUND + 0xC40;
constexpr uint32_t IWM_FH_MEM_CBBC_0_15_LOWER_BOUND    = IWM_FH_MEM_LOWER_BOUND + 0x9D0;
constexpr uint32_t IWM_FH_MEM_CBBC_16_19_LOWER_BOUND   = IWM_FH_MEM_LOWER_BOUND + 0xBF0;
constexpr uint32_t IWM_FH_MEM_CBBC_20_31_LOWER_BOUND   = IWM_FH_MEM_LOWER_BOUND + 0xB20;
constexpr uint32_t IWM_FH_TCSR_LOWER_BOUND             = IWM_FH_MEM_LOWER_BOUND + 0xD00;
constexpr uint32_t IWM_FH_TSSR_LOWER_BOUND             = IWM_FH_MEM_LOWER_BOUND + 0xEA0;
constexpr uint32_t IWM_FH_TSSR_TX_STATUS_REG           = IWM_FH_TSSR_LOWER_BOUND + 0x010;
constexpr uint32_t IWM_FH_SRVC_LOWER_BOUND             = IWM_FH_MEM_LOWER_BOUND + 0x9C8;
constexpr uint32_t IWM_FH_TX_CHICKEN_BITS_REG          = IWM_FH_MEM_LOWER_BOUND + 0xE98;

/* Legacy RX (channel 0) */
constexpr uint32_t IWM_FH_RSCSR_CHNL0_STTS_WPTR_REG    = IWM_FH_MEM_RSCSR_LOWER_BOUND + 0x000; /* 0x1BC0 */
constexpr uint32_t IWM_FH_RSCSR_CHNL0_RBDCB_BASE_REG   = IWM_FH_MEM_RSCSR_LOWER_BOUND + 0x004; /* 0x1BC4 */
constexpr uint32_t IWM_FH_RSCSR_CHNL0_RBDCB_WPTR_REG   = IWM_FH_MEM_RSCSR_LOWER_BOUND + 0x008; /* 0x1BC8 */
constexpr uint32_t IWM_FH_RSCSR_CHNL0_WPTR             = IWM_FH_RSCSR_CHNL0_RBDCB_WPTR_REG;
constexpr uint32_t IWM_FH_RSCSR_CHNL0_RDPTR            = IWM_FH_MEM_RSCSR_LOWER_BOUND + 0x00C; /* 0x1BCC */
constexpr uint32_t IWM_FH_MEM_RCSR_CHNL0_CONFIG_REG    = IWM_FH_MEM_RCSR_LOWER_BOUND + 0x000;  /* 0x1C00 */
constexpr uint32_t IWM_FH_MEM_RCSR_CHNL0_RBDCB_WPTR    = IWM_FH_MEM_RCSR_LOWER_BOUND + 0x008;  /* 0x1C08 */
constexpr uint32_t IWM_FH_MEM_RCSR_CHNL0_FLUSH_RB_REQ  = IWM_FH_MEM_RCSR_LOWER_BOUND + 0x010;  /* 0x1C10 */
constexpr uint32_t IWM_FH_MEM_RSSR_RX_STATUS_REG       = IWM_FH_MEM_RSSR_LOWER_BOUND + 0x004;  /* 0x1C44 */
constexpr uint32_t IWM_FH_MEM_RSSR_RX_ENABLE_ERR_IRQ   = IWM_FH_MEM_RSSR_LOWER_BOUND + 0x008;
constexpr uint32_t IWM_FH_RSSR_CHNL0_RX_STATUS_CHNL_IDLE = 0x01000000u;

constexpr uint32_t IWM_FH_RCSR_RX_CONFIG_CHNL_EN_ENABLE_VAL        = 0x80000000u;
constexpr uint32_t IWM_FH_RCSR_CHNL0_RX_IGNORE_RXF_EMPTY           = 0x00000004u;
constexpr uint32_t IWM_FH_RCSR_CHNL0_RX_CONFIG_IRQ_DEST_INT_HOST_VAL = 0x00001000u;
constexpr uint32_t IWM_FH_RCSR_RX_CONFIG_REG_VAL_RB_SIZE_4K        = 0x00000000u;
constexpr uint32_t IWM_FH_RCSR_RX_CONFIG_RBDCB_SIZE_POS            = 20;
constexpr uint32_t IWM_FH_RCSR_RX_CONFIG_REG_IRQ_RBTH_POS          = 4;
constexpr uint32_t IWM_RX_RB_TIMEOUT                               = 0x11;
constexpr uint32_t IWM_RX_QUEUE_SIZE_LOG                           = 8;
constexpr uint32_t IWM_RX_QUEUE_SIZE                               = 1u << IWM_RX_QUEUE_SIZE_LOG;

static inline uint32_t IWM_FH_TFDIB_CTRL0_REG(uint32_t ch) { return IWM_FH_TFDIB_LOWER_BOUND + 8 * ch; }
static inline uint32_t IWM_FH_TFDIB_CTRL1_REG(uint32_t ch) { return IWM_FH_TFDIB_LOWER_BOUND + 8 * ch + 4; }
static inline uint32_t IWM_FH_SRVC_CHNL_SRAM_ADDR_REG(uint32_t ch) { return IWM_FH_SRVC_LOWER_BOUND + (ch - 9) * 4; }
static inline uint32_t IWM_FH_TCSR_CHNL_TX_CONFIG_REG(uint32_t ch) { return IWM_FH_TCSR_LOWER_BOUND + 0x20 * ch; }
static inline uint32_t IWM_FH_TCSR_CHNL_TX_BUF_STS_REG(uint32_t ch) { return IWM_FH_TCSR_LOWER_BOUND + 0x20 * ch + 8; }
static inline uint32_t IWM_FH_TSSR_TX_STATUS_REG_MSK_CHNL_IDLE(uint32_t ch) { return (1u << ch) << 16; }
static inline uint32_t IWM_FH_MEM_CBBC_QUEUE(uint32_t q) {
  if (q < 16) return IWM_FH_MEM_CBBC_0_15_LOWER_BOUND + 4 * q;
  if (q < 20) return IWM_FH_MEM_CBBC_16_19_LOWER_BOUND + 4 * (q - 16);
  return IWM_FH_MEM_CBBC_20_31_LOWER_BOUND + 4 * (q - 20);
}

constexpr uint32_t IWM_FH_MEM_TFDIB_REG1_ADDR_BITSHIFT = 28;
constexpr uint32_t IWM_FH_MEM_TB_MAX_LENGTH            = 0x00020000u;
constexpr uint32_t IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CREDIT_DISABLE = 0x00000000u;
constexpr uint32_t IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CREDIT_ENABLE  = 0x00000008u;
constexpr uint32_t IWM_FH_TCSR_TX_CONFIG_REG_VAL_CIRQ_HOST_ENDTFD   = 0x00100000u;
constexpr uint32_t IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_PAUSE     = 0x00000000u;
constexpr uint32_t IWM_FH_TCSR_TX_CONFIG_REG_VAL_DMA_CHNL_ENABLE    = 0x80000000u;
constexpr uint32_t IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_VAL_TFDB_VALID   = 0x00000003u;
constexpr uint32_t IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_POS_TB_NUM       = 20;
constexpr uint32_t IWM_FH_TCSR_CHNL_TX_BUF_STS_REG_POS_TB_IDX       = 12;
constexpr uint32_t IWM_FH_TX_CHICKEN_BITS_SCD_AUTO_RETRY_EN         = 0x00000002u;
constexpr uint32_t IWM_FH_TCSR_CHNL_NUM = 8;
constexpr uint32_t IWM_FH_SRVC_CHNL     = 9;

/* ---- TX Scheduler (SCD, PRPH) ---- */
constexpr uint32_t IWM_SCD_BASE                         = 0xA02C00;
constexpr uint32_t IWM_SCD_SRAM_BASE_ADDR               = IWM_SCD_BASE + 0x000;
constexpr uint32_t IWM_SCD_DRAM_BASE_ADDR               = IWM_SCD_BASE + 0x008;
constexpr uint32_t IWM_SCD_TXFACT                       = IWM_SCD_BASE + 0x010;
constexpr uint32_t IWM_SCD_GP_CTRL                      = IWM_SCD_BASE + 0x1A8;
constexpr uint32_t IWM_SCD_CHAINEXT_EN                  = IWM_SCD_BASE + 0x244;
constexpr uint32_t IWM_SCD_AGGR_SEL                     = IWM_SCD_BASE + 0x248;
constexpr uint32_t IWM_SCD_EN_CTRL                      = IWM_SCD_BASE + 0x254;
constexpr uint32_t IWM_SCD_GP_CTRL_ENABLE_31_QUEUES     = 1u << 0;
constexpr uint32_t IWM_SCD_GP_CTRL_AUTO_ACTIVE_MODE     = 1u << 18;
constexpr uint32_t IWM_SCD_CONTEXT_MEM_LOWER_BOUND      = 0x600;
constexpr uint32_t IWM_SCD_TRANS_TBL_MEM_UPPER_BOUND    = 0x808;
constexpr uint32_t IWM_SCD_QUEUE_STTS_REG_POS_TXF       = 0;
constexpr uint32_t IWM_SCD_QUEUE_STTS_REG_POS_ACTIVE    = 3;
constexpr uint32_t IWM_SCD_QUEUE_STTS_REG_POS_WSL       = 4;
constexpr uint32_t IWM_SCD_QUEUE_STTS_REG_POS_SCD_ACT_EN = 19;
constexpr uint32_t IWM_SCD_QUEUE_STTS_REG_MSK           = 0x017F0000u;
constexpr uint32_t IWM_SCD_QUEUE_CTX_REG2_WIN_SIZE_POS  = 0;
constexpr uint32_t IWM_SCD_QUEUE_CTX_REG2_WIN_SIZE_MSK  = 0x0000007Fu;
constexpr uint32_t IWM_SCD_QUEUE_CTX_REG2_FRAME_LIMIT_POS = 16;
constexpr uint32_t IWM_SCD_QUEUE_CTX_REG2_FRAME_LIMIT_MSK = 0x007F0000u;
constexpr uint32_t IWM_FRAME_LIMIT                      = 64;

static inline uint32_t IWM_SCD_CONTEXT_QUEUE_OFFSET(uint32_t q) { return IWM_SCD_CONTEXT_MEM_LOWER_BOUND + q * 8; }
static inline uint32_t IWM_SCD_QUEUE_WRPTR(uint32_t q) { return (q < 20) ? (IWM_SCD_BASE + 0x18 + q * 4) : (IWM_SCD_BASE + 0x284 + (q - 20) * 4); }
static inline uint32_t IWM_SCD_QUEUE_RDPTR(uint32_t q) { return (q < 20) ? (IWM_SCD_BASE + 0x68 + q * 4) : (IWM_SCD_BASE + 0x2B4 + q * 4); }
static inline uint32_t IWM_SCD_QUEUE_STATUS_BITS(uint32_t q) { return (q < 20) ? (IWM_SCD_BASE + 0x10C + q * 4) : (IWM_SCD_BASE + 0x334 + q * 4); }

/* ---- Ring / Queue Constants ---- */
constexpr unsigned IWM_NUM_OF_TBS                = 20;
constexpr unsigned IWM_TX_RING_COUNT             = 256;
constexpr unsigned IWM_TFD_QUEUE_SIZE_MAX        = 256;
constexpr unsigned IWM_TFD_QUEUE_SIZE_BC_DUP     = 64;
constexpr unsigned IWM_TFD_QUEUE_BC_SIZE         = IWM_TFD_QUEUE_SIZE_MAX + IWM_TFD_QUEUE_SIZE_BC_DUP;
constexpr unsigned IWM_RX_MQ_RING_COUNT          = IWM_RX_QUEUE_SIZE; /* legacy ring: 256 RBs */
constexpr unsigned IWM_RBUF_SIZE                 = 4096;
constexpr unsigned IWM_MAX_QUEUES                = 31;
constexpr unsigned IWM_DEF_CMD_PAYLOAD_SIZE      = 320;

constexpr uint8_t  IWM_DQA_CMD_QUEUE             = 0;
constexpr uint8_t  IWM_DQA_AUX_QUEUE             = 1;
constexpr uint8_t  IWM_DQA_INJECT_MONITOR_QUEUE  = 2;
constexpr uint8_t  IWM_DQA_MIN_DATA_QUEUE        = 10;
/* 7000 DQA firmware reserves queues 10..17 for TID 0..7 A-MPDU aggregation
 * (Linux iwlwifi / ForbiddenItlwm IWM_FIRST_AGG_TX_QUEUE). */
constexpr uint8_t  IWM_AGG_TX_QUEUE              = IWM_DQA_MIN_DATA_QUEUE;
constexpr uint8_t  IWM_CMD_QUEUE_LEGACY          = 9;
constexpr uint8_t  IWM_AUX_QUEUE_LEGACY          = 15;

constexpr uint8_t  IWM_TX_FIFO_BK                = 0;
constexpr uint8_t  IWM_TX_FIFO_BE                = 1;
constexpr uint8_t  IWM_TX_FIFO_VI                = 2;
constexpr uint8_t  IWM_TX_FIFO_VO                = 3;
constexpr uint8_t  IWM_TX_FIFO_MCAST             = 5;
constexpr uint8_t  IWM_TX_FIFO_CMD               = 7;

constexpr uint8_t  IWM_STATION_ID                = 0;
constexpr uint8_t  IWM_AUX_STA_ID                = 1;
constexpr uint8_t  IWM_MONITOR_STA_ID            = 2;
/* Peer station for firmware-native TX A-MPDU; 0/1/2 are taken by the
 * reserved/AUX/monitor stations. */
constexpr uint8_t  IWM_AGG_STA_ID                = 3;
constexpr uint8_t  IWM_MAC_INDEX_AUX             = 4;
constexpr uint8_t  IWM_MAX_TID_COUNT             = 8;
constexpr uint16_t IWM_AGG_SSN_TO_TXQ_IDX(uint16_t ssn) {
  return static_cast<uint16_t>(ssn & (IWM_TX_RING_COUNT - 1u));
}

/* ---- Firmware TLV & Paging Constants ---- */
constexpr uint32_t IWM_CPU1_CPU2_SEPARATOR_SECTION = 0xFFFFCCCCu;
constexpr uint32_t IWM_PAGING_SEPARATOR_SECTION    = 0xAAAABBBBu;
constexpr uint32_t IWM_PAGE_2_EXP_SIZE             = 12;
constexpr uint32_t IWM_PAGE_PER_GROUP_2_EXP_SIZE   = 3;
constexpr uint32_t IWM_FW_PAGING_SIZE              = 1u << IWM_PAGE_2_EXP_SIZE;
constexpr uint32_t IWM_NUM_OF_PAGE_PER_GROUP       = 1u << IWM_PAGE_PER_GROUP_2_EXP_SIZE;
constexpr uint32_t IWM_PAGING_BLOCK_SIZE           = IWM_NUM_OF_PAGE_PER_GROUP * IWM_FW_PAGING_SIZE;
constexpr uint32_t IWM_BLOCK_2_EXP_SIZE            = IWM_PAGE_2_EXP_SIZE + IWM_PAGE_PER_GROUP_2_EXP_SIZE;
constexpr uint32_t IWM_NUM_OF_FW_PAGING_BLOCKS     = 33;
constexpr uint32_t IWM_PAGING_CMD_IS_SECURED       = 1u << 9;
constexpr uint32_t IWM_PAGING_CMD_IS_ENABLED       = 1u << 8;

constexpr unsigned IWM_UCODE_TLV_API_WIFI_MCC_UPDATE    = 9;
constexpr unsigned IWM_UCODE_TLV_API_STA_TYPE           = 30;

constexpr unsigned IWM_UCODE_TLV_CAPA_LAR_SUPPORT       = 1;
constexpr unsigned IWM_UCODE_TLV_CAPA_DQA_SUPPORT       = 12;
constexpr unsigned IWM_UCODE_TLV_CAPA_LAR_MULTI_MCC     = 29;
constexpr unsigned IWM_UCODE_TLV_CAPA_SOC_LATENCY_SUPPORT = 37;
constexpr unsigned IWM_UCODE_TLV_CAPA_DYNAMIC_QUOTA     = 44;
constexpr unsigned IWM_UCODE_TLV_CAPA_ULTRA_HB_CHANNELS = 48;
constexpr unsigned IWM_UCODE_TLV_CAPA_CT_KILL_BY_FW     = 74;

constexpr uint32_t IWM_FW_PHY_CFG_RADIO_TYPE_POS = 0;
constexpr uint32_t IWM_FW_PHY_CFG_RADIO_TYPE     = 0x3u << 0;
constexpr uint32_t IWM_FW_PHY_CFG_RADIO_STEP_POS = 2;
constexpr uint32_t IWM_FW_PHY_CFG_RADIO_STEP     = 0x3u << 2;
constexpr uint32_t IWM_FW_PHY_CFG_RADIO_DASH_POS = 4;
constexpr uint32_t IWM_FW_PHY_CFG_RADIO_DASH     = 0x3u << 4;
constexpr uint32_t IWM_FW_PHY_CFG_TX_CHAIN_POS   = 16;
constexpr uint32_t IWM_FW_PHY_CFG_TX_CHAIN       = 0xFu << 16;
constexpr uint32_t IWM_FW_PHY_CFG_RX_CHAIN_POS   = 20;
constexpr uint32_t IWM_FW_PHY_CFG_RX_CHAIN       = 0xFu << 20;

/* ---- MVM Command Groups & Opcodes (Linux v5.15 / OpenBSD, API 29) ---- */
constexpr uint8_t IWM_LEGACY_GROUP           = 0x00;
constexpr uint8_t IWM_LONG_GROUP             = 0x01;
constexpr uint8_t IWM_SYSTEM_GROUP           = 0x02;

static inline uint32_t IWM_WIDE_ID(uint8_t grp, uint8_t op) { return (uint32_t(grp) << 8) | op; }
static inline uint8_t  iwm_cmd_opcode(uint32_t id) { return static_cast<uint8_t>(id & 0xFFu); }
static inline uint8_t  iwm_cmd_groupid(uint32_t id) { return static_cast<uint8_t>((id >> 8) & 0xFFu); }

constexpr uint8_t IWM_ALIVE                          = 0x01;
constexpr uint8_t IWM_INIT_COMPLETE_NOTIF            = 0x04;
constexpr uint8_t IWM_PHY_CONTEXT_CMD                = 0x08;
constexpr uint8_t IWM_ADD_STA                        = 0x18;
constexpr uint8_t IWM_REMOVE_STA                     = 0x19;
constexpr uint8_t IWM_TX_CMD                         = 0x1C;
constexpr uint8_t IWM_SCD_QUEUE_CFG                  = 0x1D;
constexpr uint8_t IWM_MAC_CONTEXT_CMD                = 0x28;
constexpr uint8_t IWM_BINDING_CONTEXT_CMD            = 0x2B;
constexpr uint8_t IWM_TIME_QUOTA_CMD                 = 0x2C;
constexpr uint8_t IWM_FW_PAGING_BLOCK_CMD            = 0x4F; /* LONG_GROUP */
constexpr uint8_t IWM_PHY_CONFIGURATION_CMD          = 0x6A;
constexpr uint8_t IWM_CALIB_RES_NOTIF_PHY_DB         = 0x6B;
constexpr uint8_t IWM_PHY_DB_CMD                     = 0x6C;
constexpr uint8_t IWM_POWER_TABLE_CMD                = 0x77;
constexpr uint8_t IWM_REPLY_THERMAL_MNG_BACKOFF      = 0x7E;
constexpr uint8_t IWM_NVM_ACCESS_CMD                 = 0x88;
constexpr uint8_t IWM_BT_CONFIG                      = 0x9B;
constexpr uint8_t IWM_TX_ANT_CONFIGURATION_CMD       = 0x98;
constexpr uint8_t IWM_MAC_PM_POWER_TABLE             = 0xA9;
constexpr uint8_t IWM_REPLY_RX_PHY_CMD               = 0xC0;
constexpr uint8_t IWM_REPLY_RX_MPDU_CMD              = 0xC1;
constexpr uint8_t IWM_BA_NOTIF                       = 0xC5; /* BA received, 7000/9000 */
constexpr uint8_t IWM_MCC_UPDATE_CMD                 = 0xC8;
constexpr uint8_t IWM_MCAST_FILTER_CMD               = 0xD0;
constexpr uint8_t IWM_REPLY_SF_CFG_CMD               = 0xD1;
constexpr uint8_t IWM_REPLY_BEACON_FILTERING_CMD     = 0xD2;
constexpr uint8_t IWM_SOC_CONFIGURATION_CMD          = 0x01; /* SYSTEM_GROUP */
constexpr uint8_t IWM_DQA_ENABLE_CMD                 = 0x00; /* DATA_PATH_GROUP (5) */

constexpr uint8_t  IWM_CMD_FAILED_MSK                = 0x40;
constexpr uint32_t IWM_FH_RSCSR_FRAME_SIZE_MSK       = 0x00003FFFu;
constexpr uint32_t IWM_FH_RSCSR_FRAME_INVALID        = 0x55550000u;
constexpr uint32_t IWM_FH_RSCSR_FRAME_ALIGN          = 0x40;
constexpr uint16_t IWM_ALIVE_STATUS_OK               = 0xCAFE;

/* 7000 NVM sections & word offsets */
constexpr uint16_t IWM_NVM_SECTION_TYPE_HW           = 0;
constexpr uint16_t IWM_NVM_SECTION_TYPE_SW           = 1;
constexpr uint16_t IWM_NVM_SECTION_TYPE_REGULATORY   = 3;
constexpr uint16_t IWM_NVM_SECTION_TYPE_CALIBRATION  = 4;
constexpr uint16_t IWM_NVM_SECTION_TYPE_PRODUCTION   = 5;
constexpr uint16_t IWM_NVM_SECTION_TYPE_REGULATORY_SDP = 8;
constexpr uint32_t IWM_NVM_HW_ADDR_WORD              = 0x15; /* byte offset 0x2A */

constexpr uint16_t IWM_PHY_DB_CFG                    = 1;
constexpr uint16_t IWM_PHY_DB_CALIB_NCH              = 2;
constexpr uint16_t IWM_PHY_DB_CALIB_CHG_PAPD         = 4;
constexpr uint16_t IWM_PHY_DB_CALIB_CHG_TXP          = 5;

constexpr uint32_t IWM_FW_CTXT_INVALID               = 0xFFFFFFFFu;
constexpr uint32_t IWM_FW_CTXT_ACTION_ADD            = 1;
constexpr uint32_t IWM_FW_CTXT_ACTION_MODIFY         = 2;
constexpr uint32_t IWM_FW_CTXT_ACTION_REMOVE         = 3;
static inline uint32_t IWM_FW_CMD_ID_AND_COLOR(uint32_t id, uint32_t color) {
  return (id & 0xFFu) | ((color & 0xFFu) << 8);
}

constexpr uint32_t IWM_FW_MAC_TYPE_LISTENER          = 2;
constexpr uint32_t IWM_TSF_ID_A                      = 0;
constexpr uint32_t IWM_MAC_FLG_SHORT_SLOT            = 1u << 4;
constexpr uint32_t IWM_MAC_QOS_FLG_UPDATE_EDCA       = 1u << 0;
constexpr uint8_t  IWM_AC_BK                         = 0;
constexpr uint8_t  IWM_AC_BE                         = 1;
constexpr uint8_t  IWM_AC_VI                         = 2;
constexpr uint8_t  IWM_AC_VO                         = 3;
constexpr uint32_t IWM_MAC_FILTER_IN_PROMISC         = 1u << 0;
constexpr uint32_t IWM_MAC_FILTER_IN_CONTROL_AND_MGMT = 1u << 1;
constexpr uint32_t IWM_MAC_FILTER_ACCEPT_GRP         = 1u << 2;
constexpr uint32_t IWM_MAC_FILTER_IN_BEACON          = 1u << 6;
constexpr uint32_t IWM_MAC_FILTER_IN_CRC32           = 1u << 11;
constexpr uint32_t IWM_MAC_FILTER_IN_PROBE_REQUEST   = 1u << 12;

constexpr uint8_t  IWM_PHY_BAND_5                    = 0;
constexpr uint8_t  IWM_PHY_BAND_24                   = 1;
constexpr uint8_t  IWM_PHY_VHT_CHANNEL_MODE20        = 0;
constexpr uint8_t  IWM_PHY_VHT_CHANNEL_MODE40        = 1;
constexpr uint8_t  IWM_PHY_VHT_CHANNEL_MODE80        = 2;
constexpr uint8_t  IWM_PHY_VHT_CTRL_POS_1_BELOW      = 0;
constexpr uint8_t  IWM_PHY_VHT_CTRL_POS_2_BELOW      = 1;
constexpr uint8_t  IWM_PHY_VHT_CTRL_POS_1_ABOVE      = 4;
constexpr uint8_t  IWM_PHY_VHT_CTRL_POS_2_ABOVE      = 5;
constexpr uint32_t IWM_PHY_RX_CHAIN_VALID_POS        = 1;
constexpr uint32_t IWM_PHY_RX_CHAIN_CNT_POS          = 10;
constexpr uint32_t IWM_PHY_RX_CHAIN_MIMO_CNT_POS     = 12;

constexpr unsigned IWM_MAX_MACS_IN_BINDING           = 3;
constexpr unsigned IWM_MAX_BINDINGS                  = 4;
constexpr uint32_t IWM_MAX_QUOTA                     = 128;
constexpr unsigned IWM_AC_NUM                        = 4;
constexpr unsigned IWM_NUM_PHY_CTX                   = 3;

constexpr uint8_t  IWM_STA_GENERAL_PURPOSE           = 1;
constexpr uint8_t  IWM_STA_AUX_ACTIVITY              = 4;
constexpr uint32_t IWM_STA_FLG_FAT_EN_20MHZ          = 0u << 26;
constexpr uint32_t IWM_STA_FLG_FAT_EN_40MHZ          = 1u << 26;
constexpr uint32_t IWM_STA_FLG_FAT_EN_80MHZ          = 2u << 26;
constexpr uint32_t IWM_STA_FLG_FAT_EN_MSK            = 3u << 26;
constexpr uint32_t IWM_STA_FLG_MIMO_EN_SISO          = 0u << 28;
constexpr uint32_t IWM_STA_FLG_MIMO_EN_MIMO2         = 1u << 28;
constexpr uint32_t IWM_STA_FLG_MIMO_EN_MSK           = 3u << 28;
constexpr uint32_t IWM_ADD_STA_STATUS_MASK           = 0xFFu;
constexpr uint32_t IWM_ADD_STA_SUCCESS               = 0x01u;
constexpr uint8_t  IWM_SCD_CFG_DISABLE_QUEUE         = 0;
constexpr uint8_t  IWM_SCD_CFG_ENABLE_QUEUE          = 1;

constexpr uint32_t IWM_BT_COEX_NW                    = 1;
constexpr uint32_t IWM_BT_COEX_BT                    = 2;
constexpr uint32_t IWM_BT_COEX_WIFI                  = 3;
constexpr uint32_t IWM_BT_COEX_HIGH_BAND_RET         = 1u << 4;
constexpr uint32_t IWM_SOC_CONFIG_CMD_FLAGS_DISCRETE = 1u << 0;
constexpr uint32_t IWM_SOC_FLAGS_LTR_APPLY_DELAY_NONE = 0;

constexpr uint32_t IWM_SF_LONG_DELAY_ON              = 0;
constexpr uint32_t IWM_SF_FULL_ON                    = 1;
constexpr uint32_t IWM_SF_INIT_OFF                   = 3;
constexpr unsigned IWM_SF_TRANSIENT_STATES_NUMBER    = 2;
constexpr unsigned IWM_SF_NUM_SCENARIO               = 5;
constexpr unsigned IWM_SF_NUM_TIMEOUT_TYPES          = 2;
constexpr uint32_t IWM_SF_W_MARK_MIMO2               = 8192;
constexpr uint32_t IWM_SF_W_MARK_LEGACY              = 4096;
constexpr uint32_t IWM_SF_W_MARK_SCAN                = 4096;
constexpr uint32_t IWM_SF_LONG_DELAY_AGING_TIMER     = 1000000;
constexpr uint32_t IWM_SF_IDLE_DEF                   = 160;
constexpr uint32_t IWM_SF_AGING_DEF                  = 400;
constexpr uint32_t IWM_SF_UNICAST_IDLE               = 320;
constexpr uint32_t IWM_SF_UNICAST_AGING              = 2016;
constexpr uint32_t IWM_SF_MCAST_IDLE                 = 2016;
constexpr uint32_t IWM_SF_MCAST_AGING                = 10016;

constexpr uint8_t  IWM_MCC_SOURCE_OLD_FW             = 0;
constexpr uint8_t  IWM_MCC_SOURCE_GET_CURRENT        = 0x10;

/* RX status (trailing u32 after MPDU) */
constexpr uint32_t IWM_RX_MPDU_RES_STATUS_CRC_OK     = 1u << 0;
constexpr uint32_t IWM_RX_MPDU_RES_STATUS_OVERRUN_OK = 1u << 1;
constexpr uint8_t  IWM_RX_INFO_PHY_CNT               = 8;
constexpr uint32_t IWM_RX_INFO_ENERGY_ANT_ABC_IDX    = 1;

/* TX flags & rate_n_flags */
constexpr uint32_t IWM_TX_CMD_FLG_ACK                = 1u << 3;
constexpr uint32_t IWM_TX_CMD_FLG_BA                 = 1u << 5;
constexpr uint32_t IWM_TX_CMD_FLG_BAR                = 1u << 6;
constexpr uint32_t IWM_TX_CMD_FLG_SEQ_CTL            = 1u << 13;
constexpr uint32_t IWM_TX_CMD_FLG_AGG_START          = 1u << 19;
constexpr uint32_t IWM_TX_CMD_FLG_MH_PAD             = 1u << 20;
constexpr uint16_t IWM_TX_CMD_OFFLD_PAD              = 1u << 13;
constexpr uint16_t IWM_TX_CMD_OFFLD_AMSDU            = 1u << 14;
constexpr uint32_t IWM_TX_CMD_LIFE_TIME_PROBE_RESP   = 40000u;

/* ADD_STA modify_mask (if_iwmreg.h IWM_STA_MODIFY_*). */
constexpr uint8_t  IWM_STA_MODIFY_TID_DISABLE_TX     = 1u << 1;
constexpr uint8_t  IWM_STA_MODIFY_QUEUES             = 1u << 7;
/* ADD_STA station_flags for A-MPDU limits (if_iwmreg.h). */
constexpr uint32_t IWM_STA_FLG_MAX_AGG_SIZE_SHIFT    = 19;
constexpr uint32_t IWM_STA_FLG_MAX_AGG_SIZE_64K      = 3u << IWM_STA_FLG_MAX_AGG_SIZE_SHIFT;
constexpr uint32_t IWM_STA_FLG_MAX_AGG_SIZE_MSK      = 0xFu << IWM_STA_FLG_MAX_AGG_SIZE_SHIFT;
constexpr uint32_t IWM_STA_FLG_AGG_MPDU_DENS_SHIFT   = 23;
constexpr uint32_t IWM_STA_FLG_AGG_MPDU_DENS_8US     = 6u << IWM_STA_FLG_AGG_MPDU_DENS_SHIFT;
constexpr uint32_t IWM_STA_FLG_AGG_MPDU_DENS_MSK     = 7u << IWM_STA_FLG_AGG_MPDU_DENS_SHIFT;
/* RX PHY flags: set when this MPDU arrived inside an A-MPDU. */
constexpr uint16_t IWM_RX_RES_PHY_FLAGS_AGG          = 1u << 7;
constexpr uint32_t IWM_RATE_MCS_HT_MSK               = 1u << 8;
constexpr uint32_t IWM_RATE_MCS_CCK_MSK              = 1u << 9;
constexpr uint32_t IWM_RATE_MCS_SGI_MSK              = 1u << 13;
constexpr uint32_t IWM_RATE_MCS_ANT_A_MSK            = 1u << 14;
constexpr uint32_t IWM_RATE_MCS_ANT_B_MSK            = 2u << 14;
constexpr uint32_t IWM_RATE_MCS_ANT_AB_MSK           = IWM_RATE_MCS_ANT_A_MSK | IWM_RATE_MCS_ANT_B_MSK;
constexpr uint32_t IWM_RATE_MCS_VHT_MSK              = 1u << 26;
constexpr uint32_t IWM_RATE_MCS_LDPC_MSK             = 1u << 27;

#pragma pack(push, 1)

struct iwm_tfd_tb {
  uint32_t lo;
  uint16_t hi_n_len;
};
static_assert(sizeof(iwm_tfd_tb) == 6);

struct iwm_tfd {
  uint8_t reserved1[3];
  uint8_t num_tbs;
  iwm_tfd_tb tbs[IWM_NUM_OF_TBS];
  uint32_t pad;
};
static_assert(sizeof(iwm_tfd) == 128);

struct iwm_agn_scd_bc_tbl {
  uint16_t tfd_offset[IWM_TFD_QUEUE_BC_SIZE];
};
static_assert(sizeof(iwm_agn_scd_bc_tbl) == 640);

struct iwm_rb_status {
  uint16_t closed_rb_num;
  uint16_t closed_fr_num;
  uint16_t finished_rb_num;
  uint16_t finished_fr_num;
  uint32_t unused;
};
static_assert(sizeof(iwm_rb_status) == 12);

struct iwm_cmd_header {
  uint8_t code;
  uint8_t flags;
  uint8_t idx;
  uint8_t qid;
};
static_assert(sizeof(iwm_cmd_header) == 4);

struct iwm_cmd_header_wide {
  uint8_t opcode;
  uint8_t group_id;
  uint8_t idx;
  uint8_t qid;
  uint16_t length;
  uint8_t reserved;
  uint8_t version;
};
static_assert(sizeof(iwm_cmd_header_wide) == 8);

struct iwm_device_cmd {
  union {
    struct {
      iwm_cmd_header hdr;
      uint8_t data[IWM_DEF_CMD_PAYLOAD_SIZE];
    };
    struct {
      iwm_cmd_header_wide hdr_wide;
      uint8_t data_wide[IWM_DEF_CMD_PAYLOAD_SIZE - 4];
    };
  };
};
static_assert(sizeof(iwm_device_cmd) == 324);

struct iwm_rx_packet {
  uint32_t len_n_flags;
  iwm_cmd_header hdr;
  uint8_t data[1];
};

/* ALIVE v1 (44B), v2 (60B), v3 (68B) share offsets 0, 20, 40. */
struct iwm_alive_resp_v1 {
  uint16_t status;
  uint16_t flags;
  uint8_t ucode_minor;
  uint8_t ucode_major;
  uint16_t id;
  uint8_t api_minor;
  uint8_t api_major;
  uint8_t ver_subtype;
  uint8_t ver_type;
  uint8_t mac;
  uint8_t opt;
  uint16_t reserved2;
  uint32_t timestamp;
  uint32_t error_event_table_ptr;
  uint32_t log_event_table_ptr;
  uint32_t cpu_register_ptr;
  uint32_t dbgm_config_ptr;
  uint32_t alive_counter_ptr;
  uint32_t scd_base_ptr;
};
static_assert(sizeof(iwm_alive_resp_v1) == 44);

struct iwm_alive_resp_v3 {
  uint16_t status;
  uint16_t flags;
  uint32_t ucode_minor;
  uint32_t ucode_major;
  uint8_t ver_subtype;
  uint8_t ver_type;
  uint8_t mac;
  uint8_t opt;
  uint32_t timestamp;
  uint32_t error_event_table_ptr;
  uint32_t log_event_table_ptr;
  uint32_t cpu_register_ptr;
  uint32_t dbgm_config_ptr;
  uint32_t alive_counter_ptr;
  uint32_t scd_base_ptr;
  uint32_t st_fwrd_addr;
  uint32_t st_fwrd_size;
  uint32_t umac_minor;
  uint32_t umac_major;
  uint32_t error_info_addr;
  uint32_t dbg_print_buff_addr;
};
static_assert(sizeof(iwm_alive_resp_v3) == 68);

struct iwm_fw_paging_cmd {
  uint32_t flags;
  uint32_t block_size;
  uint32_t block_num;
  uint32_t device_phy_addr[IWM_NUM_OF_FW_PAGING_BLOCKS];
};

struct iwm_nvm_access_cmd {
  uint8_t op_code;
  uint8_t target;
  uint16_t type;
  uint16_t offset;
  uint16_t length;
};
static_assert(sizeof(iwm_nvm_access_cmd) == 8);

struct iwm_nvm_access_resp {
  uint16_t offset;
  uint16_t length;
  uint16_t type;
  uint16_t status;
  uint8_t data[1];
};

struct iwm_calib_ctrl {
  uint32_t flow_trigger;
  uint32_t event_trigger;
};

struct iwm_phy_cfg_cmd {
  uint32_t phy_cfg;
  iwm_calib_ctrl calib_control;
};
static_assert(sizeof(iwm_phy_cfg_cmd) == 12);

struct iwm_calib_res_notif_phy_db {
  uint16_t type;
  uint16_t length;
  uint8_t data[1];
};

struct iwm_phy_db_cmd_hdr {
  uint16_t type;
  uint16_t length;
};
static_assert(sizeof(iwm_phy_db_cmd_hdr) == 4);

struct iwm_tx_ant_cfg_cmd {
  uint32_t valid;
};

struct iwm_bt_coex_cmd {
  uint32_t mode;
  uint32_t enabled_modules;
};

struct iwm_dqa_enable_cmd {
  uint32_t cmd_queue;
};

struct iwm_device_power_cmd {
  uint16_t flags;
  uint16_t reserved;
};

struct iwm_mcc_update_cmd {
  uint16_t mcc;
  uint8_t source_id;
  uint8_t reserved;
  uint32_t key;
  uint32_t reserved2[5];
};
static_assert(sizeof(iwm_mcc_update_cmd) == 28);

struct iwm_mcc_update_resp_v3 {
  uint32_t status;
  uint16_t mcc;
  uint8_t cap;
  uint8_t source_id;
  uint16_t time;
  uint16_t geo_info;
  uint32_t n_channels;
};

struct iwm_fw_channel_info_v1 {
  uint8_t band;
  uint8_t channel;
  uint8_t width;
  uint8_t ctrl_pos;
};

struct iwm_phy_context_cmd_v1 {
  uint32_t id_and_color;
  uint32_t action;
  uint32_t apply_time;
  uint32_t tx_param_color;
  iwm_fw_channel_info_v1 ci;
  uint32_t txchain_info;
  uint32_t rxchain_info;
  uint32_t acquisition_data;
  uint32_t dsp_cfg_flags;
};
static_assert(sizeof(iwm_phy_context_cmd_v1) == 36);

struct iwm_ac_qos {
  uint16_t cw_min;
  uint16_t cw_max;
  uint8_t aifsn;
  uint8_t fifos_mask;
  uint16_t edca_txop;
};

struct iwm_mac_data_sta {
  uint32_t is_assoc;
  uint32_t dtim_time;
  uint64_t dtim_tsf;
  uint32_t bi;
  uint32_t bi_reciprocal;
  uint32_t dtim_interval;
  uint32_t dtim_reciprocal;
  uint32_t listen_interval;
  uint32_t assoc_id;
  uint32_t assoc_beacon_arrive_time;
};

struct iwm_mac_data_p2p_sta {
  iwm_mac_data_sta sta;
  uint32_t ctwin;
};

struct iwm_mac_data_ap {
  uint32_t beacon_time;
  uint64_t beacon_tsf;
  uint32_t bi;
  uint32_t bi_reciprocal;
  uint32_t dtim_interval;
  uint32_t dtim_reciprocal;
  uint32_t mcast_qid;
  uint32_t beacon_template;
};

struct iwm_mac_data_go {
  iwm_mac_data_ap ap;
  uint32_t ctwin;
  uint32_t opp_ps_enabled;
};

struct iwm_mac_ctx_cmd {
  uint32_t id_and_color;
  uint32_t action;
  uint32_t mac_type;
  uint32_t tsf_id;
  uint8_t node_addr[6];
  uint16_t reserved_for_node_addr;
  uint8_t bssid_addr[6];
  uint16_t reserved_for_bssid_addr;
  uint32_t cck_rates;
  uint32_t ofdm_rates;
  uint32_t protection_flags;
  uint32_t cck_short_preamble;
  uint32_t short_slot;
  uint32_t filter_flags;
  uint32_t qos_flags;
  iwm_ac_qos ac[IWM_AC_NUM + 1];
  union {
    iwm_mac_data_ap ap;
    iwm_mac_data_go go;
    iwm_mac_data_sta sta;
    iwm_mac_data_p2p_sta p2p_sta;
  };
};
static_assert(sizeof(iwm_mac_ctx_cmd) == 148);

struct iwm_binding_cmd_v1 {
  uint32_t id_and_color;
  uint32_t action;
  uint32_t macs[IWM_MAX_MACS_IN_BINDING];
  uint32_t phy;
};
static_assert(sizeof(iwm_binding_cmd_v1) == 24);

struct iwm_time_quota_data_v1 {
  uint32_t id_and_color;
  uint32_t quota;
  uint32_t max_duration;
};

struct iwm_time_quota_cmd_v1 {
  iwm_time_quota_data_v1 quotas[IWM_MAX_BINDINGS];
};
static_assert(sizeof(iwm_time_quota_cmd_v1) == 48);

/* ADD_STA v7 (40 B): API bit30 STA_TYPE is 0 on 7265D/3168-29. */
struct iwm_add_sta_cmd_v7 {
  uint8_t add_modify;
  uint8_t awake_acs;
  uint16_t tid_disable_tx;
  uint32_t mac_id_n_color;
  uint8_t addr[6];
  uint16_t reserved2;
  uint8_t sta_id;
  uint8_t modify_mask;
  uint16_t reserved3;
  uint32_t station_flags;
  uint32_t station_flags_msk;
  uint8_t add_immediate_ba_tid;
  uint8_t remove_immediate_ba_tid;
  uint16_t add_immediate_ba_ssn;
  uint16_t sleep_tx_count;
  uint16_t sleep_state_flags;
  uint16_t assoc_id;
  uint16_t beamform_flags;
  uint32_t tfd_queue_msk;
};
static_assert(sizeof(iwm_add_sta_cmd_v7) == 44);

struct iwm_scd_txq_cfg_cmd {
  uint8_t token;
  uint8_t sta_id;
  uint8_t tid;
  uint8_t scd_queue;
  uint8_t enable;
  uint8_t aggregate;
  uint8_t tx_fifo;
  uint8_t window;
  uint16_t ssn;
  uint16_t reserved;
};
static_assert(sizeof(iwm_scd_txq_cfg_cmd) == 12);

struct iwm_mcast_filter_cmd {
  uint8_t filter_own;
  uint8_t port_id;
  uint8_t count;
  uint8_t pass_all;
  uint8_t bssid[6];
  uint8_t reserved[2];
};
static_assert(sizeof(iwm_mcast_filter_cmd) == 12);

struct iwm_sf_cfg_cmd {
  uint32_t state;
  uint32_t watermark[IWM_SF_TRANSIENT_STATES_NUMBER];
  uint32_t long_delay_timeouts[IWM_SF_NUM_SCENARIO][IWM_SF_NUM_TIMEOUT_TYPES];
  uint32_t full_on_timeouts[IWM_SF_NUM_SCENARIO][IWM_SF_NUM_TIMEOUT_TYPES];
};

struct iwm_mac_power_cmd {
  uint32_t id_and_color;
  uint16_t flags;
  uint16_t keep_alive_seconds;
  uint32_t rx_data_timeout;
  uint32_t tx_data_timeout;
  uint32_t rx_data_timeout_uapsd;
  uint32_t tx_data_timeout_uapsd;
  uint8_t lprx_rssi_threshold;
  uint8_t skip_dtim_periods;
  uint16_t snooze_interval;
  uint16_t snooze_window;
  uint8_t snooze_step;
  uint8_t qndp_tid;
  uint8_t uapsd_ac_flags;
  uint8_t uapsd_max_sp;
  uint8_t heavy_tx_thld_packets;
  uint8_t heavy_rx_thld_packets;
  uint8_t heavy_tx_thld_percentage;
  uint8_t heavy_rx_thld_percentage;
  uint8_t limited_ps_threshold;
  uint8_t reserved;
};

struct iwl_rx_phy_info {
  uint8_t non_cfg_phy_cnt;
  uint8_t cfg_phy_cnt;
  uint8_t stat_id;
  uint8_t reserved1;
  uint32_t system_timestamp;
  uint64_t timestamp;
  uint32_t beacon_time_stamp;
  uint16_t phy_flags;
  uint16_t channel;
  uint32_t non_cfg_phy[IWM_RX_INFO_PHY_CNT];
  uint32_t rate_n_flags;
  uint32_t byte_count;
  uint8_t mac_active_msk;
  uint8_t mac_context_info;
  uint16_t frame_time;
};
static_assert(sizeof(iwl_rx_phy_info) == 68);

struct iwm_rx_mpdu_res_start {
  uint16_t byte_count;
  uint16_t assist;
};
static_assert(sizeof(iwm_rx_mpdu_res_start) == 4);

/* REPLY_BA_NOTIF (0xC5, API 29): firmware's report of a received Block Ack.
 * scd_ssn is the first sequence number in the firmware's current BA window,
 * i.e. all frames before it were acknowledged and their TFD slots can be freed. */
struct iwm_ba_notif {
  uint8_t sta_addr[6];
  uint16_t reserved;
  uint8_t sta_id;
  uint8_t tid;
  uint16_t seq_ctl;
  uint64_t bitmap;
  uint16_t scd_flow;
  uint16_t scd_ssn;
  uint8_t txed;
  uint8_t txed_2_done;
  uint8_t reduced_txp;
  uint8_t reserved1;
};
static_assert(sizeof(iwm_ba_notif) == 28);

struct iwm_tx_cmd {
  uint16_t len;
  uint16_t offload_assist;
  uint32_t tx_flags;
  struct {
    uint8_t try_cnt;
    uint8_t btkill_cnt;
    uint16_t reserved;
  } scratch;
  uint32_t rate_n_flags;
  uint8_t sta_id;
  uint8_t sec_ctl;
  uint8_t initial_rate_index;
  uint8_t reserved2;
  uint8_t key[16];
  uint32_t reserved3;
  uint32_t life_time;
  uint32_t dram_lsb_ptr;
  uint8_t dram_msb_ptr;
  uint8_t rts_retry_limit;
  uint8_t data_retry_limit;
  uint8_t tid_tspec;
  uint16_t pm_frame_timeout;
  uint16_t reserved4;
};
static_assert(sizeof(iwm_tx_cmd) == 56);

struct iwm_error_event_table {
  uint32_t valid;
  uint32_t error_id;
  uint32_t trm_hw_status0;
  uint32_t trm_hw_status1;
  uint32_t blink2;
  uint32_t ilink1;
  uint32_t ilink2;
  uint32_t data1;
  uint32_t data2;
  uint32_t data3;
  uint32_t bcon_time;
  uint32_t tsf_low;
  uint32_t tsf_hi;
  uint32_t gp1;
  uint32_t gp2;
  uint32_t fw_rev_type;
  uint32_t major;
  uint32_t minor;
  uint32_t hw_ver;
  uint32_t brd_ver;
  uint32_t log_pc;
  uint32_t frame_ptr;
  uint32_t stack_ptr;
  uint32_t hcmd;
  uint32_t isr0;
  uint32_t isr1;
  uint32_t isr2;
  uint32_t isr3;
  uint32_t isr4;
  uint32_t last_cmd_id;
  uint32_t wait_event;
  uint32_t l2p_control;
  uint32_t l2p_duration;
  uint32_t l2p_mhvalid;
  uint32_t l2p_addr_match;
  uint32_t lmpm_pmg_sel;
  uint32_t u_timestamp;
  uint32_t flow_handler;
};

#pragma pack(pop)

static inline uint32_t iwm_rx_packet_len(const iwm_rx_packet *pkt) {
  return le32toh(pkt->len_n_flags) & IWM_FH_RSCSR_FRAME_SIZE_MSK;
}
static inline uint32_t iwm_rx_packet_payload_len(const iwm_rx_packet *pkt) {
  uint32_t total = iwm_rx_packet_len(pkt);
  return (total >= sizeof(pkt->hdr)) ? (total - sizeof(pkt->hdr)) : 0;
}
static inline uint16_t iwm_scd_bc_entry(uint8_t sta_id, uint16_t frame_len) {
  const uint16_t bytes = static_cast<uint16_t>(frame_len + 8u);
  const uint16_t dwords = static_cast<uint16_t>((bytes + 3u) / 4u);
  return htole16(static_cast<uint16_t>((dwords & 0x0FFFu) | ((uint16_t(sta_id) & 0xFu) << 12)));
}
static inline uint16_t iwm_scd_bc_reset(uint8_t sta_id) {
  return htole16(static_cast<uint16_t>(1u | ((uint16_t(sta_id) & 0xFu) << 12)));
}
