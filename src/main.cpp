#include <main.h>
#include "channel_psks.h"

// Decode base64 into raw bytes. Returns decoded length or -1 on error.
static int base64_decode_to_buf(const char *src, uint8_t *dst, size_t dstlen) {
  if (!src || !dst) return -1;
  size_t srclen = 0;
  while (src[srclen]) srclen++;
  uint32_t acc = 0;
  int bits = 0;
  size_t out = 0;
  auto val = [](char c)->int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    if (c == '=') return -2;
    return -1;
  };

  for (size_t i = 0; i < srclen; i++) {
    int v = val(src[i]);
    if (v == -1) continue; // ignore whitespace
    if (v == -2) break; // padding
    acc = (acc << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (out >= dstlen) return -1;
      dst[out++] = (acc >> bits) & 0xFF;
    }
  }
  return (int)out;
}

// Set global `psk` from a base64 string. Special-case "AQ==" to the firmware's default `mypsk` bytes.
static void set_psk_from_b64(const char *b64str) {
  if (!b64str) return;
  if (strcmp(b64str, "AQ==") == 0) {
    // Meshtastic default labelled "AQ==" corresponds to the built-in mypsk bytes
    memcpy(psk.bytes, mypsk, sizeof(mypsk));
    psk.length = sizeof(mypsk);
    MSG("[INF]psk set from special-case AQ== (len=%d)\n\r", psk.length);
    return;
  }
  uint8_t tmp[32];
  int dlen = base64_decode_to_buf(b64str, tmp, sizeof(tmp));
  if (dlen > 0 && (dlen == 16 || dlen == 32)) {
    memcpy(psk.bytes, tmp, dlen);
    psk.length = dlen;
    MSG("[INF]psk set from base64 (len=%d)\n\r", psk.length);
  } else {
    MSG("[WARN]Failed to set psk from base64 (len=%d)\n\r", dlen);
  }
}

void setup() {
  #ifndef SILENT
  Serial.begin(115200);
  delay(5000);
  #endif
  init_signalize();
  msgID.clear();
  txQueue.clear();
  
  MSG("[INF][CryptoEngine]Initializing ... ");
  // initialize psk from channel table (match CC_CHANNEL_NAME), fallback to table default
  const char *chosen_b64 = NULL;
  for (size_t i = 0; i < CHANNEL_PSKS_COUNT; i++) {
    if (strcmp(CHANNEL_PSKS[i].name, CC_CHANNEL_NAME) == 0) {
      chosen_b64 = CHANNEL_PSKS[i].b64;
      MSG("[INF]Using PSK from channel table for '%s'\n\r", CC_CHANNEL_NAME);
      break;
    }
  }
  // If not found, try a conventional table default named "LongFast"
  if (chosen_b64 == NULL) {
    for (size_t i = 0; i < CHANNEL_PSKS_COUNT; i++) {
      if (strcmp(CHANNEL_PSKS[i].name, "LongFast") == 0) {
        chosen_b64 = CHANNEL_PSKS[i].b64;
        MSG("[INF]No PSK for '%s' found, using table default 'LongFast'\n\r", CC_CHANNEL_NAME);
        break;
      }
    }
  }
  // Final fallback: use the first table entry if nothing else matched
  if (chosen_b64 == NULL && CHANNEL_PSKS_COUNT > 0) {
    chosen_b64 = CHANNEL_PSKS[0].b64;
    MSG("[INF]No PSK for '%s' and no 'LongFast' entry; using first table entry\n\r", CC_CHANNEL_NAME);
  }
  set_psk_from_b64(chosen_b64);
  crypto->setKey(psk);
  for (const char *c = CC_CHANNEL_NAME; *c; c++) channelHash ^= (uint8_t)*c;
  for (int i = 0; i < psk.length; i++) channelHash ^= psk.bytes[i];
  MSG("[INF]Channel hash for '%s': 0x%02X\n\r", CC_CHANNEL_NAME, channelHash);

  initRegion();       // create regions[] and load myRegion
  applyModemConfig(); // apply lora settings
  radio.setDio1Action(ISR_dio1Action);
  MSG("[INF][SX1262]Starting to listen ...\n\r");
  MSG("............................................................\n\r");
  startReceive();
}

