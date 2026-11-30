#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "PodcastState.h"

namespace drehklang::podcast {

// A file being written piece by piece: an episode's ".part".
class PartWriter {
 public:
  virtual ~PartWriter() = default;
  virtual bool write(const uint8_t *data, size_t len) = 0;
  // Everything written so far is on the card afterwards.
  virtual void close() = 0;
};

// The card, as the podcast feature needs it. SdPodcastFiles
// (lib/drivers-sd/) is the device's; tests use an in-memory one.
class Files {
 public:
  virtual ~Files() = default;
  virtual bool read(const std::string &path, std::vector<uint8_t> &out) = 0;
  // Creates missing parent folders: FATFS refuses a file in a folder that
  // does not exist (AGENTS.md).
  virtual bool write(const std::string &path, const std::vector<uint8_t> &data) = 0;
  virtual bool remove(const std::string &path) = 0;
  // Fails when `to` exists: FAT cannot rename over a file.
  virtual bool rename(const std::string &from, const std::string &to) = 0;
  virtual bool exists(const std::string &path) = 0;
  // Names (not paths) of the files directly in `dir`.
  virtual std::vector<std::string> list(const std::string &dir) = 0;
  virtual uint64_t freeBytes() = 0;
  virtual uint64_t size(const std::string &path) = 0;
  // Writes to `path`, after what it holds (`append`) or from empty. This
  // default collects the bytes and writes them on close() -- fine for
  // tests; the SD card's keeps a file open.
  virtual std::unique_ptr<PartWriter> openPart(const std::string &path, bool append);
};

namespace detail {
class BufferedPartWriter : public PartWriter {
 public:
  BufferedPartWriter(Files &files, std::string path, bool append) : files_(files), path_(std::move(path)) {
    if (append) files_.read(path_, bytes_);
  }
  bool write(const uint8_t *data, size_t len) override {
    bytes_.insert(bytes_.end(), data, data + len);
    return true;
  }
  void close() override { files_.write(path_, bytes_); }

 private:
  Files &files_;
  std::string path_;
  std::vector<uint8_t> bytes_;
};
}  // namespace detail

inline std::unique_ptr<PartWriter> Files::openPart(const std::string &path, bool append) {
  return std::make_unique<detail::BufferedPartWriter>(*this, path, append);
}

inline constexpr const char *kStateDir = "/drehklang/podcasts";

// State files that survive a power cut at any moment: the new record goes
// to "<path>.tmp", the old file is removed, then the .tmp is renamed. A
// cut leaves the old file, both, or only the .tmp -- load() takes the
// .tmp when the file itself is gone, so a record is never half-written.
class AtomicStateStore {
 public:
  explicit AtomicStateStore(Files &files) : files_(files) {}

  bool load(const std::string &path, PodcastState &out) {
    std::vector<uint8_t> bytes;
    if (files_.read(path, bytes) && decodeState(bytes, out)) return true;
    return files_.read(path + ".tmp", bytes) && decodeState(bytes, out);
  }

  bool save(const std::string &path, const PodcastState &state) {
    const std::string tmp = path + ".tmp";
    if (!files_.write(tmp, encodeState(state))) return false;
    if (files_.exists(path)) files_.remove(path);
    return files_.rename(tmp, path);
  }

  // Every state in kStateDir, each read once (a ".tmp" only where its
  // ".pod" is missing).
  std::vector<PodcastState> loadAll() {
    std::vector<PodcastState> all;
    const std::string dir = kStateDir;
    const auto names = files_.list(dir);
    for (const auto &name : names) {
      std::string base;
      if (endsWith(name, ".pod")) {
        base = name;
      } else if (endsWith(name, ".pod.tmp")) {
        base = name.substr(0, name.size() - 4);
        if (contains(names, base)) continue;
      } else {
        continue;
      }
      PodcastState state;
      if (load(dir + "/" + base, state)) all.push_back(std::move(state));
    }
    return all;
  }

 private:
  static bool endsWith(const std::string &s, const char *tail) {
    const std::string t(tail);
    return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
  }
  static bool contains(const std::vector<std::string> &names, const std::string &name) {
    for (const auto &n : names) {
      if (n == name) return true;
    }
    return false;
  }

  Files &files_;
};

}  // namespace drehklang::podcast
