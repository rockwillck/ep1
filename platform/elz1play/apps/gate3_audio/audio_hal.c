/*
 * Bare-Metal 48 kHz Stereo Audio HAL for Sonicware ELZ_1 play (TI TMS320C6748)
 *
 * Verified against stock V3.1.149 disassembly:
 *   - Audio GPIOs: GP1[0] & GP1[10] (mutes, 0=unmute), GP8[15] (amp enable, 0=on),
 *                  GP1[2] (headphone detect), SYSCFG1.PUPD bit 5 cleared
 *   - I2C0 (0x01C22000): 24 MHz AUXCLK -> 8 MHz mod -> 100 kHz, addr 0x18 (TLV320AIC3106)
 *   - Codec: 48 kHz I2S 32-bit Master (24.576 MHz MCLK, PLL P=2 J=8 D=0),
 *            DAC_L1/R1 -> HPLOUT/HPROUT/HPLCOM/HPRCOM + LEFT/RIGHT_LOP/M,
 *            Aux In -> LINE1L/R -> L/R ADC with HPF
 *   - McASP0 (0x01D00000, PSC1 mod 7): AXR13 TX, AXR14 RX, PINMUX0[27:0]=1, PINMUX2[31:24]=1
 *   - EDMA3 CC0 (0x01C00000): Ch 0 RX / Ch 1 TX ping-pong (64 stereo frames in L1D SRAM)
 *   - INTC: Event 8 (EDMA3_0_CC0_INT1) -> CPU INT5
 */

#include "audio_hal.h"
#include <c6x.h>

#define REG32(a) (*(volatile uint32_t *)(a))

/* SYSCFG0 & SYSCFG1 */
#define KICK0R          REG32(0x01C14038u)
#define KICK1R          REG32(0x01C1403Cu)
#define PINMUX(n)       REG32(0x01C14120u + 4u * (n))
#define SYSCFG1_PUPD    REG32(0x01E2C00Cu)

/* PSC0 (0x01C10000) & PSC1 (0x01E27000) */
#define PSC0_PTCMD      REG32(0x01C10120u)
#define PSC0_PTSTAT     REG32(0x01C10128u)
#define PSC0_MDSTAT(m)  REG32(0x01C10800u + 4u * (m))
#define PSC0_MDCTL(m)   REG32(0x01C10A00u + 4u * (m))

#define PSC1_PTCMD      REG32(0x01E27120u)
#define PSC1_PTSTAT     REG32(0x01E27128u)
#define PSC1_MDSTAT(m)  REG32(0x01E27800u + 4u * (m))
#define PSC1_MDCTL(m)   REG32(0x01E27A00u + 4u * (m))

/* GPIO (0x01E26000) */
#define GPIO_DIR(p)     REG32(0x01E26010u + 0x28u * (p))
#define GPIO_SET(p)     REG32(0x01E26018u + 0x28u * (p))
#define GPIO_CLR(p)     REG32(0x01E2601Cu + 0x28u * (p))
#define GPIO_IN(p)      REG32(0x01E26020u + 0x28u * (p))

/* C674x INTC (0x01800000) */
#define INTC_EVTCLR0    REG32(0x01800040u)
#define INTC_INTMUX1    REG32(0x01800104u)

/* I2C0 (0x01C22000) */
#define I2C0_OAR        REG32(0x01C22000u)
#define I2C0_IMR        REG32(0x01C22004u)
#define I2C0_STR        REG32(0x01C22008u)
#define I2C0_CLKL       REG32(0x01C2200Cu)
#define I2C0_CLKH       REG32(0x01C22010u)
#define I2C0_CNT        REG32(0x01C22014u)
#define I2C0_DRR        REG32(0x01C22018u)
#define I2C0_SAR        REG32(0x01C2201Cu)
#define I2C0_DXR        REG32(0x01C22020u)
#define I2C0_MDR        REG32(0x01C22024u)
#define I2C0_EMDR       REG32(0x01C2202Cu)
#define I2C0_PSC        REG32(0x01C22030u)

