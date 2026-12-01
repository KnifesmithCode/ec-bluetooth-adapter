#pragma once
#define RTC_DATA_ATTR
struct TestSerial {
  void println(const char *) {}
};
extern TestSerial Serial;
