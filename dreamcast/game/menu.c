/*
 * MENU.C  the screen before the game: picture, sound, controls and the arcade's game options
 *
 * It is drawn with the BIOS's font straight into the frame buffer, in the console's standard signal, which every screen
 * takes. The settings are kept on a memory card.
 */

#include <kos.h>
#include <dc/biosfont.h>
#include <dc/fs_vmu.h>
#include <stdio.h>
#include <string.h>

#define TYPES_H
typedef signed char s8;
typedef unsigned char u8;
typedef short s16;
typedef unsigned short u16;
typedef int s32;
typedef unsigned int u32;
#include "hw.h"
#include "menu.h"
#include "train.h"

SETUP setup;
s32 menu_tour;
u8 menu_train;
const u8 action_bits[] = { 1, 2, 4, 8, 16, 32, 7, 56, 0 };

static const char* const no_yes[] = { "NO", "SI" };
static const char* const hz[] = { "59.94 Hz compatible", "59.60 Hz arcade" };
static const char* const tv[] = { "240p", "480i" };
static const char* const sizes[] = { "4:3", "ancha", "pantalla completa" };
static const char* const widths[] = { "640 rapido", "1280 suave (lento)" };
static const char* const scans[] = { "no", "suaves", "medias", "fuertes" };
static const char* const volumes[] = { "100%", "75%", "50%", "25%" };
static const char* const lines_by[] = { "240 dobles (rapido)", "480 dibujadas" };
static const char* const backgrounds[] = { "en tiras (nuevo)", "pieza por pieza" };
static const char* const fighters[] = { "preparados (nuevo)", "comprimidos" };
static const char* const actions[] = { "LP", "MP", "HP", "LK", "MK", "HK", "3 punios", "3 patadas", "nada" };
/* the arcade's options: the first is -1, leave it */
static const char* const coins[] = { "monedas (arcade)", "free play" };
static const char* const sound_out[] = { "como el arcade", "estereo", "mono" };
static const char* const demo[] = { "como el arcade", "no", "si" };
static const char* const levels8[] = { "como el arcade", "1 (facil)", "2", "3", "4", "5", "6", "7", "8 (dificil)" };
static const char* const levels4[] = { "como el arcade", "1", "2", "3", "4" };
static const char* const rounds[] = { "como el arcade", "1 round", "3 rounds", "5 rounds", "7 rounds" };
static const char* const bonus[] = { "como el arcade", "no", "si" };
static const char* const event[] = { "como el arcade", "no", "si" };

static const char* const modes[] = { "arcade", "ENTRENAMIENTO", "EVENTO ESPECIAL", "SURVIVAL" };     /* nor this */
static u8 tour;                 /* not kept on the card: it is for once */
static const char* const tours[] = { "no", "12 pesadas (12 min)", "todos, 38 (40 min)", "todo, 342 (6 h)", "lo nuevo (10 min)" };

enum { TITLE, BYTE, MOVE, GAME, SAVE, RESET, START };
typedef struct {
    u8 type, count;
    const char* name;
    void* value;
    const char* const* names;
} ITEM;

#define MAP(n, name, i) { BYTE, 9, "P" #n " boton " name, &setup.map[n - 1][i], actions }
#define OPTION(name, i, names) { GAME, sizeof(names) / sizeof(*names), name, &setup.game[i], names }
static const ITEM items[] = {
    { START, 0, "EMPEZAR (o Start)" },
    { BYTE, 4, "Modo", &menu_train, modes },
    { TITLE, 0, "-- Imagen --" },
    { BYTE, 2, "Frecuencia", &setup.arcade_hz, hz },
    { BYTE, 2, "Senal TV (sin VGA)", &setup.interlace, tv },
    { BYTE, 3, "Tamanio", &setup.size, sizes },
    { BYTE, 2, "Ancho de dibujo", &setup.smooth, widths },
    { BYTE, 4, "Scanlines (480)", &setup.scanlines, scans },
    { MOVE, 32, "Mover horizontal", &setup.move_x },
    { MOVE, 16, "Mover vertical", &setup.move_y },
    { TITLE, 0, "-- Pruebas de velocidad --" },
    { BYTE, 5, "Peleas solas", &tour, tours },
    { BYTE, 2, "Lineas por HDMI/VGA", &setup.all_lines, lines_by },
    { BYTE, 2, "Fondos", &setup.whole_tiles, backgrounds },
    { BYTE, 2, "Personajes", &setup.old_packing, fighters },
    { TITLE, 0, "-- Sonido --" },
    OPTION("Salida", HW_SOUND_MONO, sound_out),
    { BYTE, 4, "Volumen", &setup.volume, volumes },
    OPTION("Sonido en la demo", HW_DEMO_SOUND, demo),
    { TITLE, 0, "-- Juego --" },
    OPTION("Creditos", HW_FREE_PLAY, coins),
    OPTION("Dificultad", HW_DIFFICULTY, levels8),
    OPTION("Danio", HW_DAMAGE, levels4),
    OPTION("Velocidad del reloj", HW_TIMER, levels4),
    OPTION("Rounds contra CPU", HW_ROUNDS_1P, rounds),
    OPTION("Rounds versus", HW_ROUNDS_2P, rounds),
    OPTION("Bonus stages", HW_BONUS, bonus),
    OPTION("Modo evento (arcade)", HW_EVENT, event),
    { TITLE, 0, "-- Controles --" },
    { BYTE, 2, "Palanca analogica", &setup.stick, no_yes },
    MAP(1, "X", 0), MAP(1, "Y", 1), MAP(1, "L / Z", 2), MAP(1, "A", 3), MAP(1, "B", 4), MAP(1, "R / C", 5),
    MAP(2, "X", 0), MAP(2, "Y", 1), MAP(2, "L / Z", 2), MAP(2, "A", 3), MAP(2, "B", 4), MAP(2, "R / C", 5),
    { TITLE, 0, "-- Ajustes --" },
    { SAVE, 0, "Guardar en la memory card" },
    { RESET, 0, "Volver a los valores por defecto" },
};
#define ITEMS ((s32)(sizeof(items) / sizeof(*items)))

void menu_defaults(void) {
    s32 n, i;
    memset(&setup, 0, sizeof(setup));
    setup.stick = 1;
    for (n = 0; n < 2; n++) {
        for (i = 0; i < BUTTONS; i++) {
            setup.map[n][i] = i;
        }
    }
    memset(setup.game, -1, sizeof(setup.game));
}

/* ---- the memory card */

#define MAGIC 0x35334653        /* "SF35": change it with SETUP */
typedef struct {
    u32 magic;
    SETUP setup;
} SAVED;

static const char* const cards[] = { "/vmu/a1/SF3SET", "/vmu/a2/SF3SET", "/vmu/b1/SF3SET", "/vmu/b2/SF3SET" };

/* a value out of range, from a damaged file, must not reach the tables */
static s32 sound_values(const SETUP* s) {
    s32 i;
    for (i = 0; i < ITEMS; i++) {
        const ITEM* t = &items[i];
        if (t->value == &tour || t->value == &menu_train || (t->type != BYTE && t->type != MOVE && t->type != GAME)) {
            continue;
        }
        const u8* v = (const u8*)s + ((u8*)t->value - (u8*)&setup);
        if (t->type == BYTE && *v >= t->count) return 0;
        if (t->type == MOVE && (*(const s8*)v > t->count || *(const s8*)v < -t->count)) return 0;
        if (t->type == GAME && (*(const s8*)v < -1 || *(const s8*)v >= t->count - 1)) return 0;
    }
    return 1;
}

static void load(void) {
    u8 buf[1024];
    u32 c;
    for (c = 0; c < 4; c++) {
        file_t f = fs_open(cards[c], O_RDONLY);
        if (f == FILEHND_INVALID) {
            continue;
        }
        ssize_t got = fs_read(f, buf, sizeof(buf)), at;
        fs_close(f);
        /* looked for, as the file may or may not come with its header */
        for (at = 0; at + (ssize_t)sizeof(SAVED) <= got; at += 4) {
            SAVED s;
            memcpy(&s, buf + at, sizeof(s));
            if (s.magic == MAGIC && sound_values(&s.setup)) {
                setup = s.setup;
                return;
            }
        }
    }
}