/* McASP0 (0x01D00000) + DMA port (0x01D02000) — exact SPRUH79C & stock offsets! */
#define MCASP0_PFUNC     REG32(0x01D00010u)
#define MCASP0_PDIR      REG32(0x01D00014u)
#define MCASP0_GBLCTL    REG32(0x01D00044u)
#define MCASP0_AMUTE     REG32(0x01D00048u)
#define MCASP0_RGBLCTL   REG32(0x01D00060u)
#define MCASP0_RMASK     REG32(0x01D00064u)
#define MCASP0_RFMT      REG32(0x01D00068u)
#define MCASP0_AFSRCTL   REG32(0x01D0006Cu)
#define MCASP0_ACLKRCTL  REG32(0x01D00070u)
#define MCASP0_AHCLKRCTL REG32(0x01D00074u)
#define MCASP0_RTDM      REG32(0x01D00078u)
#define MCASP0_RINTCTL   REG32(0x01D0007Cu)
#define MCASP0_RSTAT     REG32(0x01D00080u)
#define MCASP0_RCLKCHK   REG32(0x01D00088u)
#define MCASP0_XGBLCTL   REG32(0x01D000A0u)
#define MCASP0_XMASK     REG32(0x01D000A4u)
#define MCASP0_XFMT      REG32(0x01D000A8u)
#define MCASP0_AFSXCTL   REG32(0x01D000ACu)
#define MCASP0_ACLKXCTL  REG32(0x01D000B0u)
#define MCASP0_AHCLKXCTL REG32(0x01D000B4u)
#define MCASP0_XTDM      REG32(0x01D000B8u)
#define MCASP0_XINTCTL   REG32(0x01D000BCu)
#define MCASP0_XSTAT     REG32(0x01D000C0u)
#define MCASP0_XCLKCHK   REG32(0x01D000C8u)
#define MCASP0_SRCTL0    REG32(0x01D00180u)
#define MCASP0_SRCTL1    REG32(0x01D00184u)
#define MCASP0_WFIFOCTL  REG32(0x01D01000u)
#define MCASP0_RFIFOCTL  REG32(0x01D01008u)
#define MCASP0_DMA_PORT  0x01D02000u

/* EDMA3 CC0 (0x01C00000) & Shadow Region 1 (0x01C02200) */
#define EDMA_DCHMAP(n)  REG32(0x01C00100u + 4u * (n))
#define EDMA_DMAQNUM0   REG32(0x01C00240u)
#define EDMA_EMCR       REG32(0x01C00308u)
#define EDMA_DRAE1      REG32(0x01C00348u)
#define EDMA_ECR1       REG32(0x01C02208u)
#define EDMA_EECR1      REG32(0x01C02228u)
#define EDMA_EESR1      REG32(0x01C02230u)
#define EDMA_SECR1      REG32(0x01C02240u)
#define EDMA_IECR1      REG32(0x01C02258u)
#define EDMA_IESR1      REG32(0x01C02260u)
#define EDMA_IPR1       REG32(0x01C02268u)
#define EDMA_ICR1       REG32(0x01C02270u)
#define EDMA_IEVAL1     REG32(0x01C02278u)
#define EDMA_PARAM(n)   ((volatile uint32_t *)(0x01C04000u + 32u * (n)))

/* Exact stock ELZ_1 play L1D SRAM ping-pong buffer addresses (0x11F00A50..0x11F0124F) */
#define L1D_TX_PING     0x11F00A50u
#define L1D_TX_PONG     0x11F00C50u
#define L1D_RX_PING     0x11F00E50u
#define L1D_RX_PONG     0x11F01050u

volatile audio_hal_status_t g_audio_status;
static elz_audio_cb_t g_audio_cb = 0;

static void a_delay_us(uint32_t us) {
    /* Cycle-accurate 456 MHz hardware delay (works identically cached or uncached!) */
    uint32_t start = TSCL;
    uint32_t wait  = us * 456u;
    while ((uint32_t)(TSCL - start) < wait) {}
}

static void a_delay_ms(uint32_t ms) {
    while (ms--) a_delay_us(1000u);
}

static void psc0_enable(uint32_t mod) {
    if ((PSC0_MDSTAT(mod) & 0x3Fu) == 3u) return;
    PSC0_MDCTL(mod) = (PSC0_MDCTL(mod) & ~0x1Fu) | 3u;
    PSC0_PTCMD = 1u;
    for (volatile uint32_t g = 0; g < 1000000u && (PSC0_PTSTAT & 1u); g++) {}
    for (volatile uint32_t g = 0; g < 1000000u && ((PSC0_MDSTAT(mod) & 0x3Fu) != 3u); g++) {}
}

