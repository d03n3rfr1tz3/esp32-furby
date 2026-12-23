#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <unity.h>

#include <string>
#include <vector>

#include "furby_assist/server.h"
#include "furby_assist/session.h"
#include "furby_assist/wire.h"

using namespace furby;

void setUp() {}
void tearDown() {}

namespace {

struct Recorded {
  std::string type;
  JsonDocument data;
  std::string payload;
};

class Recorder : public EventHandler {
 public:
  void onEvent(const std::string& type, JsonVariantConst data, size_t) override {
    events.emplace_back();
    events.back().type = type;
    events.back().data.set(data);
  }
  size_t onPayload(const uint8_t* data, size_t size) override {
    const size_t taken = std::min(size, limit);
    events.back().payload.append(reinterpret_cast<const char*>(data), taken);
    return taken;
  }
  std::vector<Recorded> events;
  size_t limit = SIZE_MAX;
};

size_t feed(EventReader& reader, const std::string& text, EventHandler& handler) {
  return reader.feed(reinterpret_cast<const uint8_t*>(text.data()), text.size(), handler);
}

// Home Assistant, the microphone and the speaker around one session.
struct Rig {
  AssistPort port;
  Capture capture;
  Playback playback;
  Settings::Voice config;
  SatelliteSession session{config, port, capture, playback};
  Millis now = 1000;
  std::vector<Recorded> sent;

  Rig() {
    capture.configure(250, 0);
    session.open(now);
    port.setAnnouncementsAllowed(true);
  }

  void run(Millis duration) {
    int16_t block[kBlockSamples];
    for (const Millis end = now + duration; now < end; now += 16) {
      if (!playback.render(block, kBlockSamples)) {
        std::fill_n(block, kBlockSamples, int16_t{1000});
        capture.feed(block, kBlockSamples);
      }
      session.tick(now, true);
      collect();
    }
  }
  void collect() {
    Recorder recorder;
    EventReader reader;
    const std::string out = std::move(session.output());
    session.output().clear();
    feed(reader, out, recorder);
    TEST_ASSERT_FALSE(reader.failed());
    for (Recorded& event : recorder.events) sent.push_back(std::move(event));
  }
  void receive(const char* type, const char* json = "{}") {
    JsonDocument data;
    deserializeJson(data, json);
    session.onEvent(type, data.as<JsonVariantConst>(), 0);
    collect();
  }
  // Streams `ms` of audio the way Home Assistant does, honouring back-pressure.
  void receiveAudio(Millis ms) {
    const std::vector<int16_t> pcm(ms * 22050 / 1000, 4000);
    const auto* bytes = reinterpret_cast<const uint8_t*>(pcm.data());
    session.onEvent("audio-chunk", {}, pcm.size() * 2);
    for (size_t done = 0; done < pcm.size() * 2;) {
      const size_t taken = session.onPayload(bytes + done, pcm.size() * 2 - done);
      done += taken;
      if (taken == 0) run(16);
    }
  }
  void startAudio() { receive("audio-start", R"({"rate":22050,"width":2,"channels":1})"); }

  int count(const char* type) const {
    int n = 0;
    for (const Recorded& event : sent) n += event.type == type ? 1 : 0;
    return n;
  }
  const Recorded* last(const char* type) const {
    for (auto it = sent.rbegin(); it != sent.rend(); ++it) {
      if (it->type == type) return &*it;
    }
    return nullptr;
  }
  std::string lastStage() const {
    const Recorded* run = last("run-pipeline");
    return run != nullptr ? run->data["start_stage"].as<std::string>() : "";
  }
  std::vector<AssistEvent> events() {
    std::vector<AssistEvent> result;
    while (auto event = port.nextEvent()) result.push_back(*event);
    return result;
  }
  std::string lastError() {
    std::string code;
    for (const AssistEvent& event : events()) {
      if (event.kind == AssistEvent::Kind::kError) code = event.text;
    }
    return code;
  }
  void expect(AssistState state) {
    TEST_ASSERT_EQUAL_STRING(toString(state), toString(port.state()));
  }
};

// A full question and answer after the run has been requested.
void converse(Rig& rig) {
  rig.receive("transcribe", R"({"language":"de"})");
  rig.run(500);
  rig.receive("voice-started");
  rig.receive("voice-stopped");
  rig.expect(AssistState::kThinking);
  rig.receive("transcript", R"({"text":"Wie spät ist es?"})");
  rig.receive("synthesize", R"({"text":"Spät."})");
  rig.startAudio();
  rig.expect(AssistState::kSpeaking);
  rig.receiveAudio(1000);
  rig.receive("audio-stop");
}

}  // namespace

