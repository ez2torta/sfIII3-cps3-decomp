/*
 * MENU.C  the screen before the game: picture, sound, controls and the arcade's game options
 *
 * It is drawn with the BIOS's font straight into the frame buffer, in the console's standard signal, which every screen
 * takes. The settings are kept on a memory card.
 */

#include <kos.h>
#include <dc/biosfont.h>
#include <dc/fs_vmu.h>
#include <stddef.h>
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

SETUP setup;
s32 menu_tour;
u8 menu_train;
const u8 action_bits[] = { 1, 2, 4, 8, 16, 32, 7, 56, 0 };
const u8 stick_reach[] = { 255, 48, 32, 80 };          /* of 128 */
#define UNUSED 8                /* the last of action_bits */

static const char* const hz[] = { "59.94 Hz compatible", "59.60 Hz arcade" };
static const char* const tv[] = { "240p", "480i" };
static const char* const sizes[] = { "4:3", "ancha", "pantalla completa" };
static const char* const widths[] = { "640 (normal)", "1280 (mas suave)" };
static const char* const scans[] = { "no", "suaves", "medias", "fuertes" };
static const char* const volumes[] = { "100%", "75%", "50%", "25%" };
static const char* const parts[] = { "100%", "75%", "50%", "25%", "nada" };
static const char* const sticks[] = { "no", "normal", "sensible", "dura (mando gastado)" };
static const char* const lines_by[] = { "240 dobles (normal)", "480 dibujadas" };
static const char* const backgrounds[] = { "en tiras (normal)", "pieza por pieza" };
static const char* const fighters[] = { "preparados (normal)", "comprimidos" };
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

enum { TITLE, BYTE, MOVE, GAME, SAVE, RESET, START, LEARN, TRY };
typedef struct {
    u8 type, count;
    const char* name;           /* TITLE: a section, up to the next one */
    void* value;
    const char* const* names;
    const char* help;           /* up to 46 letters */
} ITEM;

