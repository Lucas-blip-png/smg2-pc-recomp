// Text the host shows the player (runtime/ui_text.c): one catalog, keyed by stable ids. The software keyboard reads it
// in the game's language (ui_text); the menu and the performance overlay read it in the menu language (menu_text).
#pragma once

typedef enum {
    // Software keyboard
    UI_SWKBD_TITLE,          // caption of the text-entry window
    UI_SWKBD_PROMPT,         // prompt when the game gives no header, guide or sub text (TotK names a horse)
    UI_SWKBD_DEFAULT_NAME,   // text the entry starts with when the game gives none, so a controller can confirm it
    UI_SWKBD_OK,
    UI_SWKBD_CANCEL,
    UI_SWKBD_PAD_HINT,       // how a controller answers

    // Menu: window, tabs, bottom row. UI_MENU_FIRST..UI_MENU_LAST_ID carry English, Russian and Chinese texts.
    UI_MENU_FIRST,
    UI_MENU_TITLE = UI_MENU_FIRST,
    UI_MENU_TAB_DISPLAY, UI_MENU_TAB_GAME, UI_MENU_TAB_SOUND, UI_MENU_TAB_CONTROLS, UI_MENU_TAB_MENU,
    UI_MENU_TAB_ADVANCED, UI_MENU_TAB_AMIIBO, UI_MENU_TAB_MODS,
    UI_MENU_CONTINUE, UI_MENU_QUIT,
    UI_MENU_ON, UI_MENU_OFF, UI_MENU_AUTO, UI_MENU_IS_DEFAULT,
    UI_MENU_AFTER_RESTART,    // note on a setting that is read at start
    UI_MENU_SET_BY_ENV,       // note on a setting an environment variable fixes
    UI_MENU_SAVE_FAILED,
    UI_MENU_VERSION,          // "Galaxy Recomp %s, game %s": the port version and the game update, beside the title
    UI_MENU_SUPPORT,          // "Support the project: ko-fi.com/...": a plain line at the left of the bottom row

    // Screen
    UI_MENU_FULLSCREEN, UI_MENU_FULLSCREEN_DESC,
    UI_MENU_WINDOW_MODE, UI_MENU_WINDOW_MODE_DESC,
    UI_MENU_WINDOW_MODE_WINDOWED, UI_MENU_WINDOW_MODE_BORDERLESS, UI_MENU_WINDOW_MODE_FULLSCREEN,
    UI_MENU_WINDOW_SIZE, UI_MENU_WINDOW_SIZE_DESC,
    UI_MENU_WINDOWED_ONLY,
    UI_MENU_PRESENT_MAILBOX, UI_MENU_PRESENT_VSYNC, UI_MENU_PRESENT_IMMEDIATE,
    UI_MENU_GPU, UI_MENU_GPU_DESC, UI_MENU_GPU_AUTO,
    UI_MENU_PERF_OVERLAY, UI_MENU_PERF_OVERLAY_DESC, UI_MENU_PERF_OFF, UI_MENU_PERF_FPS, UI_MENU_PERF_FULL,
    UI_MENU_PERF_BREAKDOWN,
    UI_MENU_PERF_COUNTER, UI_PERF_LINE_FPS, UI_PERF_FPS_LABEL,
    UI_MENU_RESOLUTION_GROUP, UI_MENU_DISPLAY_OUTPUT,
    UI_MENU_ASPECT, UI_MENU_ASPECT_DESC, UI_MENU_ASPECT_FIT, UI_MENU_ASPECT_STRETCH,

    // Game
    UI_MENU_FPS_LIMIT, UI_MENU_FPS_LIMIT_DESC,
    UI_MENU_FPS_30, UI_MENU_FPS_40, UI_MENU_FPS_45, UI_MENU_FPS_60, UI_MENU_FPS_90,
    UI_MENU_FPS_120, UI_MENU_FPS_144, UI_MENU_GALAXY_FPS_LIMIT_DESC,
    UI_MENU_FPS_DISPLAY, UI_MENU_FPS_DISPLAY_HZ, UI_MENU_FPS_MATCH, UI_MENU_FPS_MATCH_HZ, UI_MENU_FPS_UNLIMITED, UI_MENU_FPS_NEEDS_REALTIME,
    UI_MENU_REALTIME, UI_MENU_REALTIME_DESC,
    UI_MENU_CLOTH_REALTIME, UI_MENU_CLOTH_REALTIME_DESC,
    UI_MENU_HIGHFPS_FIX, UI_MENU_HIGHFPS_FIX_DESC,
    UI_MENU_GAME_LANG, UI_MENU_GAME_LANG_DESC, UI_MENU_GAME_LANG_AUTO,
    UI_MENU_OPERATION_MODE, UI_MENU_OPERATION_MODE_DESC, UI_MENU_MODE_DOCKED, UI_MENU_MODE_HANDHELD,
    UI_MENU_ASSUME_FOCUS, UI_MENU_ASSUME_FOCUS_DESC,
    UI_MENU_AMIIBO_FOLDER, UI_MENU_AMIIBO_FOLDER_DESC, UI_MENU_AMIIBO_TOP,
    UI_MENU_AMIIBO, UI_MENU_AMIIBO_DESC, UI_MENU_AMIIBO_NONE, UI_MENU_AMIIBO_EMPTY,
    UI_MENU_AMIIBO_OPEN, UI_MENU_AMIIBO_OPEN_DESC, UI_MENU_AMIIBO_OPEN_DO,

    // Sound
    UI_MENU_VOLUME, UI_MENU_VOLUME_DESC, UI_MENU_MUSIC_VOLUME, UI_MENU_MUSIC_VOLUME_DESC,
    UI_MENU_AUDIO_CHANNELS, UI_MENU_AUDIO_CHANNELS_DESC, UI_MENU_CHANNELS_AUTO, UI_MENU_CHANNELS_STEREO, UI_MENU_CHANNELS_51,

    // Controls
    UI_MENU_CONTROLLER, UI_MENU_MOUSE_KEYBOARD,
    UI_MENU_MOTION, UI_MENU_MOTION_DESC,
    UI_MENU_GYRO_CALIBRATION, UI_MENU_GYRO_CALIBRATION_DESC,
    UI_MENU_GYRO_CALIBRATE, UI_MENU_GYRO_CALIBRATE_DESC, UI_MENU_GYRO_CALIBRATE_WAIT,
    UI_MENU_GYRO_CALIBRATED, UI_MENU_GYRO_CALIBRATE_FAILED, UI_MENU_GYRO_CALIBRATE_MOVED,
    UI_MENU_GYRO_AUTO_BIAS, UI_MENU_GYRO_AUTO_BIAS_DESC,
    UI_MENU_RUMBLE_STRENGTH, UI_MENU_RUMBLE_STRENGTH_DESC,
    UI_MENU_RUMBLE_CURVE, UI_MENU_RUMBLE_CURVE_DESC,
    UI_MENU_RUMBLE_TRIGGERS, UI_MENU_RUMBLE_TRIGGERS_DESC,
    UI_MENU_RENHDRUM, UI_MENU_RENHDRUM_DESC,
    UI_MENU_RENHDRUM_SPEAKER, UI_MENU_RENHDRUM_SPEAKER_DESC,
    UI_MENU_SWITCH2, UI_MENU_SWITCH2_DESC,
    UI_MENU_PAD_LIBUSB, UI_MENU_PAD_LIBUSB_DESC,
    UI_MENU_PAD_LAYOUT, UI_MENU_PAD_LAYOUT_DESC, UI_MENU_PAD_LAYOUT_AUTO, UI_MENU_PAD_LAYOUT_NINTENDO,
    UI_MENU_PAD_LAYOUT_XBOX, UI_MENU_PAD_LAYOUT_IN_USE,
    UI_MENU_GALAXY_PAD_LAYOUT_DESC,
    UI_MENU_STICK_DEADZONE, UI_MENU_STICK_DEADZONE_DESC,
    UI_MENU_TRIGGER_THRESHOLD, UI_MENU_TRIGGER_THRESHOLD_DESC,
    UI_MENU_MOUSE_CAMERA, UI_MENU_MOUSE_CAMERA_DESC,
    UI_MENU_MOUSE_SENS, UI_MENU_MOUSE_SENS_DESC,

    // Controls tab: the remapping rows (ui/binds_page.cpp)
    UI_BINDS_HELP_KEYS, UI_BINDS_HELP_PAD, UI_BINDS_COL_KEY1, UI_BINDS_COL_KEY2,
    UI_BINDS_GROUP_BUTTONS, UI_BINDS_GROUP_MOVE, UI_BINDS_GROUP_CAMERA,
    UI_BINDS_PRESS_KEY,       // "Press a key or mouse button for %s"
    UI_BINDS_PRESS_PAD,       // "Press a controller button for %s"
    UI_BINDS_CANCEL_HINT,     // "Esc cancels, or wait %d s"
    UI_BINDS_TAKEN,           // "%s was taken from %s": the key, the action that lost it
    UI_BINDS_SWAPPED,         // "%s swapped with %s": the two actions
    UI_BINDS_RESET, UI_BINDS_RESET_DESC,
    UI_BINDS_SET, UI_BINDS_SET_DESC,   // the row that switches the page between the play and the map screen bindings
    UI_BINDS_SET_PLAY, UI_BINDS_SET_MAP,
    UI_BINDS_HELP_MAP,        // the help under the map set's heading
    UI_BINDS_SAME,            // "Same as play": a map row with no line of its own
    // the actions, in action order (input_map.h B_A .. B_SR_DOWN)
    UI_BIND_A, UI_BIND_B, UI_BIND_X, UI_BIND_Y, UI_BIND_LCLICK, UI_BIND_RCLICK, UI_BIND_L, UI_BIND_R, UI_BIND_ZL,
    UI_BIND_ZR, UI_BIND_PLUS, UI_BIND_MINUS, UI_BIND_LEFT, UI_BIND_UP, UI_BIND_RIGHT, UI_BIND_DOWN,
    UI_BIND_LSTICK_LEFT, UI_BIND_LSTICK_UP, UI_BIND_LSTICK_RIGHT, UI_BIND_LSTICK_DOWN,
    UI_BIND_RSTICK_LEFT, UI_BIND_RSTICK_UP, UI_BIND_RSTICK_RIGHT, UI_BIND_RSTICK_DOWN,
    // what an action does in the world, in action order up to Minus
    UI_BIND_DESC_A, UI_BIND_DESC_B, UI_BIND_DESC_X, UI_BIND_DESC_Y, UI_BIND_DESC_LCLICK, UI_BIND_DESC_RCLICK,
    UI_BIND_DESC_L, UI_BIND_DESC_R, UI_BIND_DESC_ZL, UI_BIND_DESC_ZR, UI_BIND_DESC_PLUS, UI_BIND_DESC_MINUS,
    UI_BIND_DESC_DPAD, UI_BIND_DESC_MOVE, UI_BIND_DESC_CAMERA,
    // Button descriptions of F1 > Controls, in input_map.h order through B_DOWN.
    UI_GALAXY_BIND_A, UI_GALAXY_BIND_B, UI_GALAXY_BIND_X, UI_GALAXY_BIND_Y, UI_GALAXY_BIND_LCLICK, UI_GALAXY_BIND_RCLICK,
    UI_GALAXY_BIND_L, UI_GALAXY_BIND_R, UI_GALAXY_BIND_ZL, UI_GALAXY_BIND_ZR, UI_GALAXY_BIND_PLUS, UI_GALAXY_BIND_MINUS,
    UI_GALAXY_BIND_LEFT, UI_GALAXY_BIND_UP, UI_GALAXY_BIND_RIGHT, UI_GALAXY_BIND_DOWN,
    UI_GALAXY_BIND_MOVE, UI_GALAXY_BIND_CAMERA,
    // key names, in key id order KEY_SPACE .. KEY_PAGEDOWN (letters, digits, F keys and punctuation show as themselves)
    UI_KEY_SPACE, UI_KEY_TAB, UI_KEY_LSHIFT, UI_KEY_LCTRL, UI_KEY_UP, UI_KEY_DOWN, UI_KEY_LEFT, UI_KEY_RIGHT,
    UI_KEY_MOUSE_L, UI_KEY_MOUSE_R, UI_KEY_MOUSE_M, UI_KEY_MOUSE_X1, UI_KEY_MOUSE_X2,
    UI_KEY_ENTER, UI_KEY_BACKSPACE, UI_KEY_RSHIFT, UI_KEY_RCTRL, UI_KEY_LALT, UI_KEY_CAPSLOCK, UI_KEY_INSERT,
    UI_KEY_DELETE, UI_KEY_HOME, UI_KEY_END, UI_KEY_PAGEUP, UI_KEY_PAGEDOWN,
    UI_KEY_NUM_FMT,           // "Num %s": a numpad key
    UI_KEY_WHEEL_UP, UI_KEY_WHEEL_DOWN,   // KEY_WHEEL_UP, KEY_WHEEL_DOWN (after the punctuation keys)
    // gamepad buttons, in pad id order PAD_SOUTH .. PAD_TOUCHPAD, then the PlayStation face labels
    UI_PAD_SOUTH, UI_PAD_EAST, UI_PAD_WEST, UI_PAD_NORTH, UI_PAD_LSTICK, UI_PAD_RSTICK, UI_PAD_L, UI_PAD_R,
    UI_PAD_START, UI_PAD_BACK, UI_PAD_DPAD_LEFT, UI_PAD_DPAD_UP, UI_PAD_DPAD_RIGHT, UI_PAD_DPAD_DOWN, UI_PAD_ZL,
    UI_PAD_ZR, UI_PAD_LPADDLE1, UI_PAD_RPADDLE1, UI_PAD_LPADDLE2, UI_PAD_RPADDLE2, UI_PAD_TOUCHPAD,
    UI_PAD_CROSS, UI_PAD_CIRCLE, UI_PAD_SQUARE, UI_PAD_TRIANGLE,

    // Menu tab
    UI_MENU_MENU_LANG, UI_MENU_MENU_LANG_DESC, UI_MENU_MENU_LANG_AUTO,
    UI_MENU_THEME, UI_MENU_THEME_DESC, UI_MENU_THEME_GALAXY, UI_MENU_THEME_CLASSIC,
    UI_MENU_HINT, UI_MENU_HINT_DESC, UI_MENU_HINT_TEXT, UI_MENU_STALE_BUILD,

    // Language names, each in its own language and the same in every row (game language and menu language lists)
    UI_MENU_LANGNAME_EN, UI_MENU_LANGNAME_JA, UI_MENU_LANGNAME_FR, UI_MENU_LANGNAME_DE, UI_MENU_LANGNAME_IT,
    UI_MENU_LANGNAME_ES, UI_MENU_LANGNAME_NL, UI_MENU_LANGNAME_RU, UI_MENU_LANGNAME_ZH_HANS,
    UI_MENU_LANGNAME_ZH_HANT, UI_MENU_LANGNAME_KO, UI_MENU_LANGNAME_PT_BR, UI_MENU_LANGNAME_PL, UI_MENU_LANGNAME_EN_GB, UI_MENU_LANGNAME_FR_CA, UI_MENU_LANGNAME_ES_419, UI_MENU_LANGNAME_TH,

    // Advanced
    UI_MENU_ADV_WARNING,
    UI_MENU_GROUP_SCHED, UI_MENU_GROUP_VULKAN,
    UI_MENU_GROUP_DIAG,
    UI_MENU_ASYNC_PREEMPT, UI_MENU_ASYNC_PREEMPT_DESC, UI_MENU_PREEMPT_OFF, UI_MENU_PREEMPT_ON,
    UI_MENU_PREEMPT_INHERIT,
    UI_MENU_TIMER_1MS, UI_MENU_TIMER_1MS_DESC,
    UI_MENU_VK_VALIDATION, UI_MENU_VK_VALIDATION_DESC, UI_MENU_VK_VALIDATION_MISSING,
    UI_MENU_TRACE, UI_MENU_TRACE_DESC,
    UI_MENU_INPUT_RECORD, UI_MENU_INPUT_RECORD_DESC,
    UI_MENU_OPEN_LOG, UI_MENU_OPEN_LOG_DESC,
    UI_MENU_COPY_INFO, UI_MENU_COPY_INFO_DESC, UI_MENU_COPY_INFO_DONE,
    UI_MENU_SAVE_REPORT, UI_MENU_SAVE_REPORT_DESC, UI_MENU_SAVE_REPORT_DONE,
    UI_MENU_ACTION_FAILED,    // beside a button whose action did not work (no clipboard, no folder)
    UI_MENU_RESET, UI_MENU_RESET_DESC, UI_MENU_RESET_CONFIRM, UI_MENU_RESET_YES, UI_MENU_RESET_NO,
    UI_MENU_MODS_NOTE, UI_MENU_MODS_EMPTY, UI_MENU_MODS_OFF, UI_MENU_MODS_OPEN, UI_MENU_MODS_OPEN_DESC,
    UI_MENU_MODS_LOOSE,       // the loose mod's name
    UI_MENU_MODS_BY,          // "by %s"
    UI_MENU_MODS_FILES,       // "%u files"
    UI_MENU_MODS_OVERRIDDEN,  // "%u overridden by higher mods"
    UI_MENU_MODS_PATCHES,     // "code patches need setup"
    UI_MENU_MODS_DETAIL,      // "%u replace, %u add. Folder: %s (%s layout)."
    // Debug tab (debug_menu)
    UI_MENU_TAB_DEBUG, UI_MENU_DBG_NOTE, UI_MENU_DBG_GROUP_LIVE, UI_MENU_DBG_GROUP_SWITCHES,
    UI_MENU_DBG_GROUP_ACTIONS, UI_MENU_DBG_FPS, UI_MENU_DBG_FRAME, UI_MENU_DBG_REPLAY,
    UI_MENU_DBG_DRAWS, UI_MENU_DBG_PIPES_BUILT, UI_MENU_DBG_PIPES_DESC,
    UI_MENU_DBG_COUNTER_DESC, UI_MENU_DBG_STALLS, UI_MENU_DBG_STALLS_DESC, UI_MENU_DBG_PROFILE,
    UI_MENU_DBG_MODS, UI_MENU_DBG_BUILD,
    UI_MENU_DBG_STALL_DUMP, UI_MENU_DBG_STALL_DUMP_DESC,

    // Performance overlay
    UI_MENU_OV_FPS, UI_MENU_OV_FRAME_MS, UI_MENU_OV_GAME_PCT, UI_MENU_OV_MAX_MS,
    UI_MENU_OV_GPU, UI_MENU_OV_CPU, UI_MENU_OV_RAM, UI_MENU_OV_VRAM,
    UI_MENU_OV_NONE,
    UI_MENU_OV_REPLAY, UI_MENU_OV_GPU_TIME, UI_MENU_OV_PIPE_WAIT, UI_MENU_OV_SHADER_WAIT, UI_MENU_OV_TEX_UPLOADS,
    UI_MENU_OV_PART_GAME, UI_MENU_OV_PART_TEX, UI_MENU_OV_PART_FENCE, UI_MENU_OV_PART_PRESENT, UI_MENU_OV_PART_PACE,
    // number formats of the overlay's cells (printf, one number each)
    UI_MENU_OV_FMT_PCT, UI_MENU_OV_FMT_TEMP, UI_MENU_OV_FMT_POWER, UI_MENU_OV_FMT_MHZ, UI_MENU_OV_FMT_GB,
    UI_MENU_OV_FMT_GB_OF, UI_MENU_OV_GAME_GB, UI_MENU_OV_FMT_MS, UI_MENU_OV_PER_FRAME,
    // the picture lines: window, game image and 3D scene sizes, the scaling to the window, frame limit and presentation
    UI_MENU_OV_WINDOW, UI_MENU_OV_OUTPUT, UI_MENU_OV_SCENE, UI_MENU_OV_SCALING, UI_MENU_OV_LIMIT, UI_MENU_OV_PRESENT,
    UI_MENU_OV_GAME_TIMING,
    UI_MENU_OV_FMT_SIZE,      // "%ux%u"
    UI_MENU_OV_NO_UPSCALER,   // Bananza: the game ran no upscaler lately (its dynamic resolution reached the full size)
    // "<filter>, sharpness %d%%": the scaling line when the present filters or sharpens
    UI_MENU_OV_SCALE_NONE, UI_MENU_OV_SCALE_BILINEAR,
    UI_MENU_PAD_DEVICE, UI_MENU_PAD_DEVICE_DESC,
    UI_MENU_COOP, UI_MENU_COOP_DESC, UI_MENU_PAD2_DEVICE, UI_MENU_PAD2_DEVICE_DESC, UI_MENU_PAD2_NEEDS_COOP,
    UI_MENU_SHORTCUTS, UI_MENU_SHORTCUT_READONLY,
    UI_MENU_SHORTCUT_SETTINGS, UI_MENU_SHORTCUT_SETTINGS_DESC,
    UI_MENU_SHORTCUT_FULLSCREEN, UI_MENU_SHORTCUT_FULLSCREEN_DESC,
    UI_MENU_SHORTCUT_PERFORMANCE, UI_MENU_SHORTCUT_PERFORMANCE_DESC,
    UI_MENU_PAD_CONNECTED, UI_MENU_PAD_NONE,
    UI_MENU_PAD_SAVED,
    UI_MENU_PAD_FULLSCREEN_HOLD, UI_MENU_PAD_FULLSCREEN_HOLD_DESC,
    UI_MENU_PAD_SHORTCUTS, UI_MENU_PAD_SHORTCUTS_DESC,
    UI_MENU_PAD_BACKGROUND, UI_MENU_PAD_BACKGROUND_DESC,
    UI_MENU_SHORTCUT_SETTINGS_COMBO_DESC,
    // "%s of %s shaders": the numbers already formatted
    UI_MENU_PAD_DEVICE_AUTO_FMT,   // "Auto: %s": the controller chosen automatically, with its name
    UI_MENU_LAST_ID = UI_MENU_PAD_DEVICE_AUTO_FMT,
    UI_TEXT_COUNT
} UiTextId;