// --- wire format -------------------------------------------------------------------------------

void test_reader_accepts_any_fragmentation() {
  std::string stream =
      "{\"type\":\"a\",\"data\":{\"x\":1}}\n"
      "{\"type\":\"b\",\"data_length\":9,\"payload_length\":4}\n{\"y\": 22}wxyz"
      "{\"type\":\"c\"}\n";
  for (size_t piece = 1; piece <= stream.size(); ++piece) {
    EventReader reader;
    Recorder recorder;
    for (size_t at = 0; at < stream.size(); at += piece) {
      const std::string part = stream.substr(at, piece);
      TEST_ASSERT_EQUAL(part.size(), feed(reader, part, recorder));
    }
    TEST_ASSERT_EQUAL(3, recorder.events.size());
    TEST_ASSERT_EQUAL(1, recorder.events[0].data["x"].as<int>());
    TEST_ASSERT_EQUAL(22, recorder.events[1].data["y"].as<int>());
    TEST_ASSERT_EQUAL_STRING("wxyz", recorder.events[1].payload.c_str());
    TEST_ASSERT_EQUAL_STRING("c", recorder.events[2].type.c_str());
  }
}

void test_reader_pauses_when_the_handler_is_full() {
  EventReader reader;
  Recorder recorder;
  recorder.limit = 0;
  const std::string head = "{\"type\":\"p\",\"payload_length\":5}\n";
  const std::string stream = head + "12345{\"type\":\"q\"}\n";
  size_t used = feed(reader, stream, recorder);
  TEST_ASSERT_EQUAL(head.size(), used);
  recorder.limit = 3;
  used += feed(reader, stream.substr(used), recorder);
  TEST_ASSERT_EQUAL(stream.size(), used);
  TEST_ASSERT_EQUAL_STRING("12345", recorder.events[0].payload.c_str());
  TEST_ASSERT_EQUAL(2, recorder.events.size());
}

void test_reader_refuses_hostile_input() {
  const std::string hostile[] = {
      "not json\n",
      "{}\n",
      "{\"type\":5}\n",
      "{\"type\":\"a\",\"payload_length\":-1}\n",
      "{\"type\":\"a\",\"payload_length\":99999999999}\n",
      "{\"type\":\"a\",\"data_length\":-7}\n",
      std::string(EventReader::kMaxHeader + 1, 'x'),
  };
  for (const std::string& text : hostile) {
    EventReader reader;
    Recorder recorder;
    feed(reader, text, recorder);
    TEST_ASSERT_TRUE_MESSAGE(reader.failed(), text.substr(0, 40).c_str());
    TEST_ASSERT_EQUAL(0, recorder.events.size());
  }
}

void test_reader_skips_oversized_data_but_stays_in_step() {
  EventReader reader;
  Recorder recorder;
  const std::string big(EventReader::kMaxData + 1, ' ');
  feed(reader,
       "{\"type\":\"a\",\"data_length\":" + std::to_string(big.size()) + "}\n" + big +
           "{\"type\":\"b\"}\n",
       recorder);
  TEST_ASSERT_FALSE(reader.failed());
  TEST_ASSERT_EQUAL(2, recorder.events.size());
}

