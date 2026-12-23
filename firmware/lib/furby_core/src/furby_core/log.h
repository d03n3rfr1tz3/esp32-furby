// Logging that does not know where it ends up. The firmware installs a sink that writes to the
// serial console, the simulator one that writes to stderr, and tests install none.
#pragma once

namespace furby {

enum class LogLevel { kError, kWarn, kInfo, kDebug };

using LogSink = void (*)(LogLevel level, const char* tag, const char* message);

void setLogSink(LogSink sink);

void logf(LogLevel level, const char* tag, const char* format, ...)
    __attribute__((format(printf, 3, 4)));

}  // namespace furby

#define FURBY_LOGE(tag, ...) ::furby::logf(::furby::LogLevel::kError, tag, __VA_ARGS__)
#define FURBY_LOGW(tag, ...) ::furby::logf(::furby::LogLevel::kWarn, tag, __VA_ARGS__)
#define FURBY_LOGI(tag, ...) ::furby::logf(::furby::LogLevel::kInfo, tag, __VA_ARGS__)
#define FURBY_LOGD(tag, ...) ::furby::logf(::furby::LogLevel::kDebug, tag, __VA_ARGS__)
