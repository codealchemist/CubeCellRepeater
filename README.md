# CubeCellRepeater

A simple Meshtastic packet repeater for the Heltec CubeCell (ASR650x) LoRa modules.

This project is not affiliated with or endorsed by the [Meshtastic project](https://www.meshtastic.org). Portions of the Meshtastic firmware source were used for compatibility. (c) Copyright Meshtastic Project (and others).

## Hardware

Any Heltec CubeCell LoRa node: https://github.com/HelTecAutomation/ASR650x-Arduino/

## Building

Intended for use with [PlatformIO](https://platformio.org/). Default environment is `cubecell_board`.

Serial monitor speed: **115200 baud**.

For ANSI color output, use PlatformIO's terminal monitor (`pio device monitor`) rather than the VSCode Serial Monitor extension. `monitor_filters = direct` is already set in `platformio.ini`.

## How it works

- Listens for LoRa packets and repeats each unseen packet with `hop_limit` decremented by 1
- Packets with `hop_limit == 0` are not repeated
- The last 64 packet IDs are stored to prevent re-repeating the same packet
- Up to 8 packets can queue for transmission simultaneously

> **Note:** Re-sending packets causes the original sender to assume the packet is in the mesh, even if no other node is in range of the repeater.

## Tested devices

[CubeCell HTCC-AB02A](https://heltec.org/project/htcc-ab02a/)

## Configuration

All user-facing configuration is in `src/main.h` and `src/channel_psks.h`.

### Channel (`src/channel_psks.h`)

Add your channel name and base64 PSK to the lookup table:

```c
static const ChannelPSKEntry CHANNEL_PSKS[] = {
  { "MyChannel", "<base64 PSK from Meshtastic app>" },
  { "LongFast",  "AQ==" },  // Meshtastic default
};
```

Set `CC_CHANNEL_NAME` in `main.h` to match the channel name you want to use.
The PSK is used to compute the channel hash for filtering. Use the channel sharing URL from the Meshtastic app to obtain the base64 PSK.

### Feature flags (`src/main.h`)

| Define               | Default           | Description                                                      |
| -------------------- | ----------------- | ---------------------------------------------------------------- |
| `CC_CHANNEL_NAME`    | `"YOUR_CHANNEL"`  | Channel name to use (must match an entry in `channel_psks.h`)    |
| `CC_CHANNEL_FILTER`  | `true`            | Only repeat packets matching the configured channel's hash       |
| `CC_MONITOR_ONLY`    | `false`           | Receive and log packets without transmitting                     |
| `CC_PACKET_LOG`      | `true`            | Log per-packet info to serial (from/to/RSSI/SNR/hop/status)      |
| `CC_COLOR_LOG`       | `true`            | Colorize packet status in serial output (requires ANSI terminal) |
| `SILENT`             | _(commented out)_ | Suppress all serial output                                       |
| `CC_SIGNAL_NEOPIXEL` | _(active)_        | Blink RGB LED green on RX, red on TX (HTCC-AB02)                 |
| `CC_SIGNAL_GPIO13`   | _(commented out)_ | Use GPIO13 LED instead (HTCC-AB02A)                              |

### Radio settings

```c
#define CC_MY_REGION      meshtastic_Config_LoRaConfig_RegionCode_ANZ
#define CC_MY_LORA_PRESET meshtastic_Config_LoRaConfig_ModemPreset_LONG_FAST
#define CC_LORA_USE_PRESET true   // set false to use manual BW/SF/CR below
#define CC_MY_LORA_FREQ   919.875 // override frequency (MHz), 0 to calculate from channel slot
#define CC_MY_LORA_POWER  20      // TX power in dBm (0 = region max)
#define CC_MAX_POWER      22      // hard cap; CubeCell absolute max is 22 dBm
```

### Serial log format

Each received packet logs one line:

```
[PKT] id=7D3A1308 from=49B79878 to=FFFFFFFF ch=85 hop=3/3 next=00 relay=78 RSSI=-20 SNR=5 len=12 [REPEAT]
```

Status tags and their meaning:

| Tag          | Meaning                                   |
| ------------ | ----------------------------------------- |
| `[REPEAT]`   | Packet queued for retransmission          |
| `[SEEN]`     | Packet ID already in cache, ignored       |
| `[HOP0]`     | hop_limit was 0, not repeated             |
| `[FILTERED]` | Channel hash does not match, not repeated |

A `----` separator follows each packet. A `====` separator follows a successful transmission.

With `CC_COLOR_LOG true`, status tags are color-coded (green/yellow/red) — requires an ANSI-capable terminal.

## Supported regions

| Region                  | Code                                              |
| ----------------------- | ------------------------------------------------- |
| United States           | `meshtastic_Config_LoRaConfig_RegionCode_US`      |
| EU 433 MHz              | `meshtastic_Config_LoRaConfig_RegionCode_EU_433`  |
| EU 868 MHz              | `meshtastic_Config_LoRaConfig_RegionCode_EU_868`  |
| China                   | `meshtastic_Config_LoRaConfig_RegionCode_CN`      |
| Japan                   | `meshtastic_Config_LoRaConfig_RegionCode_JP`      |
| Australia / New Zealand | `meshtastic_Config_LoRaConfig_RegionCode_ANZ`     |
| Korea                   | `meshtastic_Config_LoRaConfig_RegionCode_KR`      |
| Taiwan                  | `meshtastic_Config_LoRaConfig_RegionCode_TW`      |
| Russia                  | `meshtastic_Config_LoRaConfig_RegionCode_RU`      |
| India                   | `meshtastic_Config_LoRaConfig_RegionCode_IN`      |
| New Zealand 865 MHz     | `meshtastic_Config_LoRaConfig_RegionCode_NZ_865`  |
| Thailand                | `meshtastic_Config_LoRaConfig_RegionCode_TH`      |
| Ukraine 433 MHz         | `meshtastic_Config_LoRaConfig_RegionCode_UA_433`  |
| Ukraine 868 MHz         | `meshtastic_Config_LoRaConfig_RegionCode_UA_868`  |
| Malaysia 433 MHz        | `meshtastic_Config_LoRaConfig_RegionCode_MY_433`  |
| Malaysia 919 MHz        | `meshtastic_Config_LoRaConfig_RegionCode_MY_919`  |
| 2.4 GHz (SX128x only)   | `meshtastic_Config_LoRaConfig_RegionCode_LORA_24` |

## Modem presets

LongFast is the Meshtastic default and recommended starting point.

| Preset                                                           |
| ---------------------------------------------------------------- |
| `meshtastic_Config_LoRaConfig_ModemPreset_SHORT_FAST`            |
| `meshtastic_Config_LoRaConfig_ModemPreset_SHORT_SLOW`            |
| `meshtastic_Config_LoRaConfig_ModemPreset_MEDIUM_FAST`           |
| `meshtastic_Config_LoRaConfig_ModemPreset_MEDIUM_SLOW`           |
| `meshtastic_Config_LoRaConfig_ModemPreset_LONG_FAST` _(default)_ |
| `meshtastic_Config_LoRaConfig_ModemPreset_LONG_MODERATE`         |
| `meshtastic_Config_LoRaConfig_ModemPreset_LONG_SLOW`             |
| `meshtastic_Config_LoRaConfig_ModemPreset_VERY_LONG_SLOW`        |
