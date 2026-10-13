#include "MjpegProbe.h"

#include <Arduino.h>
#include <JPEGDEC.h>
#include <SD_MMC.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>

#include <algorithm>
#include <cstring>

#include "St77916Driver.h"

namespace drehklang::experiment {
namespace {

constexpr uint32_t kFrameBudgetUs = 40000;  // 25 fps.
constexpr size_t kMaxFrameBytes = 64 * 1024;

struct Stats {
  uint32_t frames = 0;
  uint32_t late = 0;
  uint64_t readUs = 0, decodeUs = 0, pushUs = 0;
  uint32_t maxReadUs = 0, maxDecodeUs = 0, maxPushUs = 0, maxTotalUs = 0;
};

struct DrawContext {
  ui::LvglGlue *glue;
  int x0, y0;
  uint64_t pushUs;
};

uint32_t readU32(fs::File &file) {
  uint8_t b[4] = {};
  file.read(b, 4);
  return b[0] | (b[1] << 8) | (b[2] << 16) | (static_cast<uint32_t>(b[3]) << 24);
}

// Moves the file to the first chunk inside the 'movi' list; returns its end.
uint32_t seekToMovi(fs::File &file) {
  char id[4];
  if (file.read(reinterpret_cast<uint8_t *>(id), 4) != 4 || memcmp(id, "RIFF", 4) != 0) return 0;
  readU32(file);
  file.read(reinterpret_cast<uint8_t *>(id), 4);  // "AVI "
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

// Each 16-row strip goes to the panel as JPEGDEC hands it over.
int drawStrip(JPEGDRAW *block) {
  auto *ctx = static_cast<DrawContext *>(block->pUser);
  const int64_t before = esp_timer_get_time();
  ctx->glue->pushStripe(ctx->x0 + block->x, ctx->y0 + block->y, block->iWidth, block->iHeight,
                        block->pPixels, false);
  ctx->pushUs += esp_timer_get_time() - before;
  return 1;
}

void clearPanel(ui::LvglGlue &glue) {
  static uint16_t black[drivers::kLcdHorRes * 8] = {};
  for (int y = 0; y < drivers::kLcdVerRes; y += 8) {
    glue.pushStripe(0, y, drivers::kLcdHorRes, 8, black, false);
  }
}

void note(uint32_t &max, uint64_t &sum, uint32_t us) {
  sum += us;
  max = std::max(max, us);
}

void printStats(const Stats &s, uint32_t wallMs) {
  if (s.frames == 0) {
    Serial.println("[mjpeg] no frames");
    return;
  }
  Serial.printf("[mjpeg] %lu frames in %lu ms = %.1f fps\n", (unsigned long)s.frames,
                (unsigned long)wallMs, s.frames * 1000.0f / wallMs);
  Serial.printf("[mjpeg] read   avg %.1f ms max %.1f ms\n", s.readUs / 1000.0f / s.frames,
                s.maxReadUs / 1000.0f);
  Serial.printf("[mjpeg] decode avg %.1f ms max %.1f ms (without push)\n",
                s.decodeUs / 1000.0f / s.frames, s.maxDecodeUs / 1000.0f);
  Serial.printf("[mjpeg] push   avg %.1f ms max %.1f ms\n", s.pushUs / 1000.0f / s.frames,
                s.maxPushUs / 1000.0f);
  Serial.printf("[mjpeg] frame  max %.1f ms, %lu of %lu over 40 ms\n", s.maxTotalUs / 1000.0f,
                (unsigned long)s.late, (unsigned long)s.frames);
}

}  // namespace

void runMjpegProbe(const char *path, ui::LvglGlue &glue) {
  fs::File file = SD_MMC.open(path);
  if (!file) {
    Serial.printf("[mjpeg] cannot open %s\n", path);
    return;
  }
  const uint32_t moviEnd = seekToMovi(file);
  auto *frame = static_cast<uint8_t *>(heap_caps_malloc(kMaxFrameBytes, MALLOC_CAP_SPIRAM));
  auto *decoder = new JPEGDEC();
  if (moviEnd == 0 || !frame) {
    Serial.println("[mjpeg] not an AVI with a movi list, or no memory");
    delete decoder;
    heap_caps_free(frame);
    return;
  }
  Serial.printf("[mjpeg] playing %s, internal free %u\n", path,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  glue.setPanelOwnedByGame(true);
  clearPanel(glue);

  Stats stats;
  DrawContext ctx{&glue, 0, 0, 0};
  const uint32_t startMs = millis();
  while (file.position() + 8 <= moviEnd) {
    char id[4];
    const int64_t t0 = esp_timer_get_time();
    file.read(reinterpret_cast<uint8_t *>(id), 4);
    const uint32_t size = readU32(file);
    const bool video = id[2] == 'd' && (id[3] == 'c' || id[3] == 'b');
    if (!video || size > kMaxFrameBytes) {
      file.seek(file.position() + size + (size & 1));
      continue;
    }
    file.read(frame, size);
    if (size & 1) file.seek(file.position() + 1);
    const int64_t t1 = esp_timer_get_time();

    ctx.pushUs = 0;
    if (decoder->openRAM(frame, static_cast<int>(size), drawStrip)) {
      ctx.x0 = (drivers::kLcdHorRes - decoder->getWidth()) / 2;
      ctx.y0 = (drivers::kLcdVerRes - decoder->getHeight()) / 2;
      decoder->setUserPointer(&ctx);
      decoder->setMaxOutputSize(decoder->getWidth() / 16);  // Full-width strips.
      decoder->decode(0, 0, 0);
      decoder->close();
    }
    const int64_t t2 = esp_timer_get_time();

    const auto readUs = static_cast<uint32_t>(t1 - t0);
    const auto pushUs = static_cast<uint32_t>(ctx.pushUs);
    const auto decodeUs = static_cast<uint32_t>(t2 - t1) - pushUs;
    note(stats.maxReadUs, stats.readUs, readUs);
    note(stats.maxDecodeUs, stats.decodeUs, decodeUs);
    note(stats.maxPushUs, stats.pushUs, pushUs);
    const auto totalUs = static_cast<uint32_t>(t2 - t0);
    stats.maxTotalUs = std::max(stats.maxTotalUs, totalUs);
    if (totalUs > kFrameBudgetUs) ++stats.late;
    ++stats.frames;
  }
  const uint32_t wallMs = millis() - startMs;
  file.close();
  delete decoder;
  heap_caps_free(frame);
  glue.setPanelOwnedByGame(false);
  printStats(stats, wallMs);
}

}  // namespace drehklang::experiment