void loop() {

  if (dio1) {
    dio1 = false;
    static uint16_t irqStatus = radio.getIrqStatus();
    if (irqStatus & RADIOLIB_SX126X_IRQ_RX_DONE) {
      PacketReceived = true;
    }
    if (irqStatus & RADIOLIB_SX126X_IRQ_TX_DONE) {
      p = NULL;
      PacketSent = false;
      startReceive();
    }
  }

  if (PacketReceived) {
    PacketReceived = false;
    signalizeRX_ON();
    Packet_t pck;
    pck.packetTime = millis();
    pck.size = radio.getPacketLength();
    if (pck.size == 0) {
      MSG("[ERR]Received packet length = 0!\n\r");
      return; // we are still in receive mode
    }
    err = radio.readData(pck.buf, pck.size);
    PacketHeader* h = (PacketHeader *)pck.buf;
    snr = radio.getSNR();
    if (err == RADIOLIB_ERR_NONE) {
      const int32_t payloadLen = pck.size - sizeof(PacketHeader);
      if (payloadLen < 0) {
        MSG("[WARN]Not a Meshtastic packet, too short!\n\r");
        return; // will not repeat, continue receiving
      }
      const uint8_t hop_limit = h->flags & PACKET_FLAGS_HOP_MASK;
      const uint8_t hop_start = (h->flags & PACKET_FLAGS_HOP_START_MASK) >> PACKET_FLAGS_HOP_START_SHIFT;
      const bool isNew  = msgID.add(h->id);
      const bool hopOk  = hop_limit > 0;
      const bool chanOk = !CC_CHANNEL_FILTER || (h->channel == channelHash);
      repeatPacket = isNew && hopOk && chanOk;
      const char* status = repeatPacket ? "[REPEAT]"   :
                           !isNew       ? "[SEEN]"     :
                           !hopOk       ? "[HOP0]"     :
                                          "[FILTERED]";
      const char* color  = repeatPacket ? ANSI_GREEN  :   // green
                           !isNew       ? ANSI_YELLOW :   // yellow
                           !hopOk       ? ANSI_YELLOW :   // yellow
                                          ANSI_RED;       // red
      PMSG("[PKT] id=%08X from=%08X to=%08X ch=%02X hop=%u/%u next=%02X relay=%02X RSSI=%d SNR=%d len=%d%s%s %s%s" ANSI_RESET "\n\r",
        h->id, h->from, h->to, h->channel,
        hop_limit, hop_start,
        h->next_hop, h->relay_node,
        lround(radio.getRSSI()), (int)snr,
        payloadLen,
        (h->flags & PACKET_FLAGS_WANT_ACK_MASK) ? " ACK" : "",
        (h->flags & PACKET_FLAGS_VIA_MQTT_MASK) ? " MQTT" : "",
        color, status);
      PMSG("------------------------------------------------------------\n\r");
      if (repeatPacket) {
        h->flags -= 1; // decrease hop limit by 1
        txQueue.add(&pck);
      }
    } else if (err == RADIOLIB_ERR_CRC_MISMATCH) {
      MSG(" [ERROR]CRC error!\n\r");
    } else {
      MSG(" [ERROR]Receive failed, code: %i!\n\r", err);
    }
  }

  if ( (txQueue.Count > 0) || !(p==NULL) ) { 
    uint32_t now = millis();
    // we have packets in queue and currently no packet to transmit
    if (p == NULL) {
      if ( txQueue.pop() ) {
        p = &PacketToSend;
      }
    }
    // resume receiving in case we popped an empty packet
    if (p == NULL) {
      PacketSent = true; 
      return;
    } 
      
    if (p->size > 0) {  // size == 0 means "deleted", we don't send deleted packets
      uint32_t wait = getTxDelayMsecWeighted(snr);

      PMSG("[INF]wait %i ms before TX\n\r", wait);
      activeReceiveStart = 0;
      while ( ((now + wait) > millis() ) || ( isActivelyReceiving() ) ) {
        // while waiting, we still are in receive mode
        if (dio1) {
          PMSG("[INF]New packet, no TX\n\r");
          return; // new packet arrived, return to handle it
        }
        delay(5);
      }
      // drop packet if we could not send it in 1 minute
      if ( (p->packetTime + 60*1000) < millis() ) {
        p = NULL;
        PacketSent = true;
        PMSG("[INF] TX aborted, could not send packet in 1 minute\n\r");
        return;
      }
      if (perhapsSend(p) ) {
        PacketSent = true;
        p = NULL;
      } else {
        // resume receiving if we could not send
        PacketSent = true;
      }
    } else {
      MSG("[ERR]Tried to send empty package! TxQueue count=%i\n\r", txQueue.Count);
      PacketSent = true;
    }
  }

  if (PacketSent) {
      PacketSent = false;
      startReceive();
  }

  if (txQueue.Count == 0) {
    #ifndef SILENT
    // wait for serial output to conplete
    delay(10);
    #endif
    signalizeLED_OFF();
    MCU_deepsleep(); // sleep until IRQ
  }
}


