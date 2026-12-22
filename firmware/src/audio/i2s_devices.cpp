#include "audio/i2s_devices.h"

#include <driver/i2s_pdm.h>
#include <driver/i2s_std.h>

#include <algorithm>

#include "furby_audio/format.h"
#include "furby_core/log.h"

namespace {

constexpr const char* kTag = "i2s";
constexpr uint32_t kTimeoutMs = 200;
constexpr uint32_t kDmaBuffers = 4;

gpio_num_t gpio(int32_t pin) {
  return pin == furby::kNoPin ? I2S_GPIO_UNUSED : static_cast<gpio_num_t>(pin);
}

bool check(esp_err_t result, const char* what) {
  if (result == ESP_OK) return true;
  FURBY_LOGE(kTag, "%s: %s", what, esp_err_to_name(result));
  return false;
}

// Both directions carry 32-bit stereo frames: MEMS microphones need 32 clocks per slot, and it
// sidesteps the sample-order quirks the ESP32 classic has in 16-bit mono.
struct Frame {
  int32_t left;
  int32_t right;
};
constexpr size_t kChunkFrames = 64;

class I2sMicrophone : public Microphone {
 public:
  I2sMicrophone(std::shared_ptr<I2sPort> port, bool right)
      : port_(std::move(port)), right_(right) {}

  bool start() override {
    // Throw away what piled up while nobody was reading.
    Frame frames[kChunkFrames];
    size_t got = 0;
    for (size_t i = 0; i < kDmaBuffers * furby::kBlockSamples / kChunkFrames; ++i) {
      if (i2s_channel_read(port_->rx, frames, sizeof(frames), &got, 0) != ESP_OK) break;
    }
    return true;
  }
  void stop() override {}

  bool read(int16_t* samples, size_t count) override {
    Frame frames[kChunkFrames];
    for (size_t done = 0; done < count;) {
      const size_t wanted = std::min(count - done, kChunkFrames);
      size_t got = 0;
      if (i2s_channel_read(port_->rx, frames, wanted * sizeof(Frame), &got, kTimeoutMs) != ESP_OK) {
        return false;
      }
      for (size_t i = 0; i < got / sizeof(Frame); ++i) {
        samples[done++] = static_cast<int16_t>((right_ ? frames[i].right : frames[i].left) >> 16);
      }
    }
    return true;
  }

 private:
  std::shared_ptr<I2sPort> port_;
  bool right_;
};

class I2sSpeaker : public Speaker {
 public:
  explicit I2sSpeaker(std::shared_ptr<I2sPort> port) : port_(std::move(port)) {}
  bool start() override { return true; }
  void stop() override {}  // the driver sends zeros once its queue is empty

  bool write(const int16_t* samples, size_t count) override {
    Frame frames[kChunkFrames];
    for (size_t done = 0; done < count;) {
      const size_t n = std::min(count - done, kChunkFrames);
      for (size_t i = 0; i < n; ++i) {
        frames[i].left = frames[i].right = static_cast<int32_t>(samples[done + i]) * 65536;
      }
      size_t written = 0;
      if (i2s_channel_write(port_->tx, frames, n * sizeof(Frame), &written, kTimeoutMs) != ESP_OK) {
        return false;
      }
      done += n;
    }
    return true;
  }

 private:
  std::shared_ptr<I2sPort> port_;
};

class PdmMicrophone : public Microphone {
 public:
  explicit PdmMicrophone(const furby::Settings& settings) : settings_(settings) {}
  ~PdmMicrophone() override { stop(); }