#define MAP(n, name, i) { BYTE, 9, "J" #n " boton " name, &setup.map[n - 1][i], actions, "Que hace ese boton del control " #n "." }
#define OPTION(name, i, names, help) { GAME, sizeof(names) / sizeof(*names), name, &setup.game[i], names, help }
static const ITEM items[] = {
    { TITLE, 0, "INICIO" },
    { START, 0, "EMPEZAR", 0, 0, "Start empieza desde cualquier parte." },
    { BYTE, 4, "Modo", &menu_train, modes, "Arcade, practica, versus libre o survival." },
    { SAVE, 0, "Guardar en la memory card", 0, 0, "Guarda todos los ajustes. Boton A." },
    { RESET, 0, "Volver a los valores por defecto", 0, 0, "No toca lo guardado hasta que guardes. Boton A." },
    { TITLE, 0, "IMAGEN" },
    { BYTE, 2, "Frecuencia", &setup.arcade_hz, hz, "La del arcade no la acepta toda pantalla." },
    { BYTE, 2, "Senal TV (sin VGA)", &setup.interlace, tv, "240p se ve como en el arcade." },
    { BYTE, 3, "Tamanio", &setup.size, sizes, "4:3 es la forma del arcade." },
    { BYTE, 2, "Ancho de dibujo", &setup.smooth, widths, "1280 empareja los pixeles; puede ir mas lento." },
    { BYTE, 4, "Scanlines (480)", &setup.scanlines, scans, "Lineas oscuras de monitor, en VGA o 480i." },
    { MOVE, 32, "Mover horizontal", &setup.move_x, 0, "Si la imagen no queda centrada." },
    { MOVE, 16, "Mover vertical", &setup.move_y, 0, "Si la imagen no queda centrada." },
    { TITLE, 0, "SONIDO" },
    { BYTE, 4, "Volumen general", &setup.volume, volumes, "De todo." },
    { BYTE, 5, "Musica", &setup.music, parts, "Solo la musica." },
    { BYTE, 5, "Golpes y voces", &setup.effects, parts, "Todo lo que no es musica." },
    OPTION("Salida", HW_SOUND_MONO, sound_out, "Estereo o mono."),
    OPTION("Sonido en la demo", HW_DEMO_SOUND, demo, "Mientras nadie juega."),
    { TITLE, 0, "REGLAS" },
    OPTION("Creditos", HW_FREE_PLAY, coins, "Moneda: ambos gatillos + Start, y soltar."),
    OPTION("Dificultad", HW_DIFFICULTY, levels8, "La de la CPU."),
    OPTION("Danio", HW_DAMAGE, levels4, "Cuanto quitan los golpes."),
    OPTION("Velocidad del reloj", HW_TIMER, levels4, "El tiempo de cada round."),
    OPTION("Rounds contra CPU", HW_ROUNDS_1P, rounds, "Rounds de cada pelea contra la CPU."),
    OPTION("Rounds versus", HW_ROUNDS_2P, rounds, "Rounds de cada pelea entre dos."),
    OPTION("Bonus stages", HW_BONUS, bonus, "El auto y los balones de Sean."),
    OPTION("Modo evento (arcade)", HW_EVENT, event, "El de los torneos: nadie sigue al perder."),
    { TITLE, 0, "MANDOS" },
    { LEARN, 0, "Configurar botones J1", (void*)0, 0, "Te pide cada golpe y aprietas su boton." },
    { LEARN, 1, "Configurar botones J2", (void*)0, 0, "Te pide cada golpe y aprietas su boton." },
    { TRY, 0, "Probar los botones", 0, 0, "Muestra lo que aprietas y que golpe es." },
    { BYTE, 4, "Palanca analogica", &setup.stick, sticks, "Cuanto hay que moverla para que cuente." },
    MAP(1, "X", 0), MAP(1, "Y", 1), MAP(1, "L / Z", 2), MAP(1, "A", 3), MAP(1, "B", 4), MAP(1, "R / C", 5),
    MAP(2, "X", 0), MAP(2, "Y", 1), MAP(2, "L / Z", 2), MAP(2, "A", 3), MAP(2, "B", 4), MAP(2, "R / C", 5),
    { TITLE, 0, "AVANZADO" },
    { BYTE, 5, "Peleas solas", &tour, tours, "La consola juega sola, para medir." },
    { BYTE, 2, "Lineas por HDMI/VGA", &setup.all_lines, lines_by, "Dibujar 480 cuesta mas y se ve igual." },
    { BYTE, 2, "Fondos", &setup.whole_tiles, backgrounds, "Solo para comparar velocidad." },
    { BYTE, 2, "Personajes", &setup.old_packing, fighters, "Solo para comparar velocidad." },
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

#define MAGIC 0x36334653        /* "SF36": change it with SETUP */
#define MAGIC_35 0x35334653     /* the same, but it ends before `music` */
#define BYTES_35 offsetof(SETUP, music)
typedef struct {
    u32 magic;
    SETUP setup;
} SAVED;
static SETUP kept;              /* what is on the card, or the defaults */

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
        for (at = 0; at + 4 + (ssize_t)BYTES_35 <= got; at += 4) {
            SAVED s;
            memset(&s, 0, sizeof(s));
            memcpy(&s, buf + at, got - at < (ssize_t)sizeof(s) ? got - at : (ssize_t)sizeof(s));
            if (s.magic == MAGIC_35) {
                memset((u8*)&s.setup + BYTES_35, 0, sizeof(SETUP) - BYTES_35);
            } else if (s.magic != MAGIC || at + (ssize_t)sizeof(s) > got) {
                continue;
            }
            if (sound_values(&s.setup)) {
                setup = kept = s.setup;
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
            kept = setup;
            return c + 1;
        }
    }
    return 0;
}

