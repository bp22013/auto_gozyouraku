#include <Arduino.h>
#include <SPI.h>
#include <SD.h>

#include "AudioFileSourceSD.h"
#include "AudioFileSourceID3.h"
#include "AudioGeneratorMP3.h"
#include "AudioOutputI2S.h"

/*
  焦電センサー: GPIO 27 (EXT0, HIGHで起床)
  SD:   SS=GPIO5, MOSI=GPIO23, MISO=GPIO19, SCK=GPIO18
  I2S:  BCK=GPIO26, LRCK=GPIO25, DATA=GPIO22  → PCM5102A の BCK / LRCK / DIN
  電源: ESP32の3.3V/GND → PCM5102A の 3V3/GND
  出力: PCM5102A の 3.5mm ジャック → AUXケーブル → SoundCore 2 AUX
*/

// ---- ピン設定 ----
#define HUMAN_IS_SENSOR_PIN 27
#define SD_SS_PIN   5
#define SD_CMD_PIN  23   // MOSI
#define SD_DAT0_PIN 19   // MISO
#define SD_SCL_PIN  18   // SCK

#define I2S_BCK_PIN   26
#define I2S_LRCK_PIN  25
#define I2S_DATA_PIN  22

// ---- 再生するファイル ----
#define FILE_NAME "/gozyouraku.mp3"

// ---- グローバル ----
AudioGeneratorMP3  *mp3  = nullptr;
AudioFileSourceSD  *file = nullptr;
AudioFileSourceID3 *id3  = nullptr;
AudioOutputI2S     *out  = nullptr;

bool isPlaying = false;

// ---- 後片付け & Deep Sleep ----
void cleanupAndSleep() {
  Serial.println("再生終了。Deep Sleepに入ります...");
  Serial.flush();

  if (mp3)  { mp3->stop(); delete mp3; mp3 = nullptr; }
  if (id3)  { delete id3;  id3 = nullptr; }
  if (file) { file->close(); delete file; file = nullptr; }
  if (out)  { delete out;  out  = nullptr; }

  // EXT0: PIR(HIGH)で起床
  esp_sleep_enable_ext0_wakeup((gpio_num_t)HUMAN_IS_SENSOR_PIN, 1);
  esp_deep_sleep_start();
}

// ---- 初期化 ----
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\nESP32起動");

  pinMode(HUMAN_IS_SENSOR_PIN, INPUT);

  // SD初期化（ピン明示）
  SPI.begin(SD_SCL_PIN, SD_DAT0_PIN, SD_CMD_PIN, SD_SS_PIN);
  if (!SD.begin(SD_SS_PIN)) {
    Serial.println("SDカード初期化失敗 → Deep Sleep");
    cleanupAndSleep();
  }
  Serial.println("SDカード初期化完了。");

  // 起床理由 & 現在のPIR状態
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  bool pir_now = (digitalRead(HUMAN_IS_SENSOR_PIN) == HIGH);

  if (cause == ESP_SLEEP_WAKEUP_EXT0 || pir_now) {
    Serial.println("焦電センサーにより起床。MP3を再生します。");

    // ファイルを開いて ID3 ラッパを挟む（先頭タグ対策）
    file = new AudioFileSourceSD(FILE_NAME);
    if (!file || !file->isOpen()) {
      Serial.printf("%s を開けません → Deep Sleep\n", FILE_NAME);
      cleanupAndSleep();
    }
    id3 = new AudioFileSourceID3(file);

    // I2S 出力（PCM5102A）
    out = new AudioOutputI2S();
    out->SetPinout(I2S_BCK_PIN, I2S_LRCK_PIN, I2S_DATA_PIN);
    out->SetGain(0.70f);   // 0.0〜1.0（SoundCore側のボリュームと合わせて調整）

    // MP3 デコーダ開始
    mp3 = new AudioGeneratorMP3();
    if (mp3->begin(id3, out)) {
      isPlaying = true;
      Serial.println("再生開始（I2S→PCM5102A→AUX）");
    } else {
      Serial.println("MP3 begin に失敗 → Deep Sleep");
      cleanupAndSleep();
    }

  } else {
    Serial.println("初回起動（センサーLOW）。Deep Sleep待機に入ります。");
    isPlaying = false;
    cleanupAndSleep();
  }
}

// ---- ループ ----
void loop() {
  if (isPlaying && mp3 && mp3->isRunning()) {
    if (!mp3->loop()) {
      isPlaying = false;
      Serial.println("再生が正常に終了しました。");
      cleanupAndSleep();
    }
  } else if (isPlaying) {
    isPlaying = false;
    Serial.println("再生が予期せず停止しました。");
    cleanupAndSleep();
  } else {
    // 念のため待機
    delay(100);
  }
}
