#pragma once

// /SelfCare/meditations.txt: kanso's meditations.json as the import script
// writes it (scripts/selfcare/), one record per line, fields split by TAB:
//
//   voice  <id>  <name de>  <name en>
//   med    <id>  <group>  <minutes>  <quiet end 0|1>  <title de>  <title en>
//   line   <pause seconds>          (one per spoken line, after its med)
//
// Unknown record types are skipped, so the script may add some later.

#include <array>
#include <string>
#include <vector>

#include "Meditation.h"

namespace drehklang::selfcare {

struct Voice {
  std::string id;
  std::array<std::string, 2> name;  // de, en
};

struct Catalogue {
  std::vector<Voice> voices;
  std::vector<MeditationInfo> meditations;
};

bool parseCatalogue(const std::string &text, Catalogue &out);

// The clip of `line` (0-based), named as kanso names its MP3s:
// /SelfCare/<voice>/<de|en>/<id>-<nn>.wav, nn from 01.
std::string clipPath(const std::string &voice, int language, const std::string &id, size_t line);

}  // namespace drehklang::selfcare