/* in the game: with what the card has, not with what was changed in the menu and not kept */
s32 menu_keep(const s8* train, u32 best) {
    SETUP now = setup;
    s32 ok;
    setup = kept;
    if (train) {
        memcpy(setup.train, train, sizeof(setup.train));
        setup.trained = 1;
    }
    setup.best = best > 0xFFFF ? 0xFFFF : best;
    ok = save();
    setup = now;
    return ok;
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
            if (c->ltrig > 160) held |= CONT_Z;         /* the same on an arcade stick, which has no triggers */
            if (c->rtrig > 160) held |= CONT_C;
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

/* the sections, each from its title to the next */
static s32 section_of(s32 item) {
    while (items[item].type != TITLE) {
        item--;
    }
    return item;
}

static s32 section_end(s32 title) {
    for (title++; title < ITEMS && items[title].type != TITLE; title++) {
    }
    return title;
}

static s32 section_step(s32 title, s32 step) {
    do {
        title = (title + ITEMS + step) % ITEMS;
    } while (items[title].type != TITLE);
    return title;
}

#define LIST 3                  /* the row of the first */
static void draw(s32 cursor, const char* note) {
    s32 title = section_of(cursor), first = title + 1, end = section_end(title), rows = ROWS - LIST - 3, i, top;
    char s[80] = "";
    top = end - first > rows && cursor - first >= rows - 1 ? cursor - rows + 2 : first;
    top = top + rows > end && end - first > rows ? end - rows : top;
    line(0, "  3RD STRIKE  -  VERSION BETA", 0xFFFF);
    for (i = 0; i < ITEMS; i++) {
        if (items[i].type == TITLE) {
            snprintf(s + strlen(s), sizeof(s) - strlen(s), i == title ? "[%s]" : i && section_step(i, -1) == title ? "%s" : " %s", items[i].name);
        }
    }
    line(1, s, cursor == title ? 0xFFE0 : 0x07FF);
    line(2, end - first > rows ? "                       (hay mas, hacia abajo)" : "", 0x8410);
    for (i = 0; i < rows; i++) {
        s[0] = 0;
        if (top + i < end) {
            value_text(&items[top + i], s);
            if (top + i == cursor) s[0] = '>';
        }
        line(LIST + i, s, top + i == cursor ? 0xFFE0 : 0xC618);
    }
    snprintf(s, sizeof(s), "  %s", cursor == title ? "Izq/der: otra seccion." : items[cursor].help ? items[cursor].help : "");
    line(ROWS - 3, s, 0xFFFF);
    line(ROWS - 2, note, 0x07E0);
    line(ROWS - 1, "  L/R seccion   Izq/der cambia   Start juega", 0x8410);
}

/* ---- the buttons */

static const u32 button_bits[BUTTONS] = { CONT_X, CONT_Y, CONT_Z, CONT_A, CONT_B, CONT_C };
static const char* const button_names[BUTTONS] = { "X", "Y", "L/Z", "A", "B", "R/C" };

/* one blow after another: the button that is pressed is its own. The rest do nothing. 0: left with Start */
static s32 learn(s32 player) {
    u8 map[BUTTONS];
    s32 want, i;
    char s[64];
    memset(map, UNUSED, sizeof(map));
    vid_clear(0, 0, 0);
    snprintf(s, sizeof(s), "  BOTONES DEL JUGADOR %d", (int)player + 1);
    line(1, s, 0xFFFF);
    line(ROWS - 1, "  Start: salir sin cambiar nada", 0x8410);
    for (want = 0; want < 6; want++) {
        snprintf(s, sizeof(s), "  Aprieta el boton para %s", actions[want]);
        line(3, s, 0xFFE0);
        for (i = BUTTONS; i == BUTTONS;) {
            u32 p = pressed();
            if (p & CONT_START) return 0;
            for (i = 0; i < BUTTONS && !(p & button_bits[i] && map[i] == UNUSED); i++) {
            }
        }
        map[i] = want;
        snprintf(s, sizeof(s), "    %s  %s", actions[want], button_names[i]);
        line(5 + want, s, 0x07E0);
    }
    memcpy(setup.map[player], map, sizeof(map));
    return 1;
}

/* what each pad sends and what the game makes of it, until Start is held */
static void try_out(void) {
    s32 n, i, held = 0;
    char s[80];
    vid_clear(0, 0, 0);
    line(1, "  PROBAR LOS BOTONES", 0xFFFF);
    line(ROWS - 1, "  Start apretado 1 segundo: salir", 0x8410);
    while (held < 60) {
        u32 any = 0;
        vid_waitvbl();
        for (n = 0; n < 2; n++) {
            maple_device_t* dev = maple_enum_type(n, MAPLE_FUNC_CONTROLLER);
            cont_state_t* c = dev ? (cont_state_t*)maple_dev_status(dev) : 0;
            s32 row = 3 + n * 6, reach = stick_reach[setup.stick];
            if (!c) {
                snprintf(s, sizeof(s), "  Jugador %d: sin control", (int)n + 1);
                line(row, s, 0x8410);
                for (i = 1; i < 4; i++) line(row + i, "", 0);
                continue;
            }
            u32 b = c->buttons | (c->ltrig > 160 ? CONT_Z : 0) | (c->rtrig > 160 ? CONT_C : 0);
            any |= b;
            snprintf(s, sizeof(s), "  Jugador %d: control en el puerto %c", (int)n + 1, 'A' + dev->port);
            line(row, s, 0x07FF);
            snprintf(s, sizeof(s), "    Direccion: %s%s%s%s", b & CONT_DPAD_UP || c->joyy < -reach ? "arriba " : "", b & CONT_DPAD_DOWN || c->joyy > reach ? "abajo " : "",
                     b & CONT_DPAD_LEFT || c->joyx < -reach ? "izquierda " : "", b & CONT_DPAD_RIGHT || c->joyx > reach ? "derecha" : "");
            line(row + 1, s, 0xFFFF);
            snprintf(s, sizeof(s), "    Botones: ");
            for (i = 0; i < BUTTONS; i++) {
                if (b & button_bits[i]) {
                    snprintf(s + strlen(s), sizeof(s) - strlen(s), "%s=%s ", button_names[i], actions[setup.map[n][i]]);
                }
            }
            if (b & CONT_START) snprintf(s + strlen(s), sizeof(s) - strlen(s), "Start");
            line(row + 2, s, 0xFFE0);
            snprintf(s, sizeof(s), "    Palanca: %+4d %+4d   gatillos: %3d %3d", c->joyx, c->joyy, c->ltrig, c->rtrig);
            line(row + 3, s, 0xC618);
        }
        held = any & CONT_START ? held + 1 : 0;
    }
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

/* where to tell what goes wrong */
#define BETA_ISSUES "github.com/ez2torta/3rdstrike-dc"

/* before the menu, once: this is not finished */
static void beta_notice(void) {
    line(2, "  VERSION BETA", 0xFFE0);
    line(4, "  Este port todavia se esta probando y", 0xFFFF);
    line(5, "  puede fallar.", 0xFFFF);
    line(7, "  Si algo falla, cuentalo en los issues de:", 0xFFFF);
    line(9, "  " BETA_ISSUES, 0x07FF);
    line(11, "  Di que paso, con que personajes, y si es", 0xC618);
    line(12, "  consola (que cable) o emulador.", 0xC618);
    line(15, "  Aprieta A o Start para seguir.", 0x07E0);
    while (!(pressed() & (CONT_A | CONT_START))) {
    }
    vid_clear(0, 0, 0);
}

static s32 has_card(void) {
    return maple_enum_type(0, MAPLE_FUNC_MEMCARD) != 0;
}

void menu_run(void) {
    s32 cursor = 1, redraw = 1, asked = 0, i;
    const char* note = "";
    menu_defaults();
    kept = setup;
    video_mode(0);
    vid_clear(0, 0, 0);
    thd_sleep(500);             /* the pads and the card are found */
    load();
    if (pad() & CONT_Y) {       /* held: as if nothing had been saved, but for the record */
        i = setup.best;
        menu_defaults();
        setup.best = i;
    }
    pressed();
    beta_notice();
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
        s32 step = p & (CONT_DPAD_RIGHT | CONT_A) ? 1 : p & CONT_DPAD_LEFT ? -1 : 0, title = section_of(cursor);
        redraw = 1;
        note = "";
        if (asked == 1 && p & CONT_A) {         /* to the question below */
            line(ROWS - 2, "  Guardando...", 0x07E0);
            if (!save()) {
                asked = 2;
                note = "  No se pudo guardar. Start: jugar igual";
                continue;
            }
            p = CONT_START;
        }
        if (p & CONT_START || (p & CONT_A && t->type == START)) {
            if (!asked && memcmp(&setup, &kept, sizeof(setup)) && has_card()) {
                asked = 1;
                note = "  Cambios sin guardar. A: guardar  Start: no";
                continue;
            }
            if (!setup.arcade_hz || confirm_hz()) {
                break;
            }
            setup.arcade_hz = 0;
            note = "  Quedo en 59.94 Hz";
            asked = 0;
            continue;
        }
        asked = 0;
        if (p & (CONT_Z | CONT_C)) {
            cursor = section_step(title, p & CONT_C ? 1 : -1) + 1;
        } else if (p & (CONT_DPAD_UP | CONT_DPAD_DOWN)) {       /* the row of the sections is one more */
            i = section_end(title) - title;
            cursor = title + (cursor - title + (p & CONT_DPAD_UP ? i - 1 : 1)) % i;
        } else if (step && t->type == TITLE) {
            cursor = section_step(title, step);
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
            line(ROWS - 2, "  Guardando...", 0x07E0);
            i = save();
            note = i == 0 ? "  No se pudo guardar: hay memory card?" : "  Guardado";
        } else if (p & CONT_A && t->type == RESET) {
            i = setup.best;
            menu_defaults();
            setup.best = i;
            note = "  Valores por defecto (sin guardar)";
        } else if (p & CONT_A && t->type == LEARN) {
            note = learn(t->count) ? "  Botones cambiados" : "  Sin cambios";
            vid_clear(0, 0, 0);
        } else if (p & CONT_A && t->type == TRY) {
            try_out();
            vid_clear(0, 0, 0);
            pressed();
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
