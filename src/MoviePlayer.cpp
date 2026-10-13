#include "MoviePlayer.h"

#include <Arduino.h>
#include <JPEGDEC.h>
#include <SD_MMC.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <new>
#include <string>

#include "AudioHooks.h"
#include "St77916Driver.h"

namespace drehklang::experiment {
namespace {

// Per-task CPU time between two snapshots (FreeRTOS run-time stats).
constexpr UBaseType_t kMaxTasks = 40;
struct TaskSnapshot {
  TaskStatus_t tasks[kMaxTasks];
  UBaseType_t count = 0;
  configRUN_TIME_COUNTER_TYPE total = 0;
};

void snapshot(TaskSnapshot &shot) {
  shot.count = uxTaskGetSystemState(shot.tasks, kMaxTasks, &shot.total);
}

void printLoad(const TaskSnapshot &before, const TaskSnapshot &after) {
  // Total counts both cores' time once: share of one core = 2 x share.
  const double total = static_cast<double>(after.total - before.total);
  for (UBaseType_t i = 0; i < after.count; ++i) {
    const TaskStatus_t &task = after.tasks[i];
    configRUN_TIME_COUNTER_TYPE earlier = 0;
    for (UBaseType_t j = 0; j < before.count; ++j) {
      if (before.tasks[j].xHandle == task.xHandle) earlier = before.tasks[j].ulRunTimeCounter;
    }
    const double share = 100.0 * (task.ulRunTimeCounter - earlier) / total;
    if (share < 0.5) continue;
    Serial.printf("[load] %-16s core %2d prio %2u  %5.1f %%\n", task.pcTaskName,
                  static_cast<int>(task.xCoreID), static_cast<unsigned>(task.uxCurrentPriority),
                  share);
  }
}


constexpr int64_t kFrameUs = 40000;  // 25 fps.
constexpr size_t kMaxFrameBytes = 64 * 1024;
constexpr int kStripes = 2;
constexpr int kStripeWidth = 320;
constexpr int kStripeRows = 16;
// What the I2S DMA holds ahead of the jack: 16 buffers of 256 frames.
constexpr uint32_t kDmaLatencyFrames = 16 * 256;
// Decoding is the heavy part and gets core 1 (the caller) to itself; the
// push runs on core 0 above the library's decoder (prio 2): the sound has
// ~280 ms of buffers to catch up from, a late stripe has none.
constexpr BaseType_t kPushCore = 0;
constexpr UBaseType_t kPushPriority = 3;

struct Stripe {
  uint16_t *pixels = nullptr;
  int x = 0, y = 0, width = 0, rows = 0;
};

struct Movie {
  fs::File file;
  uint32_t moviEnd = 0;
  JPEGDEC *decoder = nullptr;
  uint8_t *frame = nullptr;
  Stripe stripes[kStripes];
  QueueHandle_t freeStripes = nullptr;
  QueueHandle_t filledStripes = nullptr;
  drivers::Esp32AudioI2SDriver *audio = nullptr;
  ui::LvglGlue *glue = nullptr;
  SemaphoreHandle_t pushDone = nullptr;
  uint64_t pushUs = 0;
  uint32_t maxPushUs = 0;
  bool pushGaveUp = false;
  int x0 = 0, y0 = 0, height = 0;
  // Written by the decode task, read once it is done.
  uint32_t shown = 0, dropped = 0;
  uint64_t decodeUs = 0;
  uint32_t maxDecodeUs = 0;
  int64_t maxLateUs = 0;
  int64_t endDriftUs = 0;
  bool decoderInternal = false;
};

uint32_t readU32(fs::File &file) {
  uint8_t b[4] = {};
  file.read(b, 4);
  return b[0] | (b[1] << 8) | (b[2] << 16) | (static_cast<uint32_t>(b[3]) << 24);
}

uint32_t seekToMovi(fs::File &file) {
  char id[4];
  if (file.read(reinterpret_cast<uint8_t *>(id), 4) != 4 || memcmp(id, "RIFF", 4) != 0) return 0;
  readU32(file);
  file.read(reinterpret_cast<uint8_t *>(id), 4);
  while (file.available() >= 8) {
    file.read(reinterpret_cast<uint8_t *>(id), 4);
    const uint32_t size = readU32(file);
    const uint32_t body = file.position();
    if (memcmp(id, "LIST", 4) == 0) {
      char type[4];
      file.read(reinterpret_cast<uint8_t *>(type), 4);
      if (memcmp(type, "movi", 4) == 0) return body + size;
    }
    file.seek(body + size + (size & 1));
  }
  return 0;
}

// Microseconds of sound that have reached the jack.
int64_t audioClockUs() {
  const uint32_t rate = drivers::decoderRate();
  const uint32_t frames = drivers::outputFrames();
  if (rate == 0 || frames <= kDmaLatencyFrames) return 0;
  return static_cast<int64_t>(frames - kDmaLatencyFrames) * 1000000 / rate;
}

// JPEGDEC hands over a full-width strip; copied into a free stripe and
// queued for the loop to push, so the next strip decodes meanwhile.
int queueStrip(JPEGDRAW *block) {
  auto *movie = static_cast<Movie *>(block->pUser);
  const int rows = std::min(block->iHeight, movie->height - block->y);
  if (rows <= 0) return 1;
  int8_t index = 0;
  xQueueReceive(movie->freeStripes, &index, portMAX_DELAY);
  Stripe &stripe = movie->stripes[index];
  memcpy(stripe.pixels, block->pPixels, static_cast<size_t>(block->iWidth) * rows * 2);
  stripe.x = movie->x0 + block->x;
  stripe.y = movie->y0 + block->y;
  stripe.width = block->iWidth;
  stripe.rows = rows;
  xQueueSend(movie->filledStripes, &index, portMAX_DELAY);
  return 1;
}

void decodeFrame(Movie &movie, uint32_t size) {
  movie.file.read(movie.frame, size);
  if (size & 1) movie.file.seek(movie.file.position() + 1);
  const int64_t start = esp_timer_get_time();
  if (movie.decoder->openRAM(movie.frame, static_cast<int>(size), queueStrip)) {
    movie.x0 = (drivers::kLcdHorRes - movie.decoder->getWidth()) / 2;
    movie.height = movie.decoder->getHeight();
    movie.y0 = (drivers::kLcdVerRes - movie.height) / 2;
    movie.decoder->setUserPointer(&movie);
    movie.decoder->setMaxOutputSize(movie.decoder->getWidth() / 16);
    movie.decoder->decode(0, 0, 0);
    movie.decoder->close();
  }
  const auto us = static_cast<uint32_t>(esp_timer_get_time() - start);
  movie.decodeUs += us;
  movie.maxDecodeUs = std::max(movie.maxDecodeUs, us);
}

void decodeLoop(Movie &movie) {
  uint32_t index = 0;
  while (movie.file.position() + 8 <= movie.moviEnd && movie.audio->isRunning()) {
    char id[4];
    movie.file.read(reinterpret_cast<uint8_t *>(id), 4);
    const uint32_t size = readU32(movie.file);
    const bool video = id[2] == 'd' && (id[3] == 'c' || id[3] == 'b');
    if (!video || size > kMaxFrameBytes) {
      movie.file.seek(movie.file.position() + size + (size & 1));
      continue;
    }
    const int64_t due = static_cast<int64_t>(index++) * kFrameUs;
    if (audioClockUs() > due + kFrameUs) {
      ++movie.dropped;
      movie.file.seek(movie.file.position() + size + (size & 1));
      continue;
    }
    while (audioClockUs() < due && movie.audio->isRunning()) vTaskDelay(1);
    movie.maxLateUs = std::max(movie.maxLateUs, audioClockUs() - due);
    decodeFrame(movie, size);
    ++movie.shown;
  }
  movie.endDriftUs = audioClockUs() - static_cast<int64_t>(index) * kFrameUs;
  const int8_t done = -1;
  xQueueSend(movie.filledStripes, &done, portMAX_DELAY);
}

bool allocate(Movie &movie) {
  movie.freeStripes = xQueueCreate(kStripes, sizeof(int8_t));
  movie.filledStripes = xQueueCreate(kStripes + 1, sizeof(int8_t));
  movie.frame = static_cast<uint8_t *>(heap_caps_malloc(kMaxFrameBytes, MALLOC_CAP_SPIRAM));
  void *memory = heap_caps_malloc(sizeof(JPEGDEC), MALLOC_CAP_SPIRAM);
  if (memory) movie.decoder = new (memory) JPEGDEC();
  for (int8_t i = 0; i < kStripes; ++i) {
    const size_t bytes = kStripeWidth * kStripeRows * sizeof(uint16_t);
    void *pixels = heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!pixels) pixels = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    movie.stripes[i].pixels = static_cast<uint16_t *>(pixels);
    if (!pixels) return false;
    xQueueSend(movie.freeStripes, &i, 0);
  }
  return movie.freeStripes && movie.filledStripes && movie.frame && movie.decoder;
}

void release(Movie &movie) {
  for (Stripe &stripe : movie.stripes) heap_caps_free(stripe.pixels);
  if (movie.decoder) {
    movie.decoder->~JPEGDEC();
    heap_caps_free(movie.decoder);
  }
  heap_caps_free(movie.frame);
  if (movie.freeStripes) vQueueDelete(movie.freeStripes);
  if (movie.filledStripes) vQueueDelete(movie.filledStripes);
  if (movie.pushDone) vSemaphoreDelete(movie.pushDone);
  movie.file.close();
}

void clearPanel(ui::LvglGlue &glue) {
  static uint16_t black[drivers::kLcdHorRes * 8] = {};
  for (int y = 0; y < drivers::kLcdVerRes; y += 8) {
    glue.pushStripe(0, y, drivers::kLcdHorRes, 8, black, false);
  }
}

bool startSound(drivers::Esp32AudioI2SDriver &audio, const std::string &path) {
  drivers::resetOutputFrames();
  if (!audio.playFile(path)) {
    Serial.printf("[movie] playFile(%s) failed\n", path.c_str());
    return false;
  }
  const uint32_t start = millis();
  while (drivers::outputFrames() == 0) {
    if (millis() - start > 3000) {
      Serial.printf("[movie] no output after 3 s, running %d rate %lu\n", audio.isRunning(),
                    (unsigned long)drivers::decoderRate());
      return false;
    }
    delay(5);
  }
  return true;
}

// Pushes stripes as the decoder queues them, until it signals the end.
// Core 0: never prints (AGENTS.md), only notes what happened.
void pushTask(void *param) {
  Movie &movie = *static_cast<Movie *>(param);
  for (;;) {
    int8_t index = 0;
    if (xQueueReceive(movie.filledStripes, &index, pdMS_TO_TICKS(3000)) != pdTRUE) {
      movie.pushGaveUp = true;
      break;
    }
    if (index < 0) break;
    const Stripe &stripe = movie.stripes[index];
    const int64_t before = esp_timer_get_time();
    movie.glue->pushStripe(stripe.x, stripe.y, stripe.width, stripe.rows, stripe.pixels, false);
    const auto us = static_cast<uint32_t>(esp_timer_get_time() - before);
    movie.pushUs += us;
    movie.maxPushUs = std::max(movie.maxPushUs, us);
    xQueueSend(movie.freeStripes, &index, portMAX_DELAY);
  }
  xSemaphoreGive(movie.pushDone);
  vTaskDelete(nullptr);
}

void printStats(const Movie &movie, uint32_t wallMs) {
  const uint64_t pushUs = movie.pushUs;
  const uint32_t maxPushUs = movie.maxPushUs;
  if (movie.pushGaveUp) Serial.println("[movie] push gave up: no stripe for 3 s");
  const uint32_t frames = std::max<uint32_t>(movie.shown, 1);
  Serial.printf("[movie] %lu shown, %lu dropped in %lu ms (JPEGDEC in %s RAM)\n",
                (unsigned long)movie.shown, (unsigned long)movie.dropped, (unsigned long)wallMs,
                movie.decoderInternal ? "internal" : "PSRAM");
  Serial.printf("[movie] decode+handover avg %.1f ms max %.1f ms\n",
                movie.decodeUs / 1000.0f / frames, movie.maxDecodeUs / 1000.0f);
  Serial.printf("[movie] push per frame avg %.1f ms, worst stripe %.1f ms\n",
                pushUs / 1000.0f / frames, maxPushUs / 1000.0f);
  Serial.printf("[movie] worst start late %.1f ms, sound ahead of picture at end %.1f ms\n",
                movie.maxLateUs / 1000.0f, movie.endDriftUs / 1000.0f);
}

}  // namespace