static void psc1_enable(uint32_t mod) {
    if ((PSC1_MDSTAT(mod) & 0x3Fu) == 3u) return;
    PSC1_MDCTL(mod) = (PSC1_MDCTL(mod) & ~0x1Fu) | 3u;
    PSC1_PTCMD = 1u;
    for (volatile uint32_t g = 0; g < 1000000u && (PSC1_PTSTAT & 1u); g++) {}
    for (volatile uint32_t g = 0; g < 1000000u && ((PSC1_MDSTAT(mod) & 0x3Fu) != 3u); g++) {}
}

static inline void agpio_out(uint32_t bank, uint32_t bit, uint32_t val) {
    uint32_t p = bank >> 1;
    uint32_t sh = ((bank & 1u) << 4) + bit;
    GPIO_DIR(p) &= ~(1u << sh);
    if (val) GPIO_SET(p) = (1u << sh);
    else     GPIO_CLR(p) = (1u << sh);
}

static void i2c0_init(void) {
    I2C0_MDR  = 0u;      /* reset */
    I2C0_PSC  = 2u;      /* 24 MHz / 3 = 8 MHz */
    I2C0_CLKL = 35u;     /* 8 MHz / (2*(35+5)) = 100 kHz */
    I2C0_CLKH = 35u;
    I2C0_OAR  = 0u;
    I2C0_SAR  = 0x18u;   /* TLV320AIC3106 */
    I2C0_IMR  = 0u;      /* polled */
    I2C0_EMDR = 0u;
    I2C0_MDR  = 0x0020u; /* IRS = 1 */
    a_delay_ms(2u);
}

static int codec_write(uint8_t reg, uint8_t val) {
    /* Wait for bus free (BB bit 12 == 0) */
    for (uint32_t t = 0; t < 400000u && (I2C0_STR & 0x1000u); t++) {}
    I2C0_STR = 0xFFFFu;  /* clear stale flags */
    I2C0_SAR = 0x18u;
    I2C0_CNT = 2u;

    /* Pre-load byte 0 (register address) into DXR BEFORE asserting STT so
     * the 456 MHz CPU cannot outrun the 8 MHz I2C0 ICXRDY clear latency! */
    I2C0_DXR = reg;
    a_delay_us(5u);

    /* STT (0x2000) | STP (0x0800) | MST (0x0400) | TRX (0x0200) | IRS (0x0020) = 0x2E20 */
    I2C0_MDR = 0x2E20u;
    a_delay_us(15u);

    /* Wait for byte 0 to shift out (ICXRDY bit 4 == 1) before writing byte 1 */
    uint32_t t;
    for (t = 0; t < 400000u; t++) {
        uint32_t st = I2C0_STR;
        if (st & 0x0002u) { g_audio_status.i2c_writes_err++; I2C0_MDR = 0x0820u; return -1; }
        if (st & 0x0010u) break;
    }
    if (t >= 400000u) { g_audio_status.i2c_writes_err++; return -2; }
    I2C0_DXR = val;
    a_delay_us(5u);

    /* Wait for STOP condition detected (SCD bit 5) and bus free (BB == 0) */
    for (t = 0; t < 400000u; t++) {
        uint32_t st = I2C0_STR;
        if (st & 0x0002u) { g_audio_status.i2c_writes_err++; return -1; }
        if (st & 0x0020u) break;
    }
    I2C0_STR = 0x0020u;
    if (t >= 400000u) { g_audio_status.i2c_writes_err++; return -3; }
    for (t = 0; t < 400000u && (I2C0_STR & 0x1000u); t++) {}

    g_audio_status.i2c_writes_ok++;
    a_delay_us(100u);
    return 0;
}

static uint8_t codec_read(uint8_t reg) {
    /* 1. Write 1-byte register address without STOP (STT|MST|TRX|IRS = 0x2620) */
    for (uint32_t t = 0; t < 400000u && (I2C0_STR & 0x1000u); t++) {}
    I2C0_STR = 0xFFFFu;
    I2C0_SAR = 0x18u;
    I2C0_CNT = 1u;
    I2C0_DXR = reg;
    a_delay_us(5u);
    I2C0_MDR = 0x2620u;
    a_delay_us(15u);
    for (uint32_t t = 0; t < 400000u; t++) {
        uint32_t st = I2C0_STR;
        if (st & 0x0002u) { I2C0_MDR = 0x0820u; return 0xEEu; }
        if (st & 0x0004u) break; /* ARDY */
    }
    I2C0_STR = 0x0004u;

    /* 2. Repeated-START read 1 byte with STOP (STT|STP|MST|IRS = 0x2C20, TRX=0) */
    I2C0_CNT = 1u;
    I2C0_MDR = 0x2C20u;
    a_delay_us(15u);
    uint8_t val = 0xEEu;
    for (uint32_t t = 0; t < 400000u; t++) {
        uint32_t st = I2C0_STR;
        if (st & 0x0002u) break;
        if (st & 0x0008u) { val = (uint8_t)(I2C0_DRR & 0xFFu); break; } /* ICRRDY */
    }
    for (uint32_t t = 0; t < 400000u && !(I2C0_STR & 0x0020u); t++) {}
    I2C0_STR = 0x0020u;
    for (uint32_t t = 0; t < 400000u && (I2C0_STR & 0x1000u); t++) {}
    a_delay_us(100u);
    return val;
}