// --- session -----------------------------------------------------------------------------------

void test_push_to_talk_round_trip() {
  Rig rig;
  rig.run(100);
  rig.port.pressToTalk();
  rig.run(16);
  rig.expect(AssistState::kListening);  // at once, before anything went over the network
  rig.run(100);
  TEST_ASSERT_EQUAL_STRING("asr", rig.lastStage().c_str());
  converse(rig);
  TEST_ASSERT_GREATER_THAN(10, rig.count("audio-chunk"));
  TEST_ASSERT_EQUAL(1024, rig.last("audio-chunk")->payload.size());
  TEST_ASSERT_EQUAL(16000, rig.last("audio-chunk")->data["rate"].as<int>());
  TEST_ASSERT_EQUAL(0, rig.count("played"));
  rig.run(2000);
  TEST_ASSERT_EQUAL(1, rig.count("played"));
  rig.expect(AssistState::kIdle);
  TEST_ASSERT_EQUAL_STRING("", rig.lastError().c_str());
  TEST_ASSERT_EQUAL(1, rig.count("run-pipeline"));
}

void test_microphone_is_silent_after_the_command() {
  Rig rig;
  rig.port.pressToTalk();
  rig.run(100);
  rig.receive("transcribe");
  rig.run(500);
  rig.receive("voice-stopped");
  const int chunks = rig.count("audio-chunk");
  rig.run(1000);
  TEST_ASSERT_EQUAL(chunks, rig.count("audio-chunk"));
}

void test_wake_word_only_while_wanted() {
  Rig rig;
  rig.run(1000);
  TEST_ASSERT_EQUAL(0, rig.count("run-pipeline"));
  TEST_ASSERT_EQUAL(0, rig.count("audio-chunk"));
  rig.port.setWakeWordWanted(true);
  rig.run(100);
  TEST_ASSERT_EQUAL_STRING("wake", rig.lastStage().c_str());
  rig.receive("detect");
  rig.run(500);
  TEST_ASSERT_TRUE(rig.port.wakeWordActive());
  rig.expect(AssistState::kIdle);
  rig.receive("detection", R"({"name":"hey_furby"})");
  rig.expect(AssistState::kListening);
  converse(rig);
  rig.run(3000);
  TEST_ASSERT_EQUAL(2, rig.count("run-pipeline"));  // and it waits for the next one
  rig.receive("detect");
  rig.run(16);

  rig.port.setWakeWordWanted(false);  // lifted off the dock
  rig.run(100);
  TEST_ASSERT_EQUAL_STRING("audio-stop", rig.sent.back().type.c_str());
  TEST_ASSERT_FALSE(rig.port.wakeWordActive());
}

void test_push_to_talk_out_of_a_wake_word_run_waits_for_the_handover() {
  Rig rig;
  rig.port.setWakeWordWanted(true);
  rig.run(100);
  rig.receive("detect");
  rig.run(500);
  rig.port.pressToTalk();
  rig.run(16);
  rig.expect(AssistState::kListening);
  TEST_ASSERT_EQUAL(1, rig.count("audio-stop"));
  rig.run(350);
  TEST_ASSERT_EQUAL(1, rig.count("run-pipeline"));
  const int before = rig.count("audio-chunk");
  rig.run(80);
  TEST_ASSERT_EQUAL_STRING("asr", rig.lastStage().c_str());
  // What was said during the handover follows in one go: 400 ms are 12 chunks.
  TEST_ASSERT_GREATER_THAN(before + 11, rig.count("audio-chunk"));
  rig.receive("error", R"({"code":"wake-stream-failed"})");  // hits the new run
  rig.expect(AssistState::kIdle);
}

