# Sonicware ELZ_1 play — Verified Hardware & Firmware Map

Derived directly from static disassembly (`TI dis6x -mv6740`) of stock `ELZ_1_play_V3_1_149.zip` (`ELZ_1 play.bin`) and cross-referenced with `seawaffle/smpltrek-re` C6748 documentation.

---

## 1. SoC, Clocks & Memory Map

| Property | Verified Value |
| :--- | :--- |
| **Processor** | **TI TMS320C6748** (32-bit floating-point C674x VLIW DSP, Little Endian) |
| **CPU Clock (PLL0_SYSCLK1)** | **456 MHz** (configured by `bmtd` bootloader) |
| **Peripheral Clock (PLL0_SYSCLK2 / ASYNC3)** | **228 MHz** (`0x0D970100` across LCDC, MMCSD0, SPI, eHRPWM1) |
| **Oscillator (PLL0_AUXCLK)** | **24 MHz** (Timer64P0/P1, I2C0, USB0 PHY) |
| **Audio MCLK (External)** | **24.576 MHz** into TLV320AIC3106 codec (codec is I2S master) |
| **DDR2 SDRAM** | **128 MiB** (`0xC0000000` – `0xC7FFFFFF`), verified by `.cinit` zeroing `0xC4000000..0xC7FFFC08` (64 MiB audio bank) + `0xC0000000..0xC3E01F02` |
| **On-Chip SRAM** | **256 KiB L2** (`0x11800000`–`0x1183FFFF`), **32 KiB L1D** (`0x11F00000`–`0x11F07FFF`, split 16 KiB cache + 16 KiB RAM in stock) |
| **SPI NOR Flash (SPI0)** | **16 MiB** (`0x00000000`–`0x00FFFFFF`): `bmtd` (`0x00000000`–`0x0003FFFF`), `mmtd` (`0x00040000`+), `pmtd` (`0x008C2000`–`0x00F15B9C`) |

### Bootloader Hand-over State & Cache Rules
- `bmtd` loads `mmtd` sections from Flash `0x00040000` straight to their DDR2 virtual addresses and jumps to `entry` **without flushing/invalidating caches**.
- At entry: `L2CFG = 0` (256 KiB RAM), `L1PCFG = 4` (32 KiB cache), `L1DCFG = 3` (16 KiB cache + 16 KiB RAM).
- Custom `_c_int00` startup MUST invalidate L1P, writeback-invalidate L1D, enable MAR `192..199` (`0x01848300`–`0x0184831C`, covering full 128 MiB DDR2 `0xC0000000..0xC7FFFFFF` — leave non-cached or explicit WB-INV for DMA buffers), set `ISTP` to our 512-byte aligned `.vecs`, and unlock `SYSCFG0` (`KICK0R = 0x83E70B13`, `KICK1R = 0x95A4F1E0`).

---

## 2. Firmware Container & CRC-32 Integrity (`cmtd` / `mmtd` / `pmtd`)

- **Family Word (`cmtd+0x10`)**: `8` (`ELZ_1 play`)
- **Flags (`cmtd+0x0C`)**: `0` (bit 0 = skip version check)
- **Integrity Formula (3-for-3 verified on V3.1.149)**:
  ```python
  crc = zlib.crc32(image[:8] + b"\x00\x00\x00\x00" + image[12:], seed) & 0xFFFFFFFF
  ```
- **Verified `elz1play` Seeds**:
  - `cmtd`: `0xF21764BC`
  - `pmtd`: `0x09528EF7`
  - `mmtd`: `0x2F06AE24`
- **Reseal Order**: Always seal child (`mmtd`) **first**, then outer `cmtd`. Use **system-only** containers (1 descriptor, type `3` = `mmtd`) so stock `pmtd` presets and `bmtd` bootloader are never touched.
- **Safety Rule**: Never include type `1` (`bmtd`), `4`, or `5`, and never write to SPI0 Flash from custom firmware. Always power via AC adapter (no batteries) during bring-up so a hung image can be power-cycled cleanly into boot-time `SYSTEM UPDATE` (hold **`[SYNTH]` + `POWER`** on ELZ_1 play — verified on device, `BOOT v1.0.6`, `PRESET v2.0.24`).

---

## 3. Display — 240×320 16-bit RGB565 via LCDC LIDD + eHRPWM1 Backlight