// Bytes of the menu's description pane (ui/option_rows.cpp, struct Desc): a description plus the note appended to it
// ("after restart", "set by environment variable", a disabled row's note). UTF-8 Cyrillic takes two bytes a letter, so
// the longest Russian description is about 850 bytes; the probe checks every menu text leaves room for a note.
enum { UI_DESC_BYTES = 2048 };

// UTF-8 text for id in the language of ov_language(); English when the catalog has no row for that language.
const char *ui_text(UiTextId id);
// The same for an explicit catalog language ("en", "ja", "fr", "de", "it", "es", "nl", "pt", "ru", "zh-Hans",
// "zh-Hant", "ko"; "pt-BR" is a menu-only row); an empty entry gives the English text.
const char *ui_text_in(const char *lang, UiTextId id);
// 1 when the row of lang has its own text for id (no fallback to English), for the probe.
int ui_text_defined(const char *lang, UiTextId id);
// The catalog language for a Switch language code ("en-GB" -> "en", "zh-CN" -> "zh-Hans", ...).
const char *ui_text_lang(const char *switch_code);

// Menu text: ui_text_in(menu language, id). The menu language is GALAXY_MENU_LANG ("en", "ru", "zh-Hans" or "pt-BR"); unset,
// Chinese when the system UI language is Chinese, Russian when it is Russian, Brazilian Portuguese when it is
// Portuguese, else English. Follows a live change of
// the setting.
const char *menu_text(UiTextId id);