  bool start() override {
    if (channel_ != nullptr) return true;
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    channel.dma_desc_num = kDmaBuffers;
    channel.dma_frame_num = furby::kBlockSamples;
    if (!check(i2s_new_channel(&channel, nullptr, &channel_), "PDM channel")) return false;

    i2s_pdm_rx_config_t config = {};
    config.clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(furby::kSampleRate);
    config.slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    config.slot_cfg.slot_mask =
        settings_.audio.mic_right_channel ? I2S_PDM_SLOT_RIGHT : I2S_PDM_SLOT_LEFT;
    config.gpio_cfg.clk = gpio(settings_.pins.pdm_clk);
    config.gpio_cfg.din = gpio(settings_.pins.pdm_data);
    if (check(i2s_channel_init_pdm_rx_mode(channel_, &config), "PDM setup") &&
        check(i2s_channel_enable(channel_), "PDM start")) {
      enabled_ = true;
      return true;
    }
    stop();
    return false;
  }

  void stop() override {
    if (channel_ == nullptr) return;
    if (enabled_) i2s_channel_disable(channel_);
    i2s_del_channel(channel_);
    channel_ = nullptr;
    enabled_ = false;
  }

  bool read(int16_t* samples, size_t count) override {
    size_t got = 0;
    return channel_ != nullptr &&
           i2s_channel_read(channel_, samples, count * sizeof(int16_t), &got, kTimeoutMs) ==
               ESP_OK &&
           got == count * sizeof(int16_t);
  }

 private:
  furby::Settings settings_;
  i2s_chan_handle_t channel_ = nullptr;
  bool enabled_ = false;
};

}  // namespace

std::shared_ptr<I2sPort> I2sPort::create(const furby::Settings& settings) {
  const bool wants_rx = settings.audio.mic == furby::MicKind::kI2s;
  const bool wants_tx = settings.audio.speaker == furby::SpeakerKind::kI2s;
  if (!wants_rx && !wants_tx) return nullptr;

  auto port = std::make_shared<I2sPort>();
  // I2S0 stays free for the parts that can use nothing else.
  i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
  channel.dma_desc_num = kDmaBuffers;
  channel.dma_frame_num = furby::kBlockSamples;
  channel.auto_clear = true;
  if (!check(
          i2s_new_channel(&channel, wants_tx ? &port->tx : nullptr, wants_rx ? &port->rx : nullptr),
          "port")) {
    return nullptr;
  }

  i2s_std_config_t config = {};
  config.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(furby::kSampleRate);
  config.slot_cfg =
      I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
  config.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  config.gpio_cfg.bclk = gpio(settings.pins.i2s_bclk);
  config.gpio_cfg.ws = gpio(settings.pins.i2s_ws);
  config.gpio_cfg.din = wants_rx ? gpio(settings.pins.i2s_din) : I2S_GPIO_UNUSED;
  config.gpio_cfg.dout = wants_tx ? gpio(settings.pins.i2s_dout) : I2S_GPIO_UNUSED;
  for (const i2s_chan_handle_t handle : {port->tx, port->rx}) {
    if (handle == nullptr) continue;
    if (!check(i2s_channel_init_std_mode(handle, &config), "setup")) return nullptr;
  }
  for (const i2s_chan_handle_t handle : {port->tx, port->rx}) {
    if (handle != nullptr && !check(i2s_channel_enable(handle), "start")) return nullptr;
  }
  return port;
}

I2sPort::~I2sPort() {
  for (const i2s_chan_handle_t handle : {tx, rx}) {
    if (handle == nullptr) continue;
    i2s_channel_disable(handle);  // fails harmlessly if it was never enabled
    i2s_del_channel(handle);
  }
}

std::unique_ptr<Microphone> makeI2sMicrophone(std::shared_ptr<I2sPort> port, bool right_channel) {
  return std::make_unique<I2sMicrophone>(std::move(port), right_channel);
}

std::unique_ptr<Speaker> makeI2sSpeaker(std::shared_ptr<I2sPort> port) {
  return std::make_unique<I2sSpeaker>(std::move(port));
}

std::unique_ptr<Microphone> makePdmMicrophone(const furby::Settings& settings) {
  return std::make_unique<PdmMicrophone>(settings);
}