static s32 save(void) {
    static u8 icon[512];
    SAVED s = { MAGIC, setup };
    vmu_pkg_t pkg;
    u32 c, i;
    memset(&pkg, 0, sizeof(pkg));
    strcpy(pkg.desc_short, "SF3 ajustes");
    strcpy(pkg.desc_long, "3rd Strike: ajustes");
    strcpy(pkg.app_id, "SF3GAME");
    pkg.icon_cnt = 1;
    pkg.icon_pal[0] = 0xF000;
    pkg.icon_pal[1] = 0xFF80;
    for (i = 0; i < 512; i++) {
        icon[i] = (i / 16 / 4 + i % 16 / 2) & 1 ? 0x11 : 0;
    }
    pkg.icon_data = icon;
    for (c = 0; c < 4; c++) {
        file_t f = fs_open(cards[c], O_WRONLY | O_TRUNC);
        if (f == FILEHND_INVALID) {
            continue;
        }
        s32 ok = fs_vmu_set_header(f, &pkg) == 0 && fs_write(f, &s, sizeof(s)) == (ssize_t)sizeof(s);
        if (fs_close(f) == 0 && ok) {
            return c + 1;
        }
    }
    return 0;
}

/* ---- the screen */

#define COLUMNS 48
#define ROWS 18

static u32 pad(void) {
    u32 held = 0, n;
    for (n = 0; n < 2; n++) {
        maple_device_t* dev = maple_enum_type(n, MAPLE_FUNC_CONTROLLER);
        cont_state_t* c = dev ? (cont_state_t*)maple_dev_status(dev) : 0;
        if (c) {
            held |= c->buttons;
            if (c->joyy < -64) held |= CONT_DPAD_UP;
            if (c->joyy > 64) held |= CONT_DPAD_DOWN;
            if (c->joyx < -64) held |= CONT_DPAD_LEFT;
            if (c->joyx > 64) held |= CONT_DPAD_RIGHT;
        }
    }
    return held;
}

/* the buttons that went down, and the directions again while held */
static u32 pressed(void) {
    static u32 was, frames;
    vid_waitvbl();
    u32 now = pad(), down = now & ~was;
    u32 dirs = now & (CONT_DPAD_UP | CONT_DPAD_DOWN | CONT_DPAD_LEFT | CONT_DPAD_RIGHT);
    frames = now == was && dirs ? frames + 1 : 0;
    if (frames > 20 && frames % 4 == 0) {
        down |= dirs;
    }
    was = now;
    return down;
}

static void line(s32 row, const char* text, u32 color) {
    char s[COLUMNS + 1];
    snprintf(s, sizeof(s), "%-48s", text);
    if (vid_mode->height <= 240) {      /* half the lines: the training mode's letters, or the BIOS's would be twice as tall */
        u32 i, x, y;
        u8 dots[64];
        for (i = 0; i < COLUMNS; i++) {
            u16* to = vram_s + (12 + row * 12) * 640 + 32 + i * 12;
            u32 c = s[i];
            train_glyph(c >= 'a' && c <= 'z' ? c - 32 : c, dots);
            for (y = 0; y < 12; y++, to += 640) {
                for (x = 0; x < 12; x++) {
                    to[x] = y < 8 && dots[y * 8 + x / 2] == 1 ? color : 0;
                }
            }
        }
        return;
    }
    bfont_set_foreground_color(color);
    bfont_draw_str(vram_s + (row * 24 + 24) * 640 + 32, 640, 1, s);
}

static void value_text(const ITEM* t, char* s) {
    switch (t->type) {
    case BYTE: snprintf(s, 64, "  %-22s %s", t->name, t->names[*(u8*)t->value]); break;
    case GAME: snprintf(s, 64, "  %-22s %s", t->name, t->names[*(s8*)t->value + 1]); break;
    case MOVE: snprintf(s, 64, "  %-22s %+d", t->name, *(s8*)t->value); break;
    default: snprintf(s, 64, "  %s", t->name); break;
    }
}