static int g_hp_detect_prev = -1;

static void codec_write16(uint8_t reg, uint16_t val) {
    codec_write(reg, (uint8_t)(val >> 8));
    codec_write((uint8_t)(reg + 1u), (uint8_t)(val & 0xFFu));
}

static void aic3106_init_elz1(void) {
    /* 1. Reset */
    codec_write(0u, 0x00u);   /* Page 0 */
    codec_write(1u, 0x80u);   /* Software reset */
    a_delay_ms(5u);

    /* 2. I2S 32-bit interface */
    codec_write(9u, 0x37u);   /* I2S, 32-bit, continuous BCLK, re-sync */
    codec_write(10u, 0x00u);  /* 0-bit extra offset */

    /* 3. 48 kHz PLL Master from 24.576 MHz MCLK (P=2, J=8, D=0, R=1) */
    codec_write(2u, 0x00u);
    codec_write(3u, 0xA2u);   /* PLL on, P=2 */
    codec_write(4u, 0x20u);   /* J=8 */
    codec_write(5u, 0x00u);   /* D=0 */
    codec_write(6u, 0x00u);
    codec_write(7u, 0x0Au);   /* 48 kHz, L->LDAC, R->RDAC */
    codec_write(8u, 0xD0u);   /* BCLK & WCLK outputs (Master), keep clocks running */

    /* 4. Aux In ADC (exact stock 0xC27EF2A0 + 0xC27EF214 Page 1 DC-blocking HPF!):
     *    Clean 0 dB stereo Line-In by default (dynamically boosted up to +54 dB via audio_hal_set_input_gain!) */
    codec_write(15u, 0x00u);  /* L PGA unmuted, 0.0 dB Line-In */
    codec_write(16u, 0x00u);  /* R PGA unmuted, 0.0 dB Line-In */

    /* Exact stock ELZ_1 play Page 1 1st-order DC-blocker (~15 Hz corner -> full 20 Hz..20 kHz AUX IN bass!) */
    codec_write(0u,  0x01u);  /* Switch to Page 1 */
    codec_write16(65u, 0x7FD5u); /* Left ADC HPF N0 */
    codec_write16(67u, 0x802Bu); /* Left ADC HPF N1 */
    codec_write16(69u, 0x7FAAu); /* Left ADC HPF D1 */
    codec_write16(71u, 0x7FD5u); /* Right ADC HPF N0 */
    codec_write16(73u, 0x802Bu); /* Right ADC HPF N1 */
    codec_write16(75u, 0x7FAAu); /* Right ADC HPF D1 */
    codec_write(0u,  0x00u);  /* Back to Page 0 */
    codec_write(107u, 0xC0u); /* Enable programmable Page 1 ADC HPF coefficients */

    codec_write(17u, 0xFFu);  /* MIC3 disconnected */
    codec_write(18u, 0xFFu);
    codec_write(21u, 0xF8u);  /* LINE1R -> L ADC off (diff) */
    codec_write(24u, 0xF8u);  /* LINE1L -> R ADC off (diff) */
    codec_write(19u, 0x84u);  /* LINE1L -> L ADC on (0 dB, ADC powered) */
    codec_write(22u, 0x84u);  /* LINE1R -> R ADC on (0 dB, ADC powered) */
    codec_write(25u, 0x00u);  /* MICBIAS off for clean Line-In (enabled automatically in Mic boost zone!) */
    codec_write(12u, 0x50u);  /* L/R ADC HPF on (uses Page 1 DC-blocker via Reg 107!) */

    /* 5. ELZ_1 play Outputs (exact stock 0xC27EEDD0: DAC_L1/R1 -> Headphones, Speaker & Line Out L/R!) */
    codec_write(37u, 0xC0u);  /* L/R DAC power on */
    codec_write(41u, 0x00u);  /* DAC_L1 / DAC_R1 -> all output mixers */
    codec_write(42u, 0x9Cu);  /* pop reduction */
    codec_write(47u, 0x80u);  /* DAC_L1 -> HPLOUT (Headphones L) */
    codec_write(51u, 0x09u);  /* HPLOUT on, unmuted */
    codec_write(64u, 0x80u);  /* DAC_R1 -> HPROUT (Headphones R) */
    codec_write(65u, 0x09u);  /* HPROUT on, unmuted */
    codec_write(54u, 0x80u);  /* DAC_L1 -> HPLCOM */
    codec_write(58u, 0x09u);  /* HPLCOM on, unmuted */
    codec_write(71u, 0x80u);  /* DAC_R1 -> HPRCOM */
    codec_write(72u, 0x09u);  /* HPRCOM on, unmuted */
    codec_write(82u, 0x80u);  /* DAC_L1 -> LEFT_LOP/M (Line Out L) */
    codec_write(85u, 0x00u);  /* DAC_R1 -> LEFT_LOP/M off (true stereo!) */
    codec_write(86u, 0x0Bu);  /* LEFT_LOP/M on, unmuted */
    codec_write(92u, 0x80u);  /* DAC_R1 -> RIGHT_LOP/M (Line Out R) */
    codec_write(93u, 0x0Bu);  /* RIGHT_LOP/M on, unmuted */

    /* 6. Unmute DAC digital volume (0 dB) */
    codec_write(43u, 0x00u);
    codec_write(44u, 0x00u);

    /* 7. Read back reg 3 (expect 0xA2) & reg 8 (expect 0xD0) to verify I2C writes took effect */
    g_audio_status.reg3_readback = codec_read(3u);
    g_audio_status.reg8_readback = codec_read(8u);

    /* 8. Apply initial GP1[2] Headphone Detect balance trim (stock 0xC288B578!) */
    g_hp_detect_prev = -1;
    (void)audio_hal_poll_hp_detect();
}