void test_late_error_of_the_old_run_is_ignored() {
  Rig rig;
  rig.port.setWakeWordWanted(true);
  rig.run(100);
  rig.receive("detect");
  rig.port.pressToTalk();
  rig.run(32);
  rig.receive("error", R"({"code":"wake-stream-failed"})");
  rig.expect(AssistState::kListening);
  rig.run(500);
  TEST_ASSERT_EQUAL_STRING("asr", rig.lastStage().c_str());
}

void test_unconfirmed_run_is_requested_once_more_then_fails() {
  Rig rig;
  rig.port.pressToTalk();
  rig.run(3500);
  TEST_ASSERT_EQUAL(2, rig.count("run-pipeline"));
  rig.expect(AssistState::kListening);
  rig.run(4000);
  TEST_ASSERT_EQUAL(2, rig.count("run-pipeline"));
  rig.expect(AssistState::kIdle);
  TEST_ASSERT_EQUAL_STRING("no-answer", rig.lastError().c_str());
}

void test_wake_word_run_is_renewed_and_backs_off() {
  Rig rig;
  rig.port.setWakeWordWanted(true);
  rig.run(100);
  rig.receive("detect");
  rig.run(61000);
  TEST_ASSERT_EQUAL(2, rig.count("run-pipeline"));
  rig.receive("detect");
  rig.port.renewWakeWord();
  rig.run(1000);
  TEST_ASSERT_EQUAL(3, rig.count("run-pipeline"));
  rig.receive("error", R"({"code":"wake-provider-missing"})");
  rig.run(4000);
  TEST_ASSERT_EQUAL(3, rig.count("run-pipeline"));
  rig.run(2000);
  TEST_ASSERT_EQUAL(4, rig.count("run-pipeline"));
  rig.receive("error", R"({"code":"wake-provider-missing"})");
  rig.run(8000);
  TEST_ASSERT_EQUAL(4, rig.count("run-pipeline"));
  TEST_ASSERT_EQUAL_STRING("", rig.lastError().c_str());  // not worth an error signal
}

void test_errors_and_timeouts_return_to_idle() {
  Rig rig;
  rig.port.pressToTalk();
  rig.run(100);
  rig.receive("transcribe");
  rig.receive("error", R"({"code":"stt-stream-failed","text":"x"})");
  rig.expect(AssistState::kIdle);
  TEST_ASSERT_EQUAL_STRING("stt-stream-failed", rig.lastError().c_str());

  rig.port.pressToTalk();
  rig.run(600);
  rig.receive("transcribe");
  rig.run(15100);  // nobody stops talking
  rig.expect(AssistState::kThinking);
  TEST_ASSERT_EQUAL(1, rig.count("audio-stop"));
  rig.run(30100);  // and no answer ever comes
  rig.expect(AssistState::kIdle);
  TEST_ASSERT_EQUAL_STRING("timeout", rig.lastError().c_str());
}

void test_silence_is_not_an_error() {
  Rig rig;
  rig.port.pressToTalk();
  rig.run(100);
  rig.receive("transcribe");
  rig.receive("error", R"({"code":"stt-no-text-recognized"})");
  rig.expect(AssistState::kIdle);
  TEST_ASSERT_EQUAL_STRING("", rig.lastError().c_str());
}

void test_connection_loss_mid_request_is_visible() {
  Rig rig;
  rig.port.pressToTalk();
  rig.run(100);
  rig.session.close(rig.now);
  rig.expect(AssistState::kOffline);
  TEST_ASSERT_EQUAL_STRING("connection-lost", rig.lastError().c_str());
  rig.port.pressToTalk();
  rig.run(16);
  TEST_ASSERT_EQUAL_STRING("not-connected", rig.lastError().c_str());
  rig.session.open(rig.now);
  rig.port.pressToTalk();
  rig.run(100);
  rig.expect(AssistState::kListening);
}

void test_second_press_ends_the_command() {
  Rig rig;
  rig.port.pressToTalk();
  rig.run(100);
  rig.receive("transcribe");
  rig.run(1000);
  rig.port.pressToTalk();
  rig.run(16);
  rig.expect(AssistState::kThinking);
  TEST_ASSERT_EQUAL(1, rig.count("audio-stop"));
}