- **Controller**: C6748 LCDC (`0x01E13000`, PSC1 module `16`) in **LIDD ASYNC_MPU80** mode (`LIDD_CTRL` mode = `3`).
- **PINMUX**:
  - `PINMUX16..19` (`0x01C14160`–`0x01C1416C`): mode `2` (`LCD_D[15:0]`, `LCD_PCLK`, `LCD_HSYNC`, `LCD_VSYNC`, `LCD_AC_ENB_CS`).
  - `PINMUX18` nibble 3 = `8` (`GP8[14]`, pin 143) — **Active-Low LCD Reset** (drive low, wait 10 ms, drive high).
- **Clock & Timing**:
  - `LIDDClkConfig(0x01E13000, 15_000_000, 228_000_000)` → `CLKDIV = 15` (15.2 MHz).
  - `LIDDCSTimingConfig(CS0, 0x00220045)` (W_SU=0, W_STROBE=1, W_HOLD=1, R_SU=0, R_STROBE=1, R_HOLD=1, TA=1).
  - `LIDDDMACSSet(0)`, `LCDDMA_CTRL = 0x44` (burst 16, little-endian).
- **MIPI DCS Panel Init Sequence** (`LIDD_CS0_ADDR` / `LIDD_CS0_DATA`):
  1. Cmd `0x11` (Sleep Out) → wait 120 ms
  2. Cmd `0x36`, Data `0x40` (MADCTL)
  3. Cmd `0x3A`, Data `0x5555` (16-bit RGB565)
  4. Cmd `0x29` (Display On)
- **Framebuffer Geometry & Flush (Verified on hardware + stock `0xC2629F6C` / `0xC267AF08`)**:
  - Size: `0x25800` bytes (`153,600 B` = `240 × 320 × 2`).
  - **Row-major `240 × 320` upright layout** (matching stock `"SYSTEM INFORMATION"`): `pixel(x, y) = fb[y * 240 + x]` (`0 <= x < 240`, `0 <= y < 320`), RGB565 little-endian.
  - Note: Using `fb[x * 240 + y]` rotates the UI 90° CCW relative to the physical panel (observed on Gate 1 v5).
  - Flush: L1D/L2 cache writeback (`L2WIBAR`/`L2WIWC`) `0x25800` bytes → Cmd `0x2C` (RAMWR) → `LCDDMA_FB0_BASE = fb`, `LCDDMA_FB0_CEILING = fb + 0x257FE` → `LIDD_CTRL |= (1<<8)` → poll `LCD_STAT` bit 8 (`EOF0`) → clear bit 8 → poll bit 0 (`DONE`).
- **Backlight (`eHRPWM1`, `0x01F02000`)**:
  - PSC1 module `17` ON (`0xC2897A58`).
  - `PINMUX5` (`0x01C14134`) nibble 0 = `2` (`EPWM1A`); `CFGCHIP1` (`0x01C14180`) bit 12 (`TBCLKSYNC`) = `1`.
  - Base clock `228 MHz`, timebase `22.8 MHz`, PWM duty updated via `CMPA`/`CMPB` (`0xC2897A00`).

---

## 4. Audio — TLV320AIC3106 (I2C0) + McASP0 + EDMA3 CC0

- **Codec**: TI **TLV320AIC3106** on **I2C0** (`0x01C22000`, `PINMUX4` nibbles 2,3 = `2`, 100 kHz from 24 MHz AUXCLK, slave address **`0x18`**).
- **Clocking**: Codec is I2S master (48 kHz from external 24.576 MHz MCLK: `reg3=0xA2` [PLL on, P=2], `reg4=0x20` [J=8], `reg5=0`, `reg6=0`, `reg7=0x0A`, `reg8=0xD0`, `reg9=0x37` [I2S 32-bit], `reg10=0`).
- **ELZ_1 play Output Routing** (all drivers enabled via DAC_L1/R1 mixer path; `reg41` left at reset `0x00`):
  - `reg37 = 0xC0` (L/R DAC power on), `reg42 = 0x9C` (pop reduction)
  - `reg47 = 0x80`, `reg51 = 0x09` (HPLOUT), `reg64 = 0x80`, `reg65 = 0x09` (HPROUT)
  - `reg54 = 0x80`, `reg58 = 0x09` (HPLCOM), `reg71 = 0x80`, `reg72 = 0x09` (HPRCOM)
  - `reg82 = 0x80`, `reg86 = 0x0B` (LEFT_LOP/M), `reg92 = 0x80`, `reg93 = 0x0B` (RIGHT_LOP/M)
  - Unmute: `reg43 = 0x00`, `reg44 = 0x00` (mute = `0x80`).