static void write_param(uint32_t idx, uint32_t opt, uint32_t src, uint32_t dst,
                        uint16_t acnt, uint16_t bcnt, int16_t srcbidx, int16_t dstbidx,
                        uint16_t link_off) {
    volatile uint32_t *p = EDMA_PARAM(idx);
    p[0] = opt;
    p[1] = src;
    p[2] = ((uint32_t)bcnt << 16) | (uint32_t)acnt;
    p[3] = dst;
    p[4] = ((uint32_t)(uint16_t)dstbidx << 16) | (uint32_t)(uint16_t)srcbidx;
    p[5] = ((uint32_t)bcnt << 16) | (uint32_t)link_off;
    p[6] = 0u;
    p[7] = 1u; /* CCNT = 1 */
}

static void edma_audio_setup(void) {
    /* Zero ping-pong buffers in L1D SRAM */
    volatile uint32_t *p = (volatile uint32_t *)L1D_TX_PING;
    for (uint32_t i = 0; i < 512u; i++) p[i] = 0u;

    /* Map DMA ch 0 -> PaRAM 0, ch 1 -> PaRAM 1; route both to Queue 0, Region 1 */
    EDMA_DCHMAP(0u) = (0u << 5);
    EDMA_DCHMAP(1u) = (1u << 5);
    EDMA_DRAE1     |= 0x00000003u;
    EDMA_DMAQNUM0  &= ~0x000000FFu;
    EDMA_EECR1      = 0x00000003u;
    EDMA_IECR1      = 0x00000003u;
    EDMA_ECR1       = 0x00000003u;
    EDMA_SECR1      = 0x00000003u;
    EDMA_EMCR       = 0x00000003u;
    EDMA_ICR1       = 0x00000003u;

    const uint16_t words_block = (uint16_t)(AUDIO_BLOCK_FRAMES * 2u); /* 128 words = 64 stereo frames */

    /* Exact stock ELZ_1 play PaRAMs 32/33 (RX, 0x4400/0x4420) and 34/35 (TX, 0x4440/0x4460) */
    const uint32_t rx_opt = 0x00100201u;
    write_param(0u,  rx_opt, MCASP0_DMA_PORT, L1D_RX_PING, 4u, words_block - 1u, 0, 4, 0x4420u);
    write_param(32u, rx_opt, MCASP0_DMA_PORT, L1D_RX_PING, 4u, words_block,      0, 4, 0x4420u);
    write_param(33u, rx_opt, MCASP0_DMA_PORT, L1D_RX_PONG, 4u, words_block,      0, 4, 0x4400u);

    const uint32_t tx_opt = 0x00001202u;
    write_param(1u,  tx_opt, L1D_TX_PING, MCASP0_DMA_PORT, 4u, words_block - 1u, 4, 0, 0x4460u);
    write_param(34u, tx_opt, L1D_TX_PING, MCASP0_DMA_PORT, 4u, words_block,      4, 0, 0x4460u);
    write_param(35u, tx_opt, L1D_TX_PONG, MCASP0_DMA_PORT, 4u, words_block,      4, 0, 0x4440u);

    /* Enable RX completion interrupt (TCC 0) in Shadow Region 1 */
    EDMA_IESR1 = 0x00000001u;
}