void test_press_interrupts_the_answer() {
  Rig rig;
  rig.port.pressToTalk();
  rig.run(100);
  converse(rig);
  rig.port.pressToTalk();
  rig.run(16);
  rig.expect(AssistState::kListening);
  TEST_ASSERT_EQUAL(1, rig.count("played"));
  rig.run(1000);
  TEST_ASSERT_EQUAL(2, rig.count("run-pipeline"));
  rig.receive("transcribe");
  rig.expect(AssistState::kListening);
}

void test_press_while_the_answer_still_streams_in() {
  Rig rig;
  rig.port.pressToTalk();
  rig.run(100);
  rig.receive("transcribe");
  rig.receive("voice-stopped");
  rig.startAudio();
  rig.receiveAudio(500);
  rig.port.pressToTalk();
  rig.run(100);
  TEST_ASSERT_EQUAL(0, rig.count("played"));
  rig.receiveAudio(5000);  // swallowed without waiting for the speaker
  rig.receive("audio-stop");
  TEST_ASSERT_EQUAL(1, rig.count("played"));
  rig.expect(AssistState::kListening);
  rig.run(500);
  TEST_ASSERT_EQUAL(2, rig.count("run-pipeline"));
}

void test_announcement_plays_and_the_wake_word_run_resumes() {
  Rig rig;
  rig.port.setWakeWordWanted(true);
  rig.run(100);
  rig.receive("detect");
  rig.run(100);
  rig.startAudio();
  rig.expect(AssistState::kAnnouncing);
  rig.receiveAudio(1500);
  rig.receive("audio-stop");
  rig.run(200);
  TEST_ASSERT_EQUAL(0, rig.count("played"));
  rig.run(2000);
  TEST_ASSERT_EQUAL(1, rig.count("played"));
  rig.run(500);
  TEST_ASSERT_EQUAL(2, rig.count("run-pipeline"));
}

void test_suppressed_announcement_is_acknowledged_silently() {
  Rig rig;
  rig.port.setAnnouncementsAllowed(false);
  rig.startAudio();
  rig.receiveAudio(3000);
  TEST_ASSERT_FALSE(rig.playback.speaking());
  rig.receive("audio-stop");
  TEST_ASSERT_EQUAL(1, rig.count("played"));
  rig.expect(AssistState::kIdle);
}

void test_answers_are_not_subject_to_the_announcement_gate() {
  Rig rig;
  rig.port.setAnnouncementsAllowed(false);
  rig.port.pressToTalk();
  rig.run(100);
  converse(rig);
  rig.expect(AssistState::kSpeaking);
}

void test_interrupt_makes_room_for_an_alarm() {
  Rig rig;
  rig.startAudio();
  rig.receiveAudio(800);
  rig.receive("audio-stop");
  rig.port.interrupt();
  rig.run(16);
  TEST_ASSERT_EQUAL(1, rig.count("played"));
  rig.startAudio();
  rig.expect(AssistState::kAnnouncing);
  rig.receiveAudio(300);
  rig.receive("audio-stop");
  rig.run(1000);
  TEST_ASSERT_EQUAL(2, rig.count("played"));
}

void test_interrupt_during_a_question_turns_the_next_audio_into_an_announcement() {
  Rig rig;
  rig.port.pressToTalk();
  rig.run(100);
  rig.receive("transcribe");
  rig.receive("voice-stopped");
  rig.port.interrupt();
  rig.run(16);
  rig.expect(AssistState::kIdle);
  rig.startAudio();
  rig.expect(AssistState::kAnnouncing);
}

void test_broken_off_stream_does_not_hang() {
  Rig rig;
  rig.startAudio();
  rig.receiveAudio(300);
  rig.run(21000);
  rig.expect(AssistState::kIdle);
  TEST_ASSERT_EQUAL(1, rig.count("played"));
}