void printTaskLoad(uint32_t ms) {
  static TaskSnapshot before, after;
  snapshot(before);
  delay(ms);
  snapshot(after);
  printLoad(before, after);
}

void runMovie(const char *base, drivers::Esp32AudioI2SDriver &audio, ui::LvglGlue &glue) {
  Movie movie;
  movie.audio = &audio;
  const std::string video = std::string(base) + ".avi";
  movie.file = SD_MMC.open(video.c_str());
  movie.moviEnd = movie.file ? seekToMovi(movie.file) : 0;
  if (movie.moviEnd == 0) {
    Serial.printf("[movie] cannot open %s\n", video.c_str());
    release(movie);
    return;
  }
  // Sound first: the player's I2S DMA buffers need 32 KB of internal RAM,
  // and the stripes below would otherwise take it (AGENTS.md).
  Serial.printf("[movie] internal free before sound %u\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  if (!startSound(audio, std::string(base) + ".m4a")) {
    Serial.println("[movie] sound did not start");
    audio.stop();
    release(movie);
    return;
  }
  if (!allocate(movie)) {
    Serial.println("[movie] no memory for the picture");
    audio.stop();
    release(movie);
    return;
  }
  glue.setPanelOwnedByGame(true);
  clearPanel(glue);
  Serial.printf("[movie] playing %s, internal free %u\n", base,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  movie.glue = &glue;
  movie.pushDone = xSemaphoreCreateBinary();
  const uint32_t startMs = millis();
  if (!movie.pushDone || xTaskCreatePinnedToCore(pushTask, "moviepush", 4096, &movie, kPushPriority,
                                                 nullptr, kPushCore) != pdPASS) {
    Serial.println("[movie] push task did not start");
    audio.stop();
    glue.setPanelOwnedByGame(false);
    release(movie);
    return;
  }
  static TaskSnapshot loadBefore, loadAfter;
  snapshot(loadBefore);
  decodeLoop(movie);
  snapshot(loadAfter);
  xSemaphoreTake(movie.pushDone, portMAX_DELAY);
  const uint32_t wallMs = millis() - startMs;
  audio.stop();
  glue.setPanelOwnedByGame(false);
  printStats(movie, wallMs);
  printLoad(loadBefore, loadAfter);
  release(movie);
}

}  // namespace drehklang::experiment