static void mcasp0_init_and_start(void) {
    /* 1. Reset McASP0 RX & TX and ensure AFIFO is bypassed (exact stock) */
    MCASP0_RGBLCTL  = 0u;
    MCASP0_XGBLCTL  = 0u;
    MCASP0_WFIFOCTL = 0u;
    MCASP0_RFIFOCTL = 0u;
    a_delay_us(100u);

    /* 2. Exact stock I2S 32-bit 2-slot format (ref_04-hardware-access.md & 0xC27D1878) */
    MCASP0_RMASK     = 0xFFFFFFFFu;
    MCASP0_XMASK     = 0xFFFFFFFFu;
    MCASP0_RFMT      = 0x000180F0u; /* RDATDLY=1, RRVRS=1 (MSB), RSSZ=32b, RBUSEL=0 (DMA) */
    MCASP0_XFMT      = 0x000180F0u;
    MCASP0_AFSRCTL   = 0x00000110u; /* 2-slot I2S, 1-word FS, external FS */
    MCASP0_AFSXCTL   = 0x00000110u;
    MCASP0_ACLKRCTL  = 0x00000000u; /* synchronous with TX */
    MCASP0_ACLKXCTL  = 0x00000080u; /* CLKXP=1, ASYNC=0, external BCLK */
    MCASP0_AHCLKRCTL = 0x00000000u;
    MCASP0_AHCLKXCTL = 0x00000000u;
    MCASP0_RCLKCHK   = 0x00FF0005u;
    MCASP0_XCLKCHK   = 0x00FF0005u;
    MCASP0_RTDM      = 0x00000003u; /* slots 0 & 1 */
    MCASP0_XTDM      = 0x00000003u;
    MCASP0_RINTCTL   = 0x00000000u;
    MCASP0_XINTCTL   = 0x00000000u;
    MCASP0_SRCTL0    = 0x00000001u; /* AXR0 = TX (ELZ_1 play verified 0xC27D1986!) */
    MCASP0_SRCTL1    = 0x00000002u; /* AXR1 = RX (ELZ_1 play verified 0xC27D1976!) */
    MCASP0_PFUNC     = 0x00000000u; /* McASP function */
    MCASP0_PDIR      = 0x00000001u; /* AXR0 output, AXR1 & all clocks inputs (0xC27D19A2) */
    MCASP0_AMUTE     = 0x00000000u;

    /* 3. Release high-frequency clock dividers */
    MCASP0_RGBLCTL |= 0x0002u; /* RHCLKRST */
    for (volatile uint32_t g = 0; g < 100000u && !(MCASP0_GBLCTL & 0x0002u); g++) {}
    MCASP0_XGBLCTL |= 0x0200u; /* XHCLKRST */
    for (volatile uint32_t g = 0; g < 100000u && !(MCASP0_GBLCTL & 0x0200u); g++) {}

    /* 4. Enable EDMA3 CC0 ch 0 (RX) & ch 1 (TX) events before releasing serializers */
    EDMA_EESR1 = 0x00000003u;

    /* 5. Clear status & release serializers */
    MCASP0_RSTAT = 0xFFFFu;
    MCASP0_XSTAT = 0xFFFFu;

    MCASP0_RGBLCTL |= 0x0004u; /* RSRCLR */
    for (volatile uint32_t g = 0; g < 100000u && !(MCASP0_GBLCTL & 0x0004u); g++) {}
    MCASP0_XGBLCTL |= 0x0400u; /* XSRCLR */
    for (volatile uint32_t g = 0; g < 100000u && !(MCASP0_GBLCTL & 0x0400u); g++) {}

    /* 6. Wait for EDMA to service initial XDATA request (exact stock 0xC27D1A40!) */
    for (volatile uint32_t g = 0; g < 200000u && (MCASP0_XSTAT & 0x0020u); g++) {}

    /* 7. Release state machines & frame syncs */
    MCASP0_RGBLCTL |= 0x0008u; /* RSMRST */
    for (volatile uint32_t g = 0; g < 100000u && !(MCASP0_GBLCTL & 0x0008u); g++) {}
    MCASP0_RGBLCTL |= 0x0010u; /* RFRST */
    for (volatile uint32_t g = 0; g < 100000u && !(MCASP0_GBLCTL & 0x0010u); g++) {}

    MCASP0_XGBLCTL |= 0x0800u; /* XSMRST */
    for (volatile uint32_t g = 0; g < 100000u && !(MCASP0_GBLCTL & 0x0800u); g++) {}
    MCASP0_XGBLCTL |= 0x1000u; /* XFRST */
    for (volatile uint32_t g = 0; g < 100000u && !(MCASP0_GBLCTL & 0x1000u); g++) {}
}