void MCU_deepsleep(void) {
#ifdef CUBECELL  
#ifndef SILENT
    UART_1_Sleep;  // aka USB, if you use UART2 for communication, add UART_2_Sleep / Wakeup
#endif
    pinMode(P4_1, ANALOG); // SPI0 MISO, save power
    CySysPmDeepSleep();
    // after sleep, set global time counter, set MISO to input, reactivate UART :    
    systime = (uint32_t)RtcGetTimerValue();
    pinMode(P4_1, INPUT);
#ifndef SILENT
    UART_1_Wakeup;
#endif
#endif //CUBECELL
}

void startReceive(){
  // clear irq status, standby()
  radio.finishTransmit();
  dio1 = false;
  err = radio.startReceiveDutyCycleAuto(preambleLength, 8,
    RADIOLIB_SX126X_IRQ_RX_DEFAULT | RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED | RADIOLIB_SX126X_IRQ_HEADER_VALID);
  //assert(err == RADIOLIB_ERR_NONE);
  while (err != RADIOLIB_ERR_NONE) {
    MSG("[ERROR]Radiolib error %d when attempting SX126X startReceiveDutyCycleAuto!\n\r", err);
    delay(500);
    MSG("[INF]Trying to restart modem...");
    radio.reset();
    applyModemConfig();
    err = radio.startReceiveDutyCycleAuto(preambleLength, 8,
    RADIOLIB_SX126X_IRQ_RX_DEFAULT | RADIOLIB_SX126X_IRQ_PREAMBLE_DETECTED | RADIOLIB_SX126X_IRQ_HEADER_VALID);
    (err == RADIOLIB_ERR_NONE) ? MSG("success!\n\r") : MSG("failed!\n\r");
  }
  
  //radio.setDio1Action(ISR_dio1Action);
  isReceiving = true;
  PMSG("[RX] ... \n\r");
}

// send packet (blocking), MCU sleeps while waiting for TX DONE
bool perhapsSend(Packet_t* p) {
  if (!CC_MONITOR_ONLY) {
    if (p->size > RADIOLIB_SX126X_MAX_PACKET_LENGTH) {
      MSG("\n\r[INF]Packet size is %i! Reducing to %i. Sending ...", p->size, RADIOLIB_SX126X_MAX_PACKET_LENGTH);
      p->size = RADIOLIB_SX126X_MAX_PACKET_LENGTH;
    }
    // clear irq status, standby()
    radio.finishTransmit();
    dio1 = false;
    PacketHeader* h = (PacketHeader *)p->buf;
    PMSG("[TX] (id=0x%08X) HopLim=%i  ", h->id, (h->flags & PACKET_FLAGS_HOP_MASK));
    err=radio.startTransmit(p->buf, p->size);
    isReceiving = false;
    if (err == RADIOLIB_ERR_NONE) {
      PMSG("starting ... ");
    } else {
      MSG("failed, ERR = %i - resume RX\n\r", err);
      return false;
    }
    signalizeTX_ON();
    delay(10);
    MCU_deepsleep(); // wait for TX to complete, will wake on any DIO1
    err = radio.getIrqStatus();
    if ( err & RADIOLIB_SX126X_IRQ_TX_DONE ) {
      PMSG("done!\n\r");
      PMSG("============================================================\n\r");
    } else {
      MSG("failed. Returned IRQ=%i\n\r", err);
    }
    dio1 = false;
    radio.finishTransmit(); 
    return ( err & RADIOLIB_SX126X_IRQ_TX_DONE );
  } else {
    PMSG("[TX]**Monitor only, no TX**\n\r");
    return true;
  }
}

