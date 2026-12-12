// No codecs, display, audio device or game data required.
#include "../../host/avpro_video.h"
#include <cassert>
#include <future>

using namespace bunker::windows;
using namespace std::chrono_literals;

static void checkPixels(int width, int pitch) {
  constexpr int height = 7;
  const int stride = std::abs(pitch);
  std::vector<uint8_t> source(2 + height * stride), actual(4 + height * width * 4, 0xcd);
  for (size_t i = 0; i < source.size(); ++i) source[i] = uint8_t(i * 29 + 17);
  const auto *first = source.data() + 1 + (pitch < 0 ? (height - 1) * stride : 0);
  auto expected = actual;
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x) {
      const auto *pixel = first + pitch * y + 4 * x;
      auto *dst = expected.data() + 2 + ((height - 1 - y) * width + x) * 4;
      dst[0] = pixel[2]; dst[1] = pixel[1]; dst[2] = pixel[0]; dst[3] = 255;
    }
  video::CopyRgb32(first, pitch, actual.data() + 2, width, height);
  assert(actual == expected);
}

struct Queue : video::Decoder {
  using Decoder::Begin;
  using Decoder::Push;
  void fill() {
    for (size_t i = 1; i <= kQueue; ++i) {
      video::Frame frame;
      int64_t seek;
      assert(Begin(frame, seek) && seek == -1);
      frame.pts_ms = int64_t(i * 10);
      frame.rgba.assign(32, uint8_t(i));
      Push(std::move(frame));
    }
  }
  void stop() {
    std::lock_guard lock(mutex_);
    stop_ = true;
    space_.notify_all();
  }
};

static void checkQueue() {
  Queue q;
  q.fill();
  video::Frame display;
  assert(!q.TakeDue(9, display));
  assert(q.TakeDue(32, display) && display.pts_ms == 30 && display.rgba.front() == 3);
  auto *pixels = display.rgba.data();
  q.Recycle(display);
  video::Frame decoding;
  int64_t seek;
  assert(q.Begin(decoding, seek) && seek == -1 && decoding.rgba.data() == pixels);
  q.Seek(830);
  q.Push(std::move(decoding));  // A pre-seek frame was still being converted.
  assert(!q.TakeDue(900, display));
  assert(q.Begin(decoding, seek) && seek == 830);

  for (bool stop : {false, true}) {
    Queue full;
    full.fill();
    auto worker = std::async(std::launch::async, [&] { return full.Begin(decoding, seek); });
    assert(worker.wait_for(5ms) == std::future_status::timeout);
    if (stop) full.stop();
    else full.Seek(127);
    assert(worker.wait_for(5s) == std::future_status::ready);
    assert(worker.get() == !stop);
    if (!stop) assert(seek == 127);
  }
}

static void checkPlayback() {
  using namespace avpro_video;
  Playback p;
  std::promise<Movie> request;
  p.opening = request.get_future();
  assert(!p.Poll() && !p.opened && !p.Play());
  p.Seek(450);
  assert(!p.playing && p.Now() == 450);
  request.set_value({12000, std::make_shared<Queue>(), {}});
  assert(p.Poll() && p.opened && p.timed && p.playing && p.position_ms == 450);
  assert(p.duration_ms == 12000 && !p.Poll() && !p.Play());
  p.started -= 500ms;
  p.Halt(true);
  assert(p.paused && !p.playing && p.Now() >= 950);
  p.Seek(-5);
  assert(p.Now() == 0 && p.Play());
  p.Halt(false);
  assert(!p.paused && !p.playing);
  p.Seek(15000);
  assert(p.Now() == 12000);
  p.finished = true;
  assert(p.Play() && !p.finished && p.position_ms == 0);

  for (bool pause : {false, true}) {
    Playback pending;
    std::promise<Movie> source;
    pending.opening = source.get_future();
    pending.Play();
    pending.Halt(pause);
    source.set_value({4700, {}, {}});
    assert(pending.Poll() && pending.paused == pause && !pending.playing);
    assert(pending.timed && pending.duration_ms == 4700 && pending.Play());
  }
  std::promise<Movie> stale;
  p = Playback{};
  p.opening = stale.get_future();
  p.Play();
  p = Playback{};
  p.Ready({});  // Missing-file fallback replaces the old request.
  stale.set_value({4000, {}, {}});
  assert(!p.Poll() && p.opened && !p.playing && !p.timed && p.duration_ms == 1000);
}

int main() {
  for (int width : {1, 3, 4, 5, 16, 1279, 1280, 1334})
    for (int sign : {-1, 1}) checkPixels(width, sign * (4 * width + 13));
  checkQueue();
  checkPlayback();
}