void audio_hal_mute(int mute) {
    uint32_t m = mute ? 1u : 0u;
    agpio_out(1u, 0u,  m);
    agpio_out(1u, 10u, m);
    codec_write(43u, mute ? 0x80u : 0x00u);
    codec_write(44u, mute ? 0x80u : 0x00u);
}

void audio_hal_set_input_gain(uint8_t pga_half_db, uint8_t micbias_on) {
    if (pga_half_db > 110u) pga_half_db = 110u; /* up to +55.0 dB low-noise hardware mic preamp! */
    codec_write(15u, pga_half_db);
    codec_write(16u, pga_half_db);
    codec_write(25u, micbias_on ? 0x80u : 0x00u);
}

int audio_hal_poll_hp_detect(void) {
    /* Exact stock ELZ_1 play 0xC288B540 -> 0xC288B558 -> 0xC28A2604:
     * GP1[2] = Bank Pair 0, bit 18 (16 + 2). When HP state changes, update Reg 64 & 71 trim! */
    int hp = (int)((GPIO_IN(0u) >> 18) & 1u);
    if (hp != g_hp_detect_prev) {
        g_hp_detect_prev = hp;
        uint8_t reg_val = hp ? 0x80u : 0x81u; /* 0.0 dB vs -0.5 dB exact stock trim */
        codec_write(64u, reg_val);
        codec_write(71u, reg_val);
    }
    return hp;
}

interrupt void edma_audio_isr(void) {
    uint32_t ipr = EDMA_IPR1;
    if (!(ipr & 1u)) {
        /* Guard against spurious Event 8 trigger: never double-run audio callback! */
        INTC_EVTCLR0 = (1u << 8);
        return;
    }
    EDMA_ICR1 = 1u;
    INTC_EVTCLR0 = (1u << 8);

    g_audio_status.isr_blocks++;
    g_audio_status.last_xstat = MCASP0_XSTAT;
    g_audio_status.last_rstat = MCASP0_RSTAT;

    /* Determine which ping/pong buffer just completed from PaRAM 0 LINK field:
     * After ping (PaRAM 64) finishes, PaRAM 0 reloads from PaRAM 65 (whose LINK is 0x4800),
     * so LINK == 0x4800 means ping just finished (use PING while DMA fills PONG).
     * After pong (PaRAM 65) finishes, PaRAM 0 reloads from PaRAM 64 (whose LINK is 0x4820),
     * so LINK == 0x4820 means pong just finished (use PONG while DMA fills PING). */
    uint32_t rx_link = EDMA_PARAM(0u)[5] & 0xFFFFu;
    uint32_t tx_link = EDMA_PARAM(1u)[5] & 0xFFFFu;
    const int32_t *rx = (const int32_t *)((rx_link == 0x4400u) ? L1D_RX_PING : L1D_RX_PONG);
    int32_t *tx       = (int32_t *)      ((tx_link == 0x4440u) ? L1D_TX_PING : L1D_TX_PONG);

    if (g_audio_cb) {
        /* Nested INT4 LED preemption (TI C674x SPRUFE8B §5.6):
         * Save IRP, ITSR, and IER, mask everything except INT4 (0.08 us zero-SPLOOP 3 kHz LED scan)
         * + NMI, then re-enable GIE during audio DSP so LEDs never flicker at ANY DSP load (0..95%)! */
        uint32_t saved_irp  = IRP;
        uint32_t saved_itsr = ITSR;
        uint32_t saved_ier  = IER;
        IER = (saved_ier & (1u << 4)) | (1u << 1);
        _restore_interrupts(CSR | 1u);
        g_audio_cb(rx, tx, AUDIO_BLOCK_FRAMES);
        (void)_disable_interrupts();
        IER  = saved_ier;
        ITSR = saved_itsr;
        IRP  = saved_irp;
    }

    if (EDMA_IPR1 & 1u) {
        EDMA_IEVAL1 = 1u;
    }
}

