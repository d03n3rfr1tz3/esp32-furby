#include "audio/analog_devices.h"

#include <driver/dac_continuous.h>
#include <esp_adc/adc_cali.h>
#include <esp_adc/adc_cali_scheme.h>
#include <esp_adc/adc_continuous.h>

#include <algorithm>

#include "furby_audio/converters.h"
#include "furby_audio/format.h"
#include "furby_core/log.h"

namespace {

constexpr const char* kTag = "analog";
constexpr uint32_t kTimeoutMs = 200;

bool check(esp_err_t result, const char* what) {
  if (result == ESP_OK) return true;
  FURBY_LOGE(kTag, "%s: %s", what, esp_err_to_name(result));
  return false;
}

// Every other conversion is the microphone, the rest alternates between light and battery. At
// 64 kHz in total that leaves twice the needed rate for the microphone, which a half-band filter
// brings down to 16 kHz.
class AnalogMicrophone : public Microphone {
 public:
  AnalogMicrophone(const furby::Settings& settings, SharedAdc& shared) : shared_(shared) {
    mic_ = channelOf(settings.pins.mic_adc);
    light_ = channelOf(settings.pins.light);
    battery_ = channelOf(settings.pins.battery);
    adc_cali_line_fitting_config_t config = {};
    config.unit_id = ADC_UNIT_1;
    config.atten = ADC_ATTEN_DB_12;
    config.bitwidth = ADC_BITWIDTH_12;
    if (adc_cali_create_scheme_line_fitting(&config, &calibration_) != ESP_OK) {
      calibration_ = nullptr;
    }
  }
  ~AnalogMicrophone() override { stop(); }

  bool start() override {
    if (handle_ != nullptr) return true;
    adc_continuous_handle_cfg_t handle = {};
    handle.max_store_buf_size = 4 * kFrameBytes;
    handle.conv_frame_size = kFrameBytes;
    if (!check(adc_continuous_new_handle(&handle, &handle_), "ADC")) return false;

    const int other_a = light_ >= 0 ? light_ : mic_;
    const int other_b = battery_ >= 0 ? battery_ : mic_;
    adc_digi_pattern_config_t pattern[4] = {};
    const int channels[4] = {mic_, other_a, mic_, other_b};
    for (int i = 0; i < 4; ++i) {
      pattern[i].atten = ADC_ATTEN_DB_12;
      pattern[i].channel = static_cast<uint8_t>(channels[i]);
      pattern[i].unit = ADC_UNIT_1;
      pattern[i].bit_width = ADC_BITWIDTH_12;
    }
    adc_continuous_config_t config = {};
    config.pattern_num = 4;
    config.adc_pattern = pattern;
    config.sample_freq_hz = 4 * furby::kSampleRate;
    config.conv_mode = ADC_CONV_SINGLE_UNIT_1;
    config.format = ADC_DIGI_OUTPUT_FORMAT_TYPE1;
    if (check(adc_continuous_config(handle_, &config), "ADC setup") &&
        check(adc_continuous_start(handle_), "ADC start")) {
      running_ = true;
      return true;
    }
    stop();
    return false;
  }

  void stop() override {
    if (handle_ == nullptr) return;
    if (running_) adc_continuous_stop(handle_);
    adc_continuous_deinit(handle_);
    handle_ = nullptr;
    running_ = false;
    pending_ = 0;
  }

  bool read(int16_t* samples, size_t count) override {
    if (handle_ == nullptr) return false;
    for (size_t done = 0; done < count;) {
      if (pending_ == 0) {
        uint32_t bytes = 0;
        if (adc_continuous_read(handle_, reinterpret_cast<uint8_t*>(frame_), kFrameBytes, &bytes,
                                kTimeoutMs) != ESP_OK) {
          return false;
        }
        pending_ = bytes / sizeof(frame_[0]);
        next_ = 0;
        publishOthers();
      }
      while (pending_ > 0 && done < count) {
        const adc_digi_output_data_t& value = frame_[next_++];
        --pending_;
        if (value.type1.channel != static_cast<unsigned>(mic_)) continue;
        // 12 bits around mid-scale; the high-pass removes what is left of the offset.
        const auto centred = static_cast<int16_t>((static_cast<int>(value.type1.data) - 2048) * 16);
        if (half_rate_.push(centred, samples[done])) ++done;
      }
    }
    return true;
  }

 private:
  static constexpr size_t kFrameValues = 256;
  static constexpr uint32_t kFrameBytes = kFrameValues * sizeof(adc_digi_output_data_t);

