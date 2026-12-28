#pragma once

#include <Arduino.h>

namespace FsStore {
  bool begin();
  void poll();

  bool ready();
  size_t totalBytes();
  size_t usedBytes();

  // Offline DMM CSV logger (runs independently with zero phone/PC connected)
  bool startLog(uint32_t intervalMs = 1000);
  void stopLog();
  bool isLogging();
  uint32_t logRows();
  uint32_t intervalMs();
  const String& activeLogPath();

  // Instant snapshot & named archive storage
  String saveSnapshot();
  bool saveFile(const char* dir, const char* rawName, const String& content, String& outPath, String& outErr);
  bool deleteFile(const String& path);
  bool isSafePath(const String& path);

  // JSON builders for Web Portal REST API
  String infoJson();
  String listJson(const String& dirFilter);

  // Compact UART3 replies for standalone DST-210 EspLab Gallery
  String dstListJson(uint8_t offset = 0);
  String dstViewJson(const String& path, uint16_t lineOff = 0);
}