// PacketQueueClass Definitions

void PacketQueueClass::add(Packet_t* p) {
  uint8_t idx = MAX_TX_QUEUE;
  for (uint8_t i=0; i<(MAX_TX_QUEUE-1); i++) {
    if (Queue[i].size == 0) {  // search for a free slot
      idx = i;
      break;
    }
  }
  if (idx == MAX_TX_QUEUE) {  // no free slot, overwrite oldest packet
    for (uint8_t i=1; i<(MAX_TX_QUEUE-1); i++) {
      if (Queue[idx].packetTime < Queue[i].packetTime) idx = i;
    }
  }
  Queue[idx].size = p->size;
  Queue[idx].packetTime = p->packetTime;
  PMSG("enQueue Index=%i Size=%i\n\r", idx, Queue[idx].size);
  memcpy(Queue[idx].buf, p->buf, p->size);
  this->Count += 1;
}

bool PacketQueueClass::pop(void) {
  if (this->Count == 0) return false;
  uint8_t idx = MAX_TX_QUEUE;
  for (uint8_t i=0 ;i < (MAX_TX_QUEUE -1); i++ ){
    if (this->Queue[i].size != 0) { // first not empty entry
      idx = i;
      break;
    }
  }
  if (idx == MAX_TX_QUEUE) { // empty Queue
    this->Count = 0;
    return false;
  }
  for (uint8_t i=idx; i<(MAX_TX_QUEUE -1); i++) {
    if ( (this->Queue[i].size != 0) && (this->Queue[idx].packetTime < this->Queue[i].packetTime) ) {
      idx = i; // find oldest packet
    }
  } 
  PacketToSend.packetTime = millis(); // start timer. after 1 minute, drop packet
  PacketToSend.size = this->Queue[idx].size;
  memcpy(PacketToSend.buf, this->Queue[idx].buf, this->Queue[idx].size);
  this->Queue[idx].size = 0;
  this->Count -= 1;
  return true;
}

void PacketQueueClass::clear(void) {
  for (uint8_t i = 0; i<(MAX_TX_QUEUE - 1); i++) {
    this->Queue[i].size = 0; // mark as "deleted"
    this->Queue[i].packetTime = 0;
    memset(this->Queue[i].buf, 0, sizeof(this->Queue[i].buf));
  }
  this->Count = 0;
}

// idStoreClass Definitions

bool idStoreClass::add(uint32_t id) {
  uint8_t idx = 0;
  for (int i = MAX_ID_LIST-1; i >= 0; i--) {
    if (storage[i] == id){
     return false; // packet ID is known, no update
    }
    if (storage[i] == 0) idx = i;
  }
  storage[idx] = id;
  if (++idx <= MAX_ID_LIST) { 
    storage[idx] = 0; 
  } else {
    storage[0] = 0;
  }
  return true; // new packet ID was added
}

void idStoreClass::clear(void) {
  memset(this->storage, 0, sizeof(this->storage));
}

void init_signalize(void) {
#ifdef CC_SIGNAL_NEOPIXEL
    pinMode(Vext,OUTPUT);
    digitalWrite(Vext,LOW);
    pixels.begin();
    pixels.clear();
#endif
#ifdef CC_SIGNAL_GPIO13
#ifndef GPIO13
#define GPIO13 P0_6
#endif
    pinMode(GPIO13, OUTPUT);
#endif   
}

void signalizeRX_ON(void){
#ifdef CC_SIGNAL_NEOPIXEL
    pixels.setPixelColor(0, pixels.Color(0, 16, 0));
    pixels.show();
#endif
#ifdef CC_SIGNAL_GPIO13
    digitalWrite(GPIO13, HIGH);
#endif
}

void signalizeTX_ON(void){
#ifdef CC_SIGNAL_NEOPIXEL
    pixels.setPixelColor(0, pixels.Color(16, 0, 0));
    pixels.show();
#endif
#ifdef CC_SIGNAL_GPIO13
    digitalWrite(GPIO13, HIGH);
#endif
}

void signalizeLED_OFF(void){
#ifdef CC_SIGNAL_NEOPIXEL
    pixels.clear();
    pixels.show();
#endif
#ifdef CC_SIGNAL_GPIO13
    digitalWrite(GPIO13, LOW);
#endif
}