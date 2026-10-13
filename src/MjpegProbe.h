#pragma once

#include "LvglGlue.h"

// EXPERIMENT (branch experiment/mjpeg-probe, not for main): can this board
// show a 320x180 Motion-JPEG AVI at 25 fps? "MJPEG <path>" over serial
// takes over the panel like Circuit does, decodes every video frame at full
// size, pushes it centred and prints read/decode/push times. No sound, no
// pacing: it runs as fast as it can, so the times are the headroom.
namespace drehklang::experiment {

void runMjpegProbe(const char *path, ui::LvglGlue &glue);

}  // namespace drehklang::experiment