void test_unsupported_audio_is_an_error() {
  Rig rig;
  rig.receive("audio-start", R"({"rate":22050,"width":4,"channels":1})");
  rig.expect(AssistState::kIdle);
  TEST_ASSERT_EQUAL_STRING("unsupported-audio", rig.lastError().c_str());
  rig.receive("audio-stop");
  TEST_ASSERT_EQUAL(1, rig.count("played"));
}

void test_signs_of_life_during_long_playback() {
  Rig rig;
  rig.startAudio();
  rig.receiveAudio(1000);
  const int before = rig.count("pong");
  rig.receiveAudio(9000);
  TEST_ASSERT_GREATER_OR_EQUAL(before + 3, rig.count("pong"));
}

void test_timer_is_reported() {
  Rig rig;
  rig.events();
  rig.receive("timer-finished", R"({"id":"1"})");
  const auto events = rig.events();
  TEST_ASSERT_EQUAL(1, events.size());
  TEST_ASSERT_TRUE(events[0].kind == AssistEvent::Kind::kTimerFinished);
}

// --- server ------------------------------------------------------------------------------------

namespace {

struct Client {
  explicit Client(uint16_t port) : fd(socket(AF_INET, SOCK_STREAM, 0)) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    TEST_ASSERT_EQUAL(0, connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)));
  }
  ~Client() { ::close(fd); }
  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;

  void say(const std::string& text) const {
    TEST_ASSERT_EQUAL(text.size(), send(fd, text.data(), text.size(), MSG_NOSIGNAL));
  }
  // Reads what is there; true while the connection is open.
  bool read(Recorder& into) {
    uint8_t buffer[4096];
    const ssize_t n = recv(fd, buffer, sizeof(buffer), MSG_DONTWAIT);
    if (n > 0) reader.feed(buffer, static_cast<size_t>(n), into);
    return n != 0;
  }
  int fd;
  EventReader reader;
};

struct ServerRig {
  AssistPort port;
  Capture capture;
  Playback playback;
  SatelliteSession session{Settings::Voice{}, port, capture, playback};
  SatelliteServer server{session, {"Furby", "1.2.3"}};
  Millis now = 1000;
  ServerRig() { TEST_ASSERT_TRUE(server.listen(0)); }
  void run(int rounds = 5) {
    for (int i = 0; i < rounds; ++i) server.poll(now += 10, 2);
  }
};

}  // namespace

void test_server_answers_describe_on_any_connection() {
  ServerRig rig;
  Client home_assistant(rig.server.port());
  home_assistant.say("{\"type\":\"run-satellite\"}\n");
  rig.run();
  TEST_ASSERT_TRUE(rig.port.state() == AssistState::kIdle);
  Client probe(rig.server.port());
  probe.say("{\"type\":\"describe\"}\n");
  rig.run();
  Recorder answer;
  probe.read(answer);
  TEST_ASSERT_EQUAL(1, answer.events.size());
  TEST_ASSERT_EQUAL_STRING("info", answer.events[0].type.c_str());
  TEST_ASSERT_EQUAL_STRING("Furby", answer.events[0].data["satellite"]["name"].as<const char*>());
  TEST_ASSERT_TRUE(answer.events[0].data["asr"].is<JsonArrayConst>());
  TEST_ASSERT_TRUE(rig.port.state() == AssistState::kIdle);  // undisturbed
}

void test_server_ping_takeover_and_disconnect() {
  ServerRig rig;
  Recorder first_got;
  Recorder second_got;
  Client first(rig.server.port());
  first.say("{\"type\":\"run-satellite\"}\n{\"type\":\"ping\",\"data\":{\"text\":\"hi\"}}\n");
  rig.run();
  first.read(first_got);
  TEST_ASSERT_EQUAL_STRING("pong", first_got.events.at(0).type.c_str());
  TEST_ASSERT_EQUAL_STRING("hi", first_got.events[0].data["text"].as<const char*>());
  {
    Client second(rig.server.port());
    second.say("{\"type\":\"run-satellite\"}\n");
    rig.run();
    TEST_ASSERT_FALSE(first.read(first_got));  // closed in favour of the newer one
    TEST_ASSERT_TRUE(rig.port.state() == AssistState::kIdle);
  }
  rig.run();
  TEST_ASSERT_TRUE(rig.port.state() == AssistState::kOffline);
}

