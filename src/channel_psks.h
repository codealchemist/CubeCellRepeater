// channel_psks.h
#ifndef CHANNEL_PSKS_H
#define CHANNEL_PSKS_H

typedef struct {
  const char *name; // channel name
  const char *b64;  // base64 PSK string
} ChannelPSKEntry;

// Add channel-specific PSKs here. Keep values as base64 strings.
static const ChannelPSKEntry CHANNEL_PSKS[] = {
  { "YOUR_CHANNEL", "YOUR_PSK" },
  // Default/public channel entry (Meshtastic default "AQ==")
  { "LongFast", "AQ==" },
  // Add more entries as needed
};

static const size_t CHANNEL_PSKS_COUNT = sizeof(CHANNEL_PSKS) / sizeof(CHANNEL_PSKS[0]);

#endif // CHANNEL_PSKS_H