- **Aux In (ADC)**: `LINE1L` (`reg19=0x84`) / `LINE1R` (`reg22=0x84`), PGA unmute `reg15=0`, `reg16=0`, programmable HPF `reg12=0x50` / `reg107=0xC0`.
- **McASP0 (`0x01D00000`, DMA port `0x01D02000`, PSC1 module `7`)**:
  - `PINMUX0` nibbles `0..6 = 1`, `PINMUX2` nibbles `6,7 = 1` (`AXR0` TX, `AXR1` RX — differs from SmplTrek's `AXR13`/`AXR14`!).
  - I2S 2-slot 32-bit MSB-first, 1-bit delay (`RFMT=XFMT=0x000180F0`, `AFSRCTL=AFSXCTL=0x110`, `ACLKXCTL=0x80`, `RTDM=XTDM=3`, **`SRCTL0=1` (TX)**, **`SRCTL1=2` (RX)**, **`PDIR=0x00000001`**).
  - Even 32-bit words = **Left**, Odd 32-bit words = **Right** (signed 32-bit PCM, `float * 2^31`).
- **EDMA3 CC0 (`0x01C00000`, Interrupt 5 / Event 8)**:
  - **Block size**: **64 stereo frames** (`128` 32-bit words = `512` bytes per buffer, **1.33 ms latency @ 48 kHz**).
  - Channel 0 (McASP RX) ping-pong PaRAM sets `32` & `33` → L1D RAM `0x11F00E50` / `0x11F01050`.
  - Channel 1 (McASP TX) ping-pong PaRAM sets `34` & `35` → L1D RAM TX ping/pong buffers.

---

## 5. Power, Audio Control, Input Matrix & Storage GPIOs

| Signal | GPIO Pin (1-based ID) | Direction | Verified Role |
| :--- | :--- | :--- | :--- |
| **Power Shutdown Pulse** | `GP1[7]` (`24`) | Output (init `0`) | Pulsed `1 → 0` (1 ms) on shutdown (`0xC282B540`) — **never pulse unless shutting down!** |
| **Power Hold / Control** | `GP1[1]` (`18`) | Output (init `0`) | Driven `0` at end of shutdown (`0xC282B568`) |
| **Power Button** | `GP1[3]` (`20`) | Input | Power key state (`0xC282B5F0`) |
| **AC / Battery Detect** | `GP4[14]` (`79`) | Input | `1` = AC Adaptor, `0` = Battery (`0xC282B520`) |
| **Audio Mute 1 / 2** | `GP1[0]` (`17`), `GP1[10]` (`27`) | Output | Driven `1` during mute/shutdown, `0` when active (`0xC288B420`, `0xC288B444`) |
| **Headphone Detect** | `GP1[2]` (`19`) | Input | Read at `0xC288B540` to switch speaker/headphone path |
| **Codec Reset (AIC3106)** | `GP8[15]` (`144`) | Output | Active-low codec reset (`0xC288B598`): pulse `0` (2 ms) then drive **`1`** before I2C0 init (`0xC27A5FE4`) |
| **LCD Reset** | `GP8[14]` (`143`) | Output | Active-low display reset (`0xC27C3AC0`) |
| **ControlScan Row Strobe** | `GP0[5..6]` (`6..7`) | Output | 2-row active-high strobe for panel buttons (`0xC28BBE80`, `PINMUX1` bits 11:4 = `0x88`) |
| **ControlScan Columns (incl. `FN`)** | `GP6[1..15]`, `GP8[10]` | Input | 16 column bits per row (`0xC28BBE40`): `(GP6 & 0xFFFE) \| ((GP8 >> 10) & 1)`. `PINMUX13=0x88888888`, `PINMUX14[7:0]=0x88`, `PINMUX16[7:4]=8`, `PINMUX18[31:28]=8`, `PINMUX19[23:8]=0x8888` |
| **5 Rotary Encoders** | `GP2[0..9]` | Input | Direct quadrature inputs (`0xC285E168..0xC285E268`): `enc[i] = (GP2 >> (2*i)) & 3` for `i = 0..4`. `PINMUX6 = 0x88888888`, `PINMUX5[31:24] = 0x88` |
| **37-Key Keyboard Rows** | `GP0[0..4]` (`1..5`) | Output | 5-row active-high strobe for 37-key velocity keyboard (`0xC288F384`, `PINMUX1[31:12] = 0x88888`) |
| **37-Key Keyboard Columns** | `GP3[0..15]` | Input | 16 column bits per row (80 contacts = 37 keys × 2 velocity contacts): `PINMUX7=0x88888888`, `PINMUX8=0x88888888`, clear `SYSCFG1.PUPD_ENA` (`0x01E2C00C`) bits 16..17 |
| **Volume Rotary Knob** | *(Analog pot)* | Analog | Pure hardware analog potentiometer in audio output stage (no DSP GPIO/ADC/UART/SPI connection) |
| **LED Matrix DMA** | `GP4[8..13]` (6 rows, **active-low**), `GP5[0..14]` (15 cols, **active-high**) | Output | **29 RGB LEDs (`idx 0..28`, `row=idx/5`, `col=(idx%5)*3`)**. **Verified channel order**: `col+0 = BLUE`, `col+1 = RED`, `col+2 = GREEN`. `PINMUX9[31:8]=0x888888`, `PINMUX11[31:4]=0x8888888`, `PINMUX12=0x88888888`, `DIR45 &= ~0x7FFF3F00`. Disable rows: `SET_DATA45=0x3F00`; write cols: `*(uint16_t*)0x01E26066 = mask15`; enable row `r`: `CLR_DATA45 = 1<<(8+r)`. |

### Verified Faceplate Button & RGB LED Table (Hardware-Verified via `hw_mapper`)
- **`R6` (`scan_panel_row(1)`)**: `B0..B6` = Left View Btns 1..7 (LEDs `0..6`), `B7` = Menu (LED `7`), `B9` = `MEM` (LED `8`), `BA` = `PTN` (LED `9`), `BB` = `LOOP` (LED `10`), `BC` = `-` (LED `11`), `BD` = `+` (LED `12`).
- **`R5` (`scan_panel_row(0)`)**: `B0` = `SAVE` (LED `13`), `B1` = `CLR` (LED `14`), `B2` = `OK` (LED `15`), `B3` = `MUTE` (LED `16`), `B4` = `PLAY PTN` (LED `17`), `B5` = `X` (LED `18`), `B6` = `Y` (LED `19`), `B7` = `METRONOME` (LED `20`), `B8..BB` = Tracks `1..4` (LEDs `21..24`), `BC` = `ALL` (LED `25`), `BD` = `OCT-` (LED `26`), `BE` = `OCT+` (LED `27`), `BF` = `FN` (LED `28`).
- **37-Key Velocity Keyboard**: Chromatic `0..36` (`C3..C6` = MIDI `48..84`), 2 velocity contacts per key (`pair*2`, `pair*2+1`).
- **5 Rotary Encoders (`GP2[0..9]`)**: Exact 4 quadrature edges per physical detent click (`E0..E4`).
| **SD Card (MMCSD0)** | `0x01C40000` (PSC0 mod `5`, Int 11 / Ev 15) | Peripheral | `PINMUX10 = 0x88222222` (`GP4[0]` CD active-low, `GP4[1]` in, DAT0-3/CMD/CLK). 228 MHz clock: init `MMCCLK = 0x038E` (`DIV4=1, CLKRT=142` = 398.6 kHz), data `MMCCLK = 0x0104` (`DIV4=0, CLKRT=4` = 22.8 MHz) |
| **MIDI DIN (UART0)** | `0x01C42000` (PSC0 mod `9`, Int 9 / Ev 38) | Peripheral | `PINMUX3` nibbles 4,5 = `2`; divisor for 31,250 baud from 228 MHz (`228e6 / (16 * 31250) = 456`) |
| **USB OTG (USB0)** | `0x01E00000` (PSC1 mod `1`, Int 12 / Ev 19) | Peripheral | USB Audio + USB MIDI + MSC |
| **System Tick** | `TIMER64P0` (`0x01C20000`, Int 14 / Ev 4) | Peripheral | 24 MHz AUXCLK, `PRD12 = 24000` (1 ms tick) |
