// The host text catalog (runtime/ui_text.c) in the four menu languages, linked with the real ui_text.c and nothing
// else of the runtime. cfg_value, cfg_version, plat_ui_language and ov_language are the stubs below: the menu language
// comes from the fake GALAXY_MENU_LANG, as the in-game menu's choice would set it. No game files, window or device.
//
// Checked: every id has English text, the fallback of every other language (ui_text_in), and menu_text follows
// GALAXY_MENU_LANG. The stronger rule of runtime/ov_probe.c probe_menu_text, every menu id in Russian and Chinese too, is
// left out: about thirty menu ids (the amiibo tab, the controller shortcuts) have no Russian text yet.
#include <stdio.h>
#include <string.h>

#include "cfg.h"
#include "ov.h"
#include "platform/platform.h"
#include "ui_text.h"

static const char *menu_lang = "";   // the fake GALAXY_MENU_LANG
static unsigned version;              // bumped with every change of it, as cfg_set bumps cfg_version

const char *cfg_value(const char *name) { return !strcmp(name, "GALAXY_MENU_LANG") ? menu_lang : ""; }
unsigned cfg_version(void) { return version; }
const char *plat_ui_language(void) { return "en-US"; }
const char *ov_language(void) { return "en-US"; }

static unsigned checks, failures;

#define CHECK(c, ...) do { checks++; if (!(c)) { \
    failures++; fprintf(stderr, "line %d: %s: ", __LINE__, #c); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); \
} } while (0)

// The printf conversions of a text in order ("%%" skipped): flags, width and precision are kept, the letter ends one.
static void conversions(const char *s, char *out, size_t size) {
    size_t n = 0;
    for (; *s; s++) {
        if (*s != '%') continue;
        if (s[1] == '%' || s[1] == ' ') { s += s[1] == '%'; continue; }   // "%%" and a bare "100 % "
        for (s++; *s && !strchr("diouxXsfeEgGc", *s); s++)
            if (n + 1 < size) out[n++] = *s;
        if (*s && n + 2 < size) { out[n++] = *s; out[n++] = '|'; }
        if (!*s) break;
    }
    out[n] = 0;
}

int main(void) {
    for (int id = 0; id < UI_TEXT_COUNT; id++)
        CHECK(ui_text_defined("en", (UiTextId)id), "id %d has no English text", id);

    // Brazilian Portuguese is a full catalog: every id has its own text with the English conversions in the same order
    for (int id = 0; id < UI_TEXT_COUNT; id++) {
        char en[64], pt[64];
        conversions(ui_text_in("en", (UiTextId)id), en, sizeof en);
        conversions(ui_text_in("pt-BR", (UiTextId)id), pt, sizeof pt);
        CHECK(ui_text_defined("pt-BR", (UiTextId)id), "id %d has no pt-BR text", id);
        CHECK(!strcmp(en, pt), "id %d: pt-BR conversions \"%s\" differ from English \"%s\"", id, pt, en);
    }
    // the game's own Portuguese keeps its keyboard row, apart from the menu's pt-BR row
    CHECK(!strcmp(ui_text_lang("pt-BR"), "pt"), "the game's pt-BR no longer maps to the pt row");
    CHECK(!strcmp(ui_text_in(ui_text_lang("pt-BR"), UI_SWKBD_PAD_HINT), "Comando: A = OK, B = Cancelar"),
          "the game's pt keyboard text changed");
    CHECK(strcmp(ui_text_in("pt-BR", UI_MENU_CONTINUE), ui_text_in("en", UI_MENU_CONTINUE)), "pt-BR menu is English");
    // GALAXY_MENU_LANG: "pt-BR" and "pt" pick the row; the stubbed system language is English
    menu_lang = "pt"; version++;
    CHECK(menu_text(UI_MENU_CONTINUE) == ui_text_in("pt-BR", UI_MENU_CONTINUE), "menu_text ignores MENU_LANG=pt");
    menu_lang = ""; version++;
    CHECK(menu_text(UI_MENU_CONTINUE) == ui_text_in("en", UI_MENU_CONTINUE), "an English system picked another menu");

    if (failures) {
        fprintf(stderr, "%u of %u checks failed\n", failures, checks);
        return 1;
    }
    printf("ui_text_langs_test: %u checks passed\n", checks);
    return 0;
}
