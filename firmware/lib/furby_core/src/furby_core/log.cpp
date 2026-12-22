#include "furby_core/log.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>

namespace furby {
namespace {

std::atomic<LogSink> sink{nullptr};

}  // namespace

void setLogSink(LogSink new_sink) { sink = new_sink; }

void logf(LogLevel level, const char* tag, const char* format, ...) {
  const LogSink current = sink;
  if (current == nullptr) return;
  char message[192];
  va_list args;
  va_start(args, format);
  std::vsnprintf(message, sizeof(message), format, args);
  va_end(args);
  current(level, tag, message);
}

}  // namespace furby