  static int channelOf(int32_t pin) {
    adc_unit_t unit;
    adc_channel_t channel;
    if (pin == furby::kNoPin || adc_continuous_io_to_channel(pin, &unit, &channel) != ESP_OK ||
        unit != ADC_UNIT_1) {
      return -1;
    }
    return channel;
  }

  // Averages light and battery over the frame.
  void publishOthers() {
    uint32_t sums[2] = {};
    uint32_t counts[2] = {};
    for (size_t i = 0; i < pending_; ++i) {
      const int channel = frame_[i].type1.channel;
      if (channel != light_ && channel != battery_) continue;
      const int slot = channel == light_ ? 0 : 1;
      sums[slot] += frame_[i].type1.data;
      ++counts[slot];
    }
    if (counts[0] > 0) {
      shared_.light = static_cast<float>(sums[0]) / static_cast<float>(counts[0]) / 4095.0f;
    }
    if (counts[1] > 0) {
      const int raw = static_cast<int>(sums[1] / counts[1]);
      int millivolts = raw * 3100 / 4095;  // uncalibrated estimate
      if (calibration_ != nullptr) adc_cali_raw_to_voltage(calibration_, raw, &millivolts);
      shared_.battery_volts = static_cast<float>(millivolts) / 1000.0f;
    }
  }

  SharedAdc& shared_;
  int mic_ = -1;
  int light_ = -1;
  int battery_ = -1;
  adc_cali_handle_t calibration_ = nullptr;
  adc_continuous_handle_t handle_ = nullptr;
  bool running_ = false;
  furby::HalfRate half_rate_;
  adc_digi_output_data_t frame_[kFrameValues];
  size_t pending_ = 0;
  size_t next_ = 0;
};

// The DAC's clock cannot go down to 16 kHz, so it runs at twice that with interpolated samples.
class DacSpeaker : public Speaker {
 public:
  explicit DacSpeaker(const furby::Settings& settings)
      : mask_(settings.pins.dac == 26 ? DAC_CHANNEL_MASK_CH1 : DAC_CHANNEL_MASK_CH0) {}
  ~DacSpeaker() override { stop(); }

  bool start() override {
    if (handle_ != nullptr) return true;
    dac_continuous_config_t config = {};
    config.chan_mask = mask_;
    config.desc_num = 4;
    config.buf_size = 2 * furby::kBlockSamples;
    config.freq_hz = 2 * furby::kSampleRate;
    config.clk_src = DAC_DIGI_CLK_SRC_DEFAULT;
    config.chan_mode = DAC_CHANNEL_MODE_SIMUL;
    if (!check(dac_continuous_new_channels(&config, &handle_), "DAC")) return false;
    if (check(dac_continuous_enable(handle_), "DAC start")) {
      enabled_ = true;
      return true;
    }
    stop();
    return false;
  }

  void stop() override {
    if (handle_ == nullptr) return;
    if (enabled_) dac_continuous_disable(handle_);
    dac_continuous_del_channels(handle_);
    handle_ = nullptr;
    enabled_ = false;
  }

  bool write(const int16_t* samples, size_t count) override {
    if (handle_ == nullptr) return false;
    uint8_t codes[256];
    for (size_t done = 0; done < count;) {
      const size_t n = std::min(count - done, sizeof(codes) / 2);
      for (size_t i = 0; i < n; ++i) {
        const int16_t sample = samples[done + i];
        codes[2 * i] = shaper_.convert(static_cast<int16_t>((previous_ + sample) / 2));
        codes[2 * i + 1] = shaper_.convert(sample);
        previous_ = sample;
      }
      if (dac_continuous_write(handle_, codes, 2 * n, nullptr, kTimeoutMs) != ESP_OK) return false;
      done += n;
    }
    return true;
  }

 private:
  dac_channel_mask_t mask_;
  dac_continuous_handle_t handle_ = nullptr;
  bool enabled_ = false;
  furby::DacShaper shaper_;
  int16_t previous_ = 0;
};

}  // namespace

std::unique_ptr<Microphone> makeAnalogMicrophone(const furby::Settings& settings,
                                                 SharedAdc& shared_adc) {
  return std::make_unique<AnalogMicrophone>(settings, shared_adc);
}

std::unique_ptr<Speaker> makeDacSpeaker(const furby::Settings& settings) {
  return std::make_unique<DacSpeaker>(settings);
}
