#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <esp_lcd_panel_rgb.h>
#include <esp_lcd_panel_ops.h>
#include <Adafruit_GFX.h>
#include "StableRgbDriver.h"

class ScreenCanvas : public Adafruit_GFX {
public:
  uint8_t *pixels = nullptr;
  ScreenCanvas() : Adafruit_GFX(800, 480) {}
  static uint16_t paletteColor(uint8_t index) {
    static const uint16_t colors[16]={0x0864,0x10E7,0x21AA,0xF7BF,0x8CB4,0x3659,0x5E75,0xFDC8,0xFA49,0x4807,0x0948,0,0,0,0,0};
    return colors[index & 15];
  }
  static uint8_t colorIndex(uint16_t color) {
    for (uint8_t i=0;i<16;i++) if (paletteColor(i)==color) return i;
    return 3;
  }
  bool begin(uint8_t *buffer) {
    pixels = buffer;
    return pixels != nullptr;
  }
  void drawPixel(int16_t x, int16_t y, uint16_t color) override {
    if (!pixels || x<0 || y<0 || x>=800 || y>=480) return;
    uint32_t pos=(479-y)*800+(799-x); uint8_t index=colorIndex(color);
    if (pos&1) pixels[pos>>1]=(pixels[pos>>1]&0xF0)|index;
    else pixels[pos>>1]=(pixels[pos>>1]&0x0F)|(index<<4);
  }
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override {
    int right = min(800, (int)x + w), bottom = min(480, (int)y + h);
    x = max(0, (int)x); y = max(0, (int)y);
    if (!pixels || right<=x || bottom<=y) return;
    int left = 800-right, top = 480-bottom;
    right = 800-x; bottom = 480-y;
    uint8_t index=colorIndex(color);
    for (int row = top; row < bottom; row++) {
      uint8_t *p=pixels+row*400; int first=left,last=right;
      if (first&1) { p[first>>1]=(p[first>>1]&0xF0)|index; first++; }
      if (last&1) { last--; p[last>>1]=(p[last>>1]&0x0F)|(index<<4); }
      if (last>first) memset(p+(first>>1),index|(index<<4),(last-first)/2);
    }
  }
  void writeFillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override { fillRect(x,y,w,h,color); }
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) override { fillRect(x,y,w,1,color); }
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) override { fillRect(x,y,1,h,color); }
  void fillScreen(uint16_t color) override { fillRect(0,0,800,480,color); }
};

class AdvanceBoard {
  esp_lcd_panel_handle_t lcd = nullptr;
  uint8_t *frames[2] = {};
  volatile uint8_t frontFrame = 0;
  uint8_t backFrame = 1;
  volatile int32_t pendingBuffer = -1;
  uint32_t expandedPairs[256] = {};
  volatile uint32_t completedFrames = 0;
  uint32_t queuedAtFrame = 0, lastSwapWarning = 0;
  bool swapPending = false;
  uint8_t touchAddress = 0;
  uint16_t touchWidth = 800, touchHeight = 480;
  bool touchDown = false;

  static bool IRAM_ATTR frameComplete(esp_lcd_panel_handle_t,
                                    const esp_lcd_rgb_panel_event_data_t *, void *context) {
    AdvanceBoard *self = static_cast<AdvanceBoard *>(context);
    if (self->pendingBuffer>=0) {
      self->frontFrame=self->pendingBuffer;
      self->pendingBuffer=-1;
    }
    self->completedFrames = self->completedFrames + 1;
    return false;
  }
  static bool IRAM_ATTR fillBounce(esp_lcd_panel_handle_t,void *buffer,int position,int length,void *context) {
    AdvanceBoard *self=static_cast<AdvanceBoard *>(context);
    const uint8_t *source=self->frames[self->frontFrame]+position/2;
    uint32_t *target=static_cast<uint32_t *>(buffer);
    for (int i=0;i<length/4;i++) target[i]=self->expandedPairs[source[i]];
    return false;
  }
  bool finishSwap() {
    if (!swapPending) return true;
    uint32_t started = millis();
    // Two frame boundaries cover a callback racing the request and allow
    // prefetched DMA descriptors to stop reading the old front buffer entirely.
    while ((uint32_t)(completedFrames-queuedAtFrame) < 2 && millis()-started < 200) delay(1);
    if ((uint32_t)(completedFrames-queuedAtFrame) < 2) {
      if (millis()-lastSwapWarning > 1000) {
        Serial.println("RGB_SWAP_TIMEOUT"); lastSwapWarning=millis();
      }
      return false;
    }
    backFrame=1-frontFrame;
    canvas.pixels=frames[backFrame]; swapPending=false;
    return true;
  }

