#pragma once

#include <map>
#include <string>
#include <vector>

#include "StateFiles.h"

namespace drehklang::podcast {

class FakeFiles : public Files {
 public:
  std::map<std::string, std::vector<uint8_t>> files;
  uint64_t free = 1ull << 40;

  bool read(const std::string &path, std::vector<uint8_t> &out) override {
    auto it = files.find(path);
    if (it == files.end()) return false;
    out = it->second;
    return true;
  }
  bool write(const std::string &path, const std::vector<uint8_t> &data) override {
    files[path] = data;
    return true;
  }
  bool remove(const std::string &path) override { return files.erase(path) > 0; }
  bool rename(const std::string &from, const std::string &to) override {
    if (!files.count(from) || files.count(to)) return false;
    files[to] = files[from];
    files.erase(from);
    return true;
  }
  bool exists(const std::string &path) override { return files.count(path) > 0; }
  std::vector<std::string> list(const std::string &dir) override {
    std::vector<std::string> names;
    for (const auto &entry : files) {
      const std::string prefix = dir + "/";
      if (entry.first.rfind(prefix, 0) == 0 && entry.first.find('/', prefix.size()) == std::string::npos) {
        names.push_back(entry.first.substr(prefix.size()));
      }
    }
    return names;
  }
  uint64_t freeBytes() override { return free; }
  uint64_t size(const std::string &path) override {
    auto it = files.find(path);
    return it == files.end() ? 0 : it->second.size();
  }
};

}  // namespace drehklang::podcast