void audio_hal_debug_regs(uint32_t *gbl, uint32_t *xstat, uint32_t *ipr1, uint32_t *xcnt, uint32_t *bcnt) {
    *gbl   = MCASP0_GBLCTL;
    *xstat = MCASP0_XSTAT;
    *ipr1  = EDMA_IPR1;
    *xcnt  = (MCASP0_XCLKCHK >> 16) & 0xFFu;
    *bcnt  = (EDMA_PARAM(0u)[2] >> 16) & 0xFFFFu;
}

int audio_hal_init(elz_audio_cb_t cb) {
    TSCL = 0u; /* Ensure C674x 456 MHz cycle counter is running for accurate I2C0 delays */
    g_audio_cb = cb;
    g_audio_status.i2c_writes_ok  = 0;
    g_audio_status.i2c_writes_err = 0;
    g_audio_status.isr_blocks     = 0;
    g_audio_status.last_xstat     = 0;
    g_audio_status.last_rstat     = 0;

    /* 1. Unlock SYSCFG0 & mux Audio GPIOs, I2C0, and McASP0 (exact stock!) */
    KICK0R = 0x83E70B13u;
    KICK1R = 0x95A4F1E0u;

    /* Audio GPIOs + I2C0:
     * PINMUX4[31:28]=8 (GP1[0] mute1), [23:20]=8 (GP1[2] HP det), [15:8]=0x22 (I2C0 SCL/SDA)
     * PINMUX2[31:24]=0x11 (McASP0 AXR13/14), [23:20]=4 (GP1[10] mute2!)
     * PINMUX0[27:0]=0x1111111 (McASP0 clocks/FS)
     * PINMUX18[11:8]=8 (GP8[15] amp enable, active low) — preserve LCD & GP8[14]/GP8[10]! */
    PINMUX(0)  = (PINMUX(0)  & 0xF0000000u) | 0x01111111u;
    PINMUX(2)  = (PINMUX(2)  & 0x000FFFFFu) | 0x11400000u;
    PINMUX(4)  = (PINMUX(4)  & 0x0F0F00FFu) | 0x80802200u;
    PINMUX(18) = (PINMUX(18) & 0xFFFFF0FFu) | 0x00000800u;
    SYSCFG1_PUPD &= ~(1u << 5);

    /* Start muted; pulse active-low AIC3106 codec reset on GP8[15] (0 -> 1, stock 0xC27A5FE4!) */
    agpio_out(1u, 0u,  1u);
    agpio_out(1u, 10u, 1u);
    agpio_out(8u, 15u, 0u);
    a_delay_ms(5u);
    agpio_out(8u, 15u, 1u);
    a_delay_ms(10u);

    /* 2. Enable PSC clocks for EDMA3 CC0/TC0/TC1 and McASP0 */
    psc0_enable(0u); /* EDMA3 CC0 */
    psc0_enable(1u); /* EDMA3 TC0 */
    psc0_enable(2u); /* EDMA3 TC1 */
    psc1_enable(7u); /* McASP0 */

    /* 3. Init I2C0 and program TLV320AIC3106 (codec starts generating 48 kHz BCLK/WCLK!) */
    i2c0_init();
    aic3106_init_elz1();
    a_delay_ms(20u);

    /* 4. Route INTC Event 8 (EDMA3_0_CC0_INT1) -> CPU INT5 and enable INT5 BEFORE starting McASP0! */
    INTC_INTMUX1 = (INTC_INTMUX1 & 0xFFFF00FFu) | (8u << 8);
    INTC_EVTCLR0 = (1u << 8);
    ICR = (1u << 5);
    IER |= (1u << 5) | (1u << 1);
    CSR |= 1u;

    /* 5. Configure EDMA3 CC0 ping-pong and start McASP0 */
    edma_audio_setup();
    mcasp0_init_and_start();
    EDMA_IEVAL1 = 1u;

    /* 7. Wait for AIC3106 pop-reduction ramp-up, then unmute hardware! */
    a_delay_ms(900u);
    agpio_out(1u, 0u,  0u);
    agpio_out(1u, 10u, 0u);

    return (g_audio_status.i2c_writes_err == 0) ? 0 : -1;
}