  bool writeByte(uint8_t address, uint8_t reg, uint8_t value) {
    Wire.beginTransmission(address); Wire.write(reg); Wire.write(value);
    return Wire.endTransmission() == 0;
  }
  bool readByte(uint8_t address, uint8_t reg, uint8_t &value) {
    Wire.beginTransmission(address); Wire.write(reg);
    if (Wire.endTransmission(false)) return false;
    if (Wire.requestFrom(address, (uint8_t)1) != 1) return false;
    value = Wire.read(); return true;
  }
  bool touchRead(uint16_t reg, uint8_t *bytes, uint8_t count) {
    Wire.beginTransmission(touchAddress); Wire.write(reg >> 8); Wire.write(reg & 255);
    if (Wire.endTransmission(false)) return false;
    if (Wire.requestFrom(touchAddress, count) != count) return false;
    for (int i = 0; i < count; i++) bytes[i] = Wire.read();
    return true;
  }
  bool touchWrite(uint16_t reg, uint8_t value) {
    Wire.beginTransmission(touchAddress); Wire.write(reg >> 8); Wire.write(reg & 255); Wire.write(value);
    return Wire.endTransmission() == 0;
  }
public:
  ScreenCanvas canvas;
  bool hasTouch() const { return touchAddress != 0; }
  bool present(uint8_t address) {
    Wire.beginTransmission(address); return Wire.endTransmission() == 0;
  }
  bool begin() {
    Wire.begin(15, 16, 100000); Wire.setTimeOut(40);
    if (present(0x18)) {
      uint8_t out, cfg;
      if (!readByte(0x18, 1, out) || !readByte(0x18, 3, cfg)) return false;
      // PCA9557: P1 backlight, P2 GT911 reset. Preserve audio and unused pins.
      pinMode(1, OUTPUT); digitalWrite(1, LOW);
      if (!writeByte(0x18, 1, (out | 2) & ~4) || !writeByte(0x18, 3, cfg & ~6)) return false;
      delay(20); writeByte(0x18, 1, out | 6); delay(100); pinMode(1, INPUT);
      Serial.println("BOARD_PCA9557 BACKLIGHT_OK");
    } else if (present(0x30)) {
      Wire.beginTransmission(0x30); Wire.write(0x10);
      if (Wire.endTransmission()) return false;
      Serial.println("BOARD_CONTROLLER30 BACKLIGHT_OK");
    } else { Serial.println("BACKLIGHT_CONTROLLER_MISSING"); return false; }
    touchAddress = present(0x5D) ? 0x5D : present(0x14) ? 0x14 : 0;
    if (touchAddress) {
      uint8_t resolution[4], id[4] = {};
      if (touchRead(0x8048, resolution, 4)) {
        uint16_t w = resolution[0] | (resolution[1] << 8), h = resolution[2] | (resolution[3] << 8);
        if (w >= 200 && w <= 2000 && h >= 200 && h <= 2000) { touchWidth = w; touchHeight = h; }
      }
      touchRead(0x8140, id, 4);
      Serial.printf("TOUCH_READY address=0x%02X native=%dx%d product=%c%c%c\n",touchAddress,touchWidth,touchHeight,id[0],id[1],id[2]);
    } else Serial.println("TOUCH_NOT_FOUND");
    for (int i=0;i<2;i++) {
      frames[i]=(uint8_t *)heap_caps_calloc(800*480/2,1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
      if (!frames[i]) { Serial.println("INDEXED_FRAME_ALLOC_FAILED"); return false; }
    }
    for (int i=0;i<256;i++) expandedPairs[i]=(uint32_t)ScreenCanvas::paletteColor(i>>4)|((uint32_t)ScreenCanvas::paletteColor(i&15)<<16);
    canvas.begin(frames[backFrame]);
    esp_lcd_rgb_panel_config_t c = {};
    c.clk_src = LCD_CLK_SRC_DEFAULT; c.data_width = 16; c.bits_per_pixel = 16;
    c.num_fbs = 0; c.dma_burst_size = 64; c.bounce_buffer_size_px = 800*20;
    c.hsync_gpio_num=40; c.vsync_gpio_num=41; c.de_gpio_num=42; c.pclk_gpio_num=39; c.disp_gpio_num=-1;
    const int pins[16]={21,47,48,45,38,9,10,11,12,13,14,7,17,18,3,46};
    memcpy(c.data_gpio_nums,pins,sizeof(pins));
    c.timings.pclk_hz=20000000; c.timings.h_res=800; c.timings.v_res=480;
    c.timings.hsync_pulse_width=4; c.timings.hsync_back_porch=8; c.timings.hsync_front_porch=8;
    c.timings.vsync_pulse_width=4; c.timings.vsync_back_porch=8; c.timings.vsync_front_porch=8;
    c.timings.flags.pclk_active_neg=1; c.flags.no_fb=1;
    esp_err_t error=advance_esp_lcd_new_rgb_panel(&c,&lcd);
    if (error==ESP_OK) {
      esp_lcd_rgb_panel_event_callbacks_t callbacks={};
      callbacks.on_bounce_empty=fillBounce;
      callbacks.on_frame_buf_complete=frameComplete;
      error=advance_esp_lcd_rgb_panel_register_event_callbacks(lcd,&callbacks,this);
    }
    if (error==ESP_OK) error=esp_lcd_panel_reset(lcd);
    if (error==ESP_OK) error=esp_lcd_panel_init(lcd);
    if (error!=ESP_OK) { Serial.printf("LCD_INIT_ERROR %s\n",esp_err_to_name(error)); return false; }
    Serial.println("RGB_INDEXED_READY palette=16 bounce_lines=20 pclk=20000000 automatic_restart=0");
    return true;
  }
  bool prepareFrame() { return finishSwap(); }
  bool setPixelClock(uint32_t hz) {
    if (!lcd || hz<15000000 || hz>21000000) return false;
    esp_err_t error=advance_esp_lcd_rgb_panel_set_pclk(lcd,hz);
    if (error==ESP_OK) error=advance_esp_lcd_rgb_panel_restart(lcd);
    Serial.printf("RGB_PCLK_REQUEST hz=%lu status=%s\n",(unsigned long)hz,esp_err_to_name(error));
    return error==ESP_OK;
  }
  void dumpFrame(Stream &output) const {
    const uint8_t *source=frames[frontFrame]; uint32_t block[256];
    for (int pos=0;pos<800*480/2;pos+=256) {
      int count=min(256,800*480/2-pos);
      for (int i=0;i<count;i++) block[i]=expandedPairs[source[pos+i]];
      output.write((const uint8_t *)block,count*4);
    }
  }
  bool show() {
    if (!lcd || !canvas.pixels || swapPending) return false;
    queuedAtFrame=completedFrames; swapPending=true;
    __sync_synchronize(); pendingBuffer=backFrame;
    return finishSwap();
  }
  bool tap(int &x, int &y) {
    if (!touchAddress) return false;
    uint8_t status;
    if (!touchRead(0x814E,&status,1) || !(status & 0x80)) return false;
    int count=status & 15;
    if (count < 1 || count > 5) { touchWrite(0x814E,0); touchDown=false; return false; }
    uint8_t p[8];
    bool ok=touchRead(0x814F,p,8);
    touchWrite(0x814E,0);
    if (!ok) return false;
    uint16_t rawX=p[1] | (p[2]<<8), rawY=p[3] | (p[4]<<8);
    if (rawX>=touchWidth || rawY>=touchHeight) return false;
    x=799-(uint32_t)rawX*800/touchWidth; y=479-(uint32_t)rawY*480/touchHeight;
    if (touchDown) return false;
    touchDown=true;
    Serial.printf("TOUCH_TAP x=%d y=%d raw=%d,%d\n",x,y,rawX,rawY);
    return true;
  }
};
