#pragma once

#include "Esp32AudioI2SDriver.h"
#include "LvglGlue.h"

// EXPERIMENT (branch experiment/mjpeg-probe, not for main): a film as two
// files, <base>.avi (Motion-JPEG only) and <base>.m4a (the sound). The
// sound plays through the normal driver; the picture follows the frames
// the DAC has been handed, dropping a frame that is already late. A task
// on core 0 decodes into stripes, the calling loop (core 1) pushes them --
// Circuit's split (ADR 0030). "MOVIE <base>" over serial; blocks until the
// film ends and prints what it measured.
namespace drehklang::experiment {

// Per-task CPU share over `ms`, printed ("TASKS" over serial).
void printTaskLoad(uint32_t ms);

void runMovie(const char *base, drivers::Esp32AudioI2SDriver &audio, ui::LvglGlue &glue);

}  // namespace drehklang::experiment