static void draw(s32 cursor, const char* note) {
    s32 rows = ROWS - 2, i;
    static s32 top;
    if (cursor < top + 1) top = cursor > 0 ? cursor - 1 : 0;
    if (cursor >= top + rows) top = cursor - rows + 1;
    line(0, "  3RD STRIKE    izq/der cambia, Start juega", 0xFFFF);
    for (i = 0; i < rows; i++) {
        char s[64] = "";
        const ITEM* t = &items[top + i];
        if (top + i < ITEMS) {
            value_text(t, s);
            if (top + i == cursor) s[0] = '>';
        }
        line(i + 1, s, top + i == cursor ? 0xFFE0 : t->type == TITLE ? 0x07FF : 0xC618);
    }
    line(rows + 1, note, 0x07E0);
}

/* The arcade's signal is not standard: shown first, and kept only if the player, who then sees it, says so */
static s32 confirm_hz(void) {
    s32 frames;
    video_mode(1);
    vid_clear(0, 0, 0);
    line(2, "  Senal del arcade, 59.60 Hz.", 0xFFFF);
    line(4, "  Si ves esto, aprieta A.", 0xFFE0);
    for (frames = 600; frames; frames--) {
        u32 p = pressed();
        if (p & CONT_A) return 1;
        if (p & CONT_B) break;
        if (frames % 60 == 0) {
            char s[64];
            snprintf(s, 64, "  Si no, vuelve sola en %d s", (int)frames / 60);
            line(6, s, 0xC618);
        }
    }
    video_mode(0);
    vid_clear(0, 0, 0);
    return 0;
}

void menu_run(void) {
    s32 cursor = 0, redraw = 1, i;
    const char* note = "";
    menu_defaults();
    video_mode(0);
    vid_clear(0, 0, 0);
    thd_sleep(500);             /* the pads and the card are found */
    if (!(pad() & CONT_Y)) {    /* held: as if nothing had been saved */
        load();
    }
    pressed();
    for (;;) {
        if (redraw) {
            draw(cursor, note);
            redraw = 0;
        }
        u32 p = pressed();
        if (!p) {
            continue;
        }
        const ITEM* t = &items[cursor];
        s32 step = p & (CONT_DPAD_RIGHT | CONT_A) ? 1 : p & CONT_DPAD_LEFT ? -1 : 0;
        redraw = 1;
        note = "";
        if (p & CONT_START || (p & CONT_A && t->type == START)) {
            if (!setup.arcade_hz || confirm_hz()) {
                break;
            }
            setup.arcade_hz = 0;
            note = "  Quedo en 59.94 Hz";
        } else if (p & (CONT_DPAD_UP | CONT_DPAD_DOWN)) {
            do {
                cursor = (cursor + (p & CONT_DPAD_UP ? ITEMS - 1 : 1)) % ITEMS;
            } while (items[cursor].type == TITLE);
        } else if (step && t->type == BYTE) {
            u8* v = t->value;
            *v = (*v + t->count + step) % t->count;
        } else if (step && t->type == GAME) {
            s8* v = t->value;
            *v = (*v + 1 + t->count + step) % t->count - 1;
        } else if (step && t->type == MOVE) {
            s8* v = t->value;
            s32 to = *v + step;
            *v = to > t->count ? t->count : to < -t->count ? -t->count : to;
        } else if (p & CONT_A && t->type == SAVE) {
            line(ROWS - 1, "  Guardando...", 0x07E0);
            i = save();
            note = i == 0 ? "  No se pudo guardar: hay memory card?" : "  Guardado";
        } else if (p & CONT_A && t->type == RESET) {
            menu_defaults();
            note = "  Valores por defecto (sin guardar)";
        }
    }
    menu_tour = tour;
    /* what starts the game here must not reach it */
    while (pad() & (CONT_START | CONT_A)) {
        vid_waitvbl();
    }
    video_mode(setup.arcade_hz);
    vid_clear(0, 0, 0);
}
