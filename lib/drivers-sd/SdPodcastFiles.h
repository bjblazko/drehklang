#pragma once

#include <SD_MMC.h>

#include <memory>
#include <string>
#include <vector>

#include "StateFiles.h"

namespace drehklang::drivers {

// An episode's ".part", kept open while it downloads. Flushed every MB,
// so a power cut keeps nearly all of it and the download resumes there
// (FAT records a file's size only on flush/close).
class SdPartWriter : public podcast::PartWriter {
 public:
  explicit SdPartWriter(fs::File file) : file_(file) {}
  ~SdPartWriter() override { close(); }
  bool write(const uint8_t *data, size_t len) override {
    if (file_.write(data, len) != len) return false;
    sinceFlush_ += len;
    if (sinceFlush_ >= kFlushEvery) {
      file_.flush();
      sinceFlush_ = 0;
    }
    return true;
  }
  void close() override {
    if (file_) file_.close();
  }

 private:
  static constexpr size_t kFlushEvery = 1024 * 1024;
  fs::File file_;
  size_t sinceFlush_ = 0;
};

// podcast::Files on the SD card. Never prints: it runs in the podcast
// session's task, and on the main loop during playback.
class SdPodcastFiles : public podcast::Files {
 public:
  bool read(const std::string &path, std::vector<uint8_t> &out) override {
    fs::File file = SD_MMC.open(path.c_str(), FILE_READ);
    if (!file || file.isDirectory()) return false;
    out.resize(file.size());
    const size_t got = out.empty() ? 0 : file.read(out.data(), out.size());
    file.close();
    return got == out.size();
  }

  bool write(const std::string &path, const std::vector<uint8_t> &data) override {
    makeParents(path);
    fs::File file = SD_MMC.open(path.c_str(), FILE_WRITE);
    if (!file) return false;
    const size_t put = data.empty() ? 0 : file.write(data.data(), data.size());
    file.close();
    return put == data.size();
  }

  bool remove(const std::string &path) override { return SD_MMC.remove(path.c_str()); }

  bool rename(const std::string &from, const std::string &to) override {
    if (SD_MMC.exists(to.c_str())) return false;
    makeParents(to);
    return SD_MMC.rename(from.c_str(), to.c_str());
  }

  bool exists(const std::string &path) override { return SD_MMC.exists(path.c_str()); }

  std::vector<std::string> list(const std::string &dir) override {
    std::vector<std::string> names;
    fs::File root = SD_MMC.open(dir.c_str());
    if (!root || !root.isDirectory()) return names;
    for (fs::File entry = root.openNextFile(); entry; entry = root.openNextFile()) {
      if (!entry.isDirectory()) {
        std::string name = entry.name();
        size_t slash = name.rfind('/');
        names.push_back(slash == std::string::npos ? name : name.substr(slash + 1));
      }
      entry.close();
    }
    root.close();
    return names;
  }

  uint64_t freeBytes() override { return SD_MMC.totalBytes() - SD_MMC.usedBytes(); }

  uint64_t size(const std::string &path) override {
    fs::File file = SD_MMC.open(path.c_str(), FILE_READ);
    if (!file) return 0;
    const uint64_t bytes = file.size();
    file.close();
    return bytes;
  }

  std::unique_ptr<podcast::PartWriter> openPart(const std::string &path, bool append) override {
    makeParents(path);
    fs::File file = SD_MMC.open(path.c_str(), append ? FILE_APPEND : FILE_WRITE);
    if (!file) return nullptr;
    return std::make_unique<SdPartWriter>(file);
  }

  // Creates every missing folder above `path`.
  static void makeParents(const std::string &path) {
    for (size_t slash = path.find('/', 1); slash != std::string::npos;
         slash = path.find('/', slash + 1)) {
      const std::string dir = path.substr(0, slash);
      if (!SD_MMC.exists(dir.c_str())) SD_MMC.mkdir(dir.c_str());
    }
  }
};

}  // namespace drehklang::drivers
