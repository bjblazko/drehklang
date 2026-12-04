#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>

#include "ScreenId.h"

namespace drehklang::navigation {

// Where a list was left: its selected row and how far it was scrolled.
struct ListPlace {
  int row = 0;
  int scrollY = 0;
};

// Brings a list back to where it was left -- after Back, and when the same
// list is drawn again (a row changed) -- but lets a screen opened anew
// start at the top. Kept per tab and stack depth; a screen pushed to a
// depth forgets what was remembered there and below it.
class ListPlaceMemory {
 public:
  struct Key {
    uintptr_t tab;  // Which navigation stack.
    std::size_t depth;
    ScreenKind kind;
  };

  // Every screen that renders comes through here, list or not, so a push
  // is told from a Back. True (and `out` set) when this list was left
  // here before.
  bool enter(const Key &key, ListPlace &out) {
    const bool pushed = haveLast_ && last_.tab == key.tab && key.depth > last_.depth;
    last_ = key;
    haveLast_ = true;
    if (pushed) {
      for (auto it = places_.begin(); it != places_.end();) {
        if (it->first.first == key.tab && it->first.second >= key.depth) {
          it = places_.erase(it);
        } else {
          ++it;
        }
      }
      return false;
    }
    auto it = places_.find({key.tab, key.depth});
    if (it == places_.end() || it->second.kind != key.kind) return false;
    out = it->second.place;
    return true;
  }

  // The list on screen is about to go: remember where it was.
  void leave(const Key &key, const ListPlace &place) { places_[{key.tab, key.depth}] = {key.kind, place}; }

 private:
  struct Entry {
    ScreenKind kind;
    ListPlace place;
  };
  std::map<std::pair<uintptr_t, std::size_t>, Entry> places_;
  Key last_{};
  bool haveLast_ = false;
};

}  // namespace drehklang::navigation
