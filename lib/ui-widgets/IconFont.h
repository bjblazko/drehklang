#pragma once

#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

// Custom 28px icon font holding just the glyphs this project needs
// (lock, lock_open, shuffle, repeat, repeat_one) -- see IconFont.c's header comment for the
// exact source/version/license, and ADR 0005 for why a custom font
// rather than LV_SYMBOL_* (LVGL's built-in symbol subset has no lock
// icon at all).
LV_FONT_DECLARE(drehklang_icon_font_28);

// UTF-8 encodings of the two glyphs, for lv_label_set_text() calls --
// matches how LV_SYMBOL_* constants are used elsewhere in this codebase.
#define DREHKLANG_ICON_LOCK_OPEN "\xEE\xA2\x98"  // U+E898
#define DREHKLANG_ICON_LOCK "\xEE\xA2\x99"       // U+E899
// Now Playing's shuffle/repeat toggles (ADR 0011), in the options panel
// since ADR 0014.
#define DREHKLANG_ICON_SHUFFLE "\xEE\x81\x83"     // U+E043
#define DREHKLANG_ICON_REPEAT "\xEE\x81\x80"      // U+E040
#define DREHKLANG_ICON_REPEAT_ONE "\xEE\x81\x81"  // U+E041
// The options panel's Visuals button (ADR 0034). U+E3F4 "image" is still
// in IconFont.c, unused since the cover slot became swiped pages (ADR 0028).
#define DREHKLANG_ICON_EQUALIZER "\xEE\x80\x9D"  // U+E01D

// 48px glyphs for the main menu tiles and the Brightness and Sleep
// screens (ADR 0010, ADR 0015) -- IconFont48.c, same source font.
LV_FONT_DECLARE(drehklang_icon_font_48);

#define DREHKLANG_ICON_MUSIC_NOTE "\xEE\x90\x85"  // U+E405
#define DREHKLANG_ICON_SETTINGS "\xEE\xA2\xB8"    // U+E8B8
// Also in the 28 px font, for the visualization's keep-awake toggle (ADR 0034).
#define DREHKLANG_ICON_LIGHT_MODE "\xEE\x94\x98"  // U+E518
#define DREHKLANG_ICON_BEDTIME "\xEE\xBD\x84"     // U+EF44
// Audiobooks ("menu_book") and Radio Plays ("theater_comedy") -- the two
// collections added in ADR 0018. A book and a pair of masks read as
// "read to me" and "a play" without a label, which is what a carousel
// tile seen out of the corner of the eye has to do.
#define DREHKLANG_ICON_MENU_BOOK "\xEE\xA8\x99"      // U+EA19
#define DREHKLANG_ICON_THEATER_COMEDY "\xEE\xA9\xA6"  // U+EA66
// Games ("sports_esports"), ADR 0022. A game controller is the one thing
// on this menu that is not played through the speaker, and it has to say
// so from the corner of the eye like the rest of the tiles do.
#define DREHKLANG_ICON_GAMES "\xEE\xA8\xA8"           // U+EA28
// The tone generator ("airwave"), ADR 0024: one wave line, which says
// "a tone" where the equalizer bars would say "spectrum".
#define DREHKLANG_ICON_TONES "\xEF\x85\x94"           // U+F154
// The Video tile ("movie"): a clapperboard, which no audio tile could be
// mistaken for.
#define DREHKLANG_ICON_MOVIE "\xEE\x90\x84"           // U+E404
// The Dictaphone tile ("mic"), ADR 0032.
#define DREHKLANG_ICON_MIC "\xEE\x80\xA9"             // U+E029
// The Podcasts tile (podcasts design), at 28 and 48 px like the other tiles.
#define DREHKLANG_ICON_PODCASTS "\xEF\x81\x88"        // U+F048
#define DREHKLANG_ICON_SELF_CARE "\xEE\xA9\xB8"       // U+EA78 self_improvement
// A recording's five-seconds-back button ("replay_5"), ADR 0032.
#define DREHKLANG_ICON_REPLAY_5 "\xEE\x81\x9B"  // U+E05B
// Settings > Screen rotation's screen ("screen_rotation"), like light_mode on
// Brightness's.
#define DREHKLANG_ICON_SCREEN_ROTATION "\xEE\x87\x81"  // U+E1C1

// 16px fast_rewind/fast_forward for Now Playing's time pill shuttle marks
// (ADR 0013) -- IconFont16.c, same source font. Only carries these two
// glyphs; its `.fallback` is drehklang_text_font_14 so the pill's digits
// and "x" render normally in the same label/font.
LV_FONT_DECLARE(drehklang_icon_font_16);

#define DREHKLANG_ICON_FAST_REWIND "\xEE\x80\xA0"  // U+E020
#define DREHKLANG_ICON_FAST_FORWARD "\xEE\x80\x9F"  // U+E01F
// "sensors", the lock screen's mark for connected headphones (ADR 0027):
// sound goes out over the air. Generic, unlike the Bluetooth logo (a
// trademark), and not a headphone, since wired ones use the jack.
#define DREHKLANG_ICON_SENSORS "\xEE\x94\x9E"  // U+E51E

#ifdef __cplusplus
}
#endif