void test_server_drops_silent_and_malformed_peers() {
  ServerRig rig;
  Recorder got;
  Client silent(rig.server.port());
  silent.say("{\"type\":\"run-satellite\"}\n");
  rig.run();
  rig.now += 16000;
  rig.run();
  TEST_ASSERT_TRUE(rig.port.state() == AssistState::kOffline);

  Client broken(rig.server.port());
  broken.say("GET / HTTP/1.1\r\n\r\n");
  rig.run();
  TEST_ASSERT_FALSE(broken.read(got));
}

void test_server_survives_more_clients_than_slots() {
  ServerRig rig;
  Client home_assistant(rig.server.port());
  home_assistant.say("{\"type\":\"run-satellite\"}\n");
  rig.run();
  std::vector<std::unique_ptr<Client>> crowd;
  for (int i = 0; i < 12; ++i) {
    crowd.push_back(std::make_unique<Client>(rig.server.port()));
    rig.run();
  }
  crowd.back()->say("{\"type\":\"describe\"}\n");
  rig.run();
  Recorder answer;
  crowd.back()->read(answer);
  TEST_ASSERT_EQUAL(1, answer.events.size());
  TEST_ASSERT_TRUE(rig.port.state() == AssistState::kIdle);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_reader_accepts_any_fragmentation);
  RUN_TEST(test_reader_pauses_when_the_handler_is_full);
  RUN_TEST(test_reader_refuses_hostile_input);
  RUN_TEST(test_reader_skips_oversized_data_but_stays_in_step);
  RUN_TEST(test_push_to_talk_round_trip);
  RUN_TEST(test_microphone_is_silent_after_the_command);
  RUN_TEST(test_wake_word_only_while_wanted);
  RUN_TEST(test_push_to_talk_out_of_a_wake_word_run_waits_for_the_handover);
  RUN_TEST(test_late_error_of_the_old_run_is_ignored);
  RUN_TEST(test_unconfirmed_run_is_requested_once_more_then_fails);
  RUN_TEST(test_wake_word_run_is_renewed_and_backs_off);
  RUN_TEST(test_errors_and_timeouts_return_to_idle);
  RUN_TEST(test_silence_is_not_an_error);
  RUN_TEST(test_connection_loss_mid_request_is_visible);
  RUN_TEST(test_second_press_ends_the_command);
  RUN_TEST(test_press_interrupts_the_answer);
  RUN_TEST(test_press_while_the_answer_still_streams_in);
  RUN_TEST(test_announcement_plays_and_the_wake_word_run_resumes);
  RUN_TEST(test_suppressed_announcement_is_acknowledged_silently);
  RUN_TEST(test_answers_are_not_subject_to_the_announcement_gate);
  RUN_TEST(test_interrupt_makes_room_for_an_alarm);
  RUN_TEST(test_interrupt_during_a_question_turns_the_next_audio_into_an_announcement);
  RUN_TEST(test_broken_off_stream_does_not_hang);
  RUN_TEST(test_unsupported_audio_is_an_error);
  RUN_TEST(test_signs_of_life_during_long_playback);
  RUN_TEST(test_timer_is_reported);
  RUN_TEST(test_server_answers_describe_on_any_connection);
  RUN_TEST(test_server_ping_takeover_and_disconnect);
  RUN_TEST(test_server_drops_silent_and_malformed_peers);
  RUN_TEST(test_server_survives_more_clients_than_slots);
  return UNITY_END();
}
