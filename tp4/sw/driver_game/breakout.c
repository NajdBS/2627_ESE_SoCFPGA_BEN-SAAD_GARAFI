#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SCREEN_W 1280
#define SCREEN_H 720

#define REG_BG_COLOR 0x400
#define REG_COMMIT   0x404

#define NUM_SPRITES    64
#define MAX_MINIGUN    6
#define MAX_LASERS     6
#define MAX_LIVES_CAP  5

#define BRICK_COLS     4
#define BRICK_ROWS     8
#define NUM_BRICKS     (BRICK_COLS * BRICK_ROWS)

#define SCORE_BAR_MAX  300
#define MINIGUN_SCORE  150 /* 50% de la barre de progression = active le Minigun (1 fois) */

/* Sprites mobiles (0..16) : envoyes a chaque frame (17 * 16 = 272 octets) */
#define SPR_BALL0      0  /* 0..1 : ballon rond (2 rectangles croises) */
#define SPR_PADDLE_L   2
#define SPR_PADDLE_R   3
#define SPR_MG0        4  /* 4..9 : tirs du Minigun */
#define SPR_LASER0     10 /* 10..15 : lasers des briques jaunes */
#define SPR_TIMER_BAR  16

/* Sprites statiques / HUD (17..63) */
#define SPR_TIMER_BG   17
#define SPR_WALL_TOP   18
#define SPR_WALL_BOT   19
#define SPR_SCORE_L    20
#define SPR_SCORE_R    21
#define SPR_LIFE_L0    22 /* 22..26 : vies rouges J1 */
#define SPR_LIFE_R0    27 /* 27..31 : vies rouges J2 */
#define SPR_BRICK0     32 /* 32..63 : 32 briques */

#define WALL_H         10
#define PADDLE_W       18
#define PADDLE_H       110
#define PADDLE_L_X     44
#define PADDLE_R_X     (SCREEN_W - 44 - PADDLE_W)
#define BALL_SIZE      14

enum {
    BRICK_DEAD = 0,
    BRICK_NORMAL,
    BRICK_YELLOW
};

typedef struct {
    uint32_t xy;
    uint32_t wh;
    uint32_t rgb;
    uint32_t reserved;
} sprite_hw_t;

typedef struct {
    char name1[16];
    char name2[16];
    int duration_sec;
    int start_lives;
    int speed_level; /* 1=Facile, 2=Normale, 3=Rapide */
} game_cfg_t;

typedef struct {
    int active;
    float x, y, vx, vy;
    int owner; /* 0 = J1, 1 = J2 */
} proj_t;

typedef struct {
    float x, y, vx, vy;
    uint32_t color;
} spark_t;

static volatile sig_atomic_t running = 1;

static void on_sigint(int sig)
{
    (void)sig;
    running = 0;
}

static inline void set_sprite(sprite_hw_t *s, int x, int y, int w, int h, uint32_t rgb)
{
    if (w <= 0 || h <= 0 || x >= SCREEN_W || y >= SCREEN_H || x + w <= 0 || y + h <= 0) {
        s->xy = 0;
        s->wh = 0;
        s->rgb = 0;
        s->reserved = 0;
        return;
    }
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;

    s->xy = ((uint32_t)(y & 0xFFF) << 16) | (uint32_t)(x & 0xFFF);
    s->wh = ((uint32_t)(h & 0xFFF) << 16) | (uint32_t)(w & 0xFFF);
    s->rgb = rgb & 0xFFFFFFU;
    s->reserved = 0;
}

static void push_all_sprites(int game_fd, sprite_hw_t *sprites)
{
    uint32_t commit = 1;
    pwrite(game_fd, sprites, NUM_SPRITES * sizeof(sprite_hw_t), 0);
    pwrite(game_fd, &commit, sizeof(commit), REG_COMMIT);
}

static void set_round_ball(sprite_hw_t *sprites, int bx, int by, int active, uint32_t rgb)
{
    if (!active) {
        set_sprite(&sprites[SPR_BALL0], 0, 0, 0, 0, 0);
        set_sprite(&sprites[SPR_BALL0 + 1], 0, 0, 0, 0, 0);
        return;
    }
    set_sprite(&sprites[SPR_BALL0],     bx,     by + 3, 14, 8,  rgb);
    set_sprite(&sprites[SPR_BALL0 + 1], bx + 3, by,     8,  14, rgb);
}

static int read_encoder_delta(int fd)
{
    char buf[32];
    ssize_t n = pread(fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    return atoi(buf);
}

static void sanitize_name(char *dst, const char *src, size_t maxlen)
{
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < maxlen; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '\n' || c == '\r')
            break;
        if (isalnum(c) || c == '_' || c == '-')
            dst[j++] = (char)toupper(c);
    }
    dst[j] = '\0';
}

static void read_line(char *buf, size_t sz)
{
    if (!fgets(buf, (int)sz, stdin)) {
        buf[0] = '\0';
        return;
    }
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r'))
        buf[--len] = '\0';
}

/* Police vectorielle A-Z / 0-9 / ! (max 6 rectangles par lettre) */
static int add_letter(sprite_hw_t *sprites, int idx, char ch, int x, int y, int s, uint32_t col)
{
    int w = 4 * s;
    int h = 6 * s;
    int t = s;
    int mh = h / 2;

    if (idx + 6 > NUM_SPRITES)
        return idx;

    ch = (char)toupper((unsigned char)ch);
    switch (ch) {
        case 'A':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + mh, w, t, col);
            break;
        case 'B':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y, w - t, t, col);
            set_sprite(&sprites[idx++], x, y + mh, w - t, t, col);
            set_sprite(&sprites[idx++], x, y + h - t, w - t, t, col);
            set_sprite(&sprites[idx++], x + w - t, y + t, t, mh - t, col);
            set_sprite(&sprites[idx++], x + w - t, y + mh + t, t, h - mh - 2 * t, col);
            break;
        case 'C':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case 'D':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y, w - t, t, col);
            set_sprite(&sprites[idx++], x, y + h - t, w - t, t, col);
            set_sprite(&sprites[idx++], x + w - t, y + t, t, h - 2 * t, col);
            break;
        case 'E':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y + mh, w - t, t, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case 'F':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y + mh, w - t, t, col);
            break;
        case 'G':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            set_sprite(&sprites[idx++], x + w - t, y + mh, t, h - mh, col);
            set_sprite(&sprites[idx++], x + w / 2, y + mh, w - w / 2, t, col);
            break;
        case 'H':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + mh, w, t, col);
            break;
        case 'I':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x + (w - t) / 2, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case 'J':
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            set_sprite(&sprites[idx++], x, y + mh + t, t, h - mh - t, col);
            break;
        case 'K':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, mh, col);
            set_sprite(&sprites[idx++], x + t, y + mh, w - 2 * t, t, col);
            set_sprite(&sprites[idx++], x + w - t, y + mh + t, t, h - mh - t, col);
            break;
        case 'L':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case 'M':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x + (w - t) / 2, y, t, mh + t, col);
            break;
        case 'N':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x, y, w, t, col);
            break;
        case 'O':
        case '0':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            break;
        case 'P':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y + mh, w, t, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, mh + t, col);
            break;
        case 'Q':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, h - t, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            break;
        case 'R':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y, w - t, t, col);
            set_sprite(&sprites[idx++], x + w - t, y + t, t, mh - t, col);
            set_sprite(&sprites[idx++], x, y + mh, w - t, t, col);
            set_sprite(&sprites[idx++], x + w - 2 * t, y + mh + t, t, t, col);
            set_sprite(&sprites[idx++], x + w - t, y + mh + 2 * t, t, h - mh - 2 * t, col);
            break;
        case 'S':
        case '5':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, mh + t, col);
            set_sprite(&sprites[idx++], x, y + mh, w, t, col);
            set_sprite(&sprites[idx++], x + w - t, y + mh, t, h - mh, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case 'T':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x + (w - t) / 2, y, t, h, col);
            break;
        case 'U':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case 'V':
            set_sprite(&sprites[idx++], x, y, t, h - t, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h - t, col);
            set_sprite(&sprites[idx++], x + t, y + h - t, w - 2 * t, t, col);
            break;
        case 'W':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x + (w - t) / 2, y + mh, t, h - mh, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case 'X':
            set_sprite(&sprites[idx++], x, y, t, mh, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, mh, col);
            set_sprite(&sprites[idx++], x + t, y + mh, w - 2 * t, t, col);
            set_sprite(&sprites[idx++], x, y + mh + t, t, h - mh - t, col);
            set_sprite(&sprites[idx++], x + w - t, y + mh + t, t, h - mh - t, col);
            break;
        case 'Y':
            set_sprite(&sprites[idx++], x, y, t, mh + t, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, mh + t, col);
            set_sprite(&sprites[idx++], x, y + mh, w, t, col);
            set_sprite(&sprites[idx++], x + (w - t) / 2, y + mh, t, h - mh, col);
            break;
        case 'Z':
        case '2':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, mh + t, col);
            set_sprite(&sprites[idx++], x, y + mh, w, t, col);
            set_sprite(&sprites[idx++], x, y + mh, t, h - mh, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case '1':
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            break;
        case '3':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y + mh, w, t, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            break;
        case '4':
            set_sprite(&sprites[idx++], x, y, t, mh + t, col);
            set_sprite(&sprites[idx++], x, y + mh, w, t, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            break;
        case '6':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + mh, w, t, col);
            set_sprite(&sprites[idx++], x + w - t, y + mh, t, h - mh, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case '7':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            break;
        case '8':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y + mh, w, t, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            break;
        case '9':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, mh + t, col);
            set_sprite(&sprites[idx++], x, y + mh, w, t, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case '!':
            set_sprite(&sprites[idx++], x + t, y, t, h - 2 * t, col);
            set_sprite(&sprites[idx++], x + t, y + h - t, t, t, col);
            break;
        default:
            break;
    }
    return idx;
}

static int draw_text(sprite_hw_t *sprites, int start_idx, const char *txt,
                     int cx, int cy, int s, uint32_t col, int max_chars)
{
    int len = (int)strlen(txt);
    if (len > max_chars) len = max_chars;
    int step = 5 * s;
    int total_w = len * step - s;
    int x = cx - total_w / 2;
    int y = cy - 3 * s;
    int idx = start_idx;

    for (int i = 0; i < len; i++) {
        if (txt[i] != ' ')
            idx = add_letter(sprites, idx, txt[i], x + i * step, y, s, col);
    }
    return idx;
}

static void show_start_screen_hdmi(int game_fd, const game_cfg_t *cfg)
{
    sprite_hw_t sprites[NUM_SPRITES];
    memset(sprites, 0, sizeof(sprites));

    set_sprite(&sprites[0], 0, 0, SCREEN_W, WALL_H, 0x3A4A68);
    set_sprite(&sprites[1], 0, SCREEN_H - WALL_H, SCREEN_W, WALL_H, 0x3A4A68);
    set_sprite(&sprites[2], PADDLE_L_X, (SCREEN_H - PADDLE_H) / 2, PADDLE_W, PADDLE_H, 0xFFFFFF);
    set_sprite(&sprites[3], PADDLE_R_X, (SCREEN_H - PADDLE_H) / 2, PADDLE_W, PADDLE_H, 0x00E5FF);

    int idx = 4;
    for (int p = 0; p < cfg->start_lives && p < MAX_LIVES_CAP; p++) {
        set_sprite(&sprites[idx++], 24 + p * 20, 18, 14, 14, 0xFF2D20);
        set_sprite(&sprites[idx++], SCREEN_W - 38 - p * 20, 18, 14, 14, 0xFF2D20);
    }

    draw_text(sprites, idx, "START", SCREEN_W / 2, SCREEN_H / 2, 22, 0x00E5FF, 5);
    push_all_sprites(game_fd, sprites);
}

/* Menu START interactif dans le terminal avec ecran START sur HDMI */
static int run_start_menu(int game_fd, game_cfg_t *cfg)
{
    char line[64];

    while (running) {
        show_start_screen_hdmi(game_fd, cfg);

        printf("\n==============================================\n");
        printf("        CASSE-BRIQUE 2 JOUEURS — MENU START\n");
        printf("==============================================\n");
        printf("  1. Nom Joueur 1 (Blanc) : %s\n", cfg->name1);
        printf("  2. Nom Joueur 2 (Cyan)  : %s\n", cfg->name2);
        printf("  3. Duree de la partie   : %d secondes\n", cfg->duration_sec);
        printf("  4. Vies par joueur      : %d (coeurs rouges)\n", cfg->start_lives);
        printf("  5. Vitesse du jeu       : %s\n",
               cfg->speed_level == 1 ? "1 - Facile" :
               (cfg->speed_level == 2 ? "2 - Normale" : "3 - Rapide"));
        printf("  --------------------------------------------\n");
        printf("  [Entree] ou [S] -> LANCER LA PARTIE (START)\n");
        printf("  [Q]             -> Quitter\n");
        printf("==============================================\n");
        printf("Votre choix : ");
        fflush(stdout);

        read_line(line, sizeof(line));
        if (!running)
            return 0;

        if (line[0] == '\0' || line[0] == 's' || line[0] == 'S') {
            return 1;
        } else if (line[0] == 'q' || line[0] == 'Q') {
            return 0;
        } else if (line[0] == '1') {
            printf("Nouveau nom Joueur 1 (A-Z / 0-9) : ");
            fflush(stdout);
            read_line(line, sizeof(line));
            sanitize_name(cfg->name1, line, sizeof(cfg->name1));
            if (cfg->name1[0] == '\0') strcpy(cfg->name1, "JOUEUR1");
        } else if (line[0] == '2') {
            printf("Nouveau nom Joueur 2 (A-Z / 0-9) : ");
            fflush(stdout);
            read_line(line, sizeof(line));
            sanitize_name(cfg->name2, line, sizeof(cfg->name2));
            if (cfg->name2[0] == '\0') strcpy(cfg->name2, "JOUEUR2");
        } else if (line[0] == '3') {
            printf("Duree en secondes (15..300) : ");
            fflush(stdout);
            read_line(line, sizeof(line));
            int d = atoi(line);
            if (d >= 15 && d <= 300) cfg->duration_sec = d;
        } else if (line[0] == '4') {
            printf("Nombre de vies par joueur (1..5) : ");
            fflush(stdout);
            read_line(line, sizeof(line));
            int v = atoi(line);
            if (v >= 1 && v <= MAX_LIVES_CAP) cfg->start_lives = v;
        } else if (line[0] == '5') {
            printf("Vitesse (1=Facile, 2=Normale, 3=Rapide) : ");
            fflush(stdout);
            read_line(line, sizeof(line));
            int sp = atoi(line);
            if (sp >= 1 && sp <= 3) cfg->speed_level = sp;
        }
    }
    return 0;
}

static void update_hud(sprite_hw_t *sprites, int lives_l, int lives_r,
                       int score_l, int score_r, int mg_used_l, int mg_used_r)
{
    /* Vies en rouge uniquement */
    for (int p = 0; p < MAX_LIVES_CAP; p++) {
        set_sprite(&sprites[SPR_LIFE_L0 + p],
                   24 + p * 20, 18,
                   (p < lives_l) ? 14 : 0, 14, 0xFF2D20);
        set_sprite(&sprites[SPR_LIFE_R0 + p],
                   SCREEN_W - 38 - p * 20, 18,
                   (p < lives_r) ? 14 : 0, 14, 0xFF2D20);
    }

    int wl = (score_l * 240) / SCORE_BAR_MAX;
    int wr = (score_r * 240) / SCORE_BAR_MAX;
    if (score_l > 0 && wl < 8) wl = 8;
    if (score_r > 0 && wr < 8) wr = 8;
    if (wl > 240) wl = 240;
    if (wr > 240) wr = 240;

    /* Barre devient doree quand le seuil Minigun (50%) est atteint */
    set_sprite(&sprites[SPR_SCORE_L], 24, 38, wl, 8,
               mg_used_l ? 0xFFD700 : 0xFFFFFF);
    set_sprite(&sprites[SPR_SCORE_R], SCREEN_W - 24 - wr, 38, wr, 8,
               mg_used_r ? 0xFFD700 : 0x00E5FF);
}

static void init_bricks(int *brick_type, sprite_hw_t *sprites)
{
    const int brick_w = 28;
    const int brick_h = 62;
    const int gap_x = 18;
    const int gap_y = 12;
    const int total_w = BRICK_COLS * brick_w + (BRICK_COLS - 1) * gap_x;
    const int total_h = BRICK_ROWS * brick_h + (BRICK_ROWS - 1) * gap_y;
    const int start_x = (SCREEN_W - total_w) / 2;
    const int start_y = (SCREEN_H - total_h) / 2 + 12;

    for (int c = 0; c < BRICK_COLS; c++) {
        for (int r = 0; r < BRICK_ROWS; r++) {
            int idx = c * BRICK_ROWS + r;
            int bx = start_x + c * (brick_w + gap_x);
            int by = start_y + r * (brick_h + gap_y);
            uint32_t col;

            if (c == 1) {
                brick_type[idx] = BRICK_YELLOW;
                col = 0xFFD60A; /* Jaune : tire des lasers */
            } else {
                brick_type[idx] = BRICK_NORMAL;
                col = (c == 0) ? 0xFF3B30 : (c == 2 ? 0x34C759 : 0xAF52DE);
            }
            set_sprite(&sprites[SPR_BRICK0 + idx], bx, by, brick_w, brick_h, col);
        }
    }
}

static void spawn_proj(proj_t *pool, int max_n, int x, int y, float vx, float vy, int owner)
{
    for (int i = 0; i < max_n; i++) {
        if (!pool[i].active) {
            pool[i].active = 1;
            pool[i].x = (float)x;
            pool[i].y = (float)y;
            pool[i].vx = vx;
            pool[i].vy = vy;
            pool[i].owner = owner;
            return;
        }
    }
}

static void init_fireworks(spark_t *sparks, int count)
{
    static const uint32_t colors[6] = {
        0xFF2D95, 0xFFE600, 0x00E5FF, 0x34C759, 0xFF9500, 0xFFFFFF
    };
    for (int i = 0; i < count; i++) {
        int burst = i / 8;
        float bx = (burst == 0) ? 240.0f : (burst == 1 ? 1040.0f : (burst == 2 ? 320.0f : 960.0f));
        float by = (burst < 2) ? 150.0f : 560.0f;
        int ang = i % 8;
        float vx = (ang == 0 || ang == 1 || ang == 7) ? 4.5f : ((ang == 3 || ang == 4 || ang == 5) ? -4.5f : 0.0f);
        float vy = (ang == 1 || ang == 2 || ang == 3) ? -4.5f : ((ang == 5 || ang == 6 || ang == 7) ? 4.5f : 0.0f);
        sparks[i].x = bx;
        sparks[i].y = by;
        sparks[i].vx = vx * (1.0f + (float)(i % 3) * 0.3f);
        sparks[i].vy = vy * (1.0f + (float)((i + 1) % 3) * 0.3f);
        sparks[i].color = colors[i % 6];
    }
}

static void play_match(int game_fd, int enc0_fd, int enc1_fd, const game_cfg_t *cfg)
{
    sprite_hw_t sprites[NUM_SPRITES];
    memset(sprites, 0, sizeof(sprites));

    const float base_ball_vx = (cfg->speed_level == 1) ? 5.0f : (cfg->speed_level == 2 ? 6.8f : 8.5f);
    const float laser_speed = (cfg->speed_level == 1) ? 7.5f : (cfg->speed_level == 2 ? 9.5f : 11.5f);
    const int match_total_frames = cfg->duration_sec * 60;

    int brick_type[NUM_BRICKS];
    proj_t mg[MAX_MINIGUN];
    proj_t lasers[MAX_LASERS];
    memset(mg, 0, sizeof(mg));
    memset(lasers, 0, sizeof(lasers));

    set_sprite(&sprites[SPR_TIMER_BG], SCREEN_W / 2 - 202, 14, 404, 14, 0x202A40);
    set_sprite(&sprites[SPR_WALL_TOP], 0, 0, SCREEN_W, WALL_H, 0x3A4A68);
    set_sprite(&sprites[SPR_WALL_BOT], 0, SCREEN_H - WALL_H, SCREEN_W, WALL_H, 0x3A4A68);
    init_bricks(brick_type, sprites);

    int lives_l = cfg->start_lives;
    int lives_r = cfg->start_lives;
    int score_l = 0, score_r = 0;
    int mg_used_l = 0, mg_used_r = 0;
    int mg_frames_l = 0, mg_frames_r = 0;
    int flash_l = 0, flash_r = 0;
    int bricks_left = NUM_BRICKS;
    int timer_frames = match_total_frames;
    int pause_frames = 45;
    int laser_cd = 75;
    int dirty_static = 1;

    update_hud(sprites, lives_l, lives_r, score_l, score_r, mg_used_l, mg_used_r);

    int py0 = (SCREEN_H - PADDLE_H) / 2;
    int py1 = (SCREEN_H - PADDLE_H) / 2;
    float bx = (float)((SCREEN_W - BALL_SIZE) / 2);
    float by = (float)((SCREEN_H - BALL_SIZE) / 2);
    float bvx = base_ball_vx;
    float bvy = 3.5f;
    int last_hitter = 0;

    read_encoder_delta(enc0_fd);
    read_encoder_delta(enc1_fd);

    uint32_t frame = 0, prev_frame = 0, missed = 0;
    int victory = 0;

    printf("\n>>> PARTIE LANCEE : %s vs %s (%ds, %d vies rouges) <<<\n",
           cfg->name1, cfg->name2, cfg->duration_sec, cfg->start_lives);

    while (running) {
        if (read(game_fd, &frame, sizeof(frame)) != sizeof(frame))
            return;
        if (prev_frame != 0 && frame > prev_frame + 1)
            missed += (frame - prev_frame - 1);
        prev_frame = frame;

        py0 += read_encoder_delta(enc0_fd) * 6;
        py1 += read_encoder_delta(enc1_fd) * 6;
        if (py0 < WALL_H) py0 = WALL_H;
        if (py0 > SCREEN_H - WALL_H - PADDLE_H) py0 = SCREEN_H - WALL_H - PADDLE_H;
        if (py1 < WALL_H) py1 = WALL_H;
        if (py1 > SCREEN_H - WALL_H - PADDLE_H) py1 = SCREEN_H - WALL_H - PADDLE_H;

        if (flash_l > 0) flash_l--;
        if (flash_r > 0) flash_r--;

        if (pause_frames > 0) {
            pause_frames--;
        } else {
            if (timer_frames > 0)
                timer_frames--;
            if (timer_frames == 0) {
                victory = 0;
                break;
            }

            /* Activation automatique du Minigun (1 seule fois) a 50% de la barre de score */
            if (!mg_used_l && score_l >= MINIGUN_SCORE) {
                mg_used_l = 1;
                mg_frames_l = 240; /* 4 secondes de rafales ! */
                dirty_static = 1;
                update_hud(sprites, lives_l, lives_r, score_l, score_r, mg_used_l, mg_used_r);
                printf(">>> %s DEBLOQUE LE MINIGUN (50%% barre de score) ! <<<\n", cfg->name1);
            }
            if (!mg_used_r && score_r >= MINIGUN_SCORE) {
                mg_used_r = 1;
                mg_frames_r = 240;
                dirty_static = 1;
                update_hud(sprites, lives_l, lives_r, score_l, score_r, mg_used_l, mg_used_r);
                printf(">>> %s DEBLOQUE LE MINIGUN (50%% barre de score) ! <<<\n", cfg->name2);
            }

            /* Tirs automatiques du Minigun pendant la rafale */
            if (mg_frames_l > 0) {
                if ((mg_frames_l % 8) == 0)
                    spawn_proj(mg, MAX_MINIGUN, PADDLE_L_X + PADDLE_W + 2,
                               py0 + PADDLE_H / 2 - 2, 13.0f, 0.0f, 0);
                mg_frames_l--;
            }
            if (mg_frames_r > 0) {
                if ((mg_frames_r % 8) == 0)
                    spawn_proj(mg, MAX_MINIGUN, PADDLE_R_X - 22,
                               py1 + PADDLE_H / 2 - 2, -13.0f, 0.0f, 1);
                mg_frames_r--;
            }

            /* Tirs de lasers plus frequents depuis les briques jaunes */
            laser_cd--;
            if (laser_cd <= 0) {
                int yids[BRICK_ROWS];
                int yc = 0;
                for (int i = 0; i < NUM_BRICKS; i++)
                    if (brick_type[i] == BRICK_YELLOW) yids[yc++] = i;
                if (yc > 0) {
                    int ch = yids[rand() % yc];
                    int rx = (int)(sprites[SPR_BRICK0 + ch].xy & 0xFFF);
                    int ry = (int)((sprites[SPR_BRICK0 + ch].xy >> 16) & 0xFFF);
                    spawn_proj(lasers, MAX_LASERS, rx + 2, ry + 28,
                               (rand() % 2) ? laser_speed : -laser_speed, 0.0f, 0);
                }
                laser_cd = 65 + (rand() % 45);
            }

            /* Deplacement des balles de Minigun contre les briques */
            for (int i = 0; i < MAX_MINIGUN; i++) {
                if (!mg[i].active) continue;
                mg[i].x += mg[i].vx;
                if (mg[i].x < 0 || mg[i].x > SCREEN_W) {
                    mg[i].active = 0;
                    continue;
                }
                for (int k = 0; k < NUM_BRICKS; k++) {
                    if (brick_type[k] == BRICK_DEAD) continue;
                    int rx = (int)(sprites[SPR_BRICK0 + k].xy & 0xFFF);
                    int ry = (int)((sprites[SPR_BRICK0 + k].xy >> 16) & 0xFFF);
                    int rw = (int)(sprites[SPR_BRICK0 + k].wh & 0xFFF);
                    int rh = (int)((sprites[SPR_BRICK0 + k].wh >> 16) & 0xFFF);
                    if (mg[i].x + 20 > rx && mg[i].x < rx + rw &&
                        mg[i].y + 5 > ry && mg[i].y < ry + rh) {
                        int pts = (brick_type[k] == BRICK_YELLOW) ? 15 : 10;
                        brick_type[k] = BRICK_DEAD;
                        set_sprite(&sprites[SPR_BRICK0 + k], 0, 0, 0, 0, 0);
                        bricks_left--;
                        mg[i].active = 0;
                        if (mg[i].owner == 0) score_l += pts;
                        else score_r += pts;
                        update_hud(sprites, lives_l, lives_r, score_l, score_r, mg_used_l, mg_used_r);
                        dirty_static = 1;
                        break;
                    }
                }
            }

            /* Deplacement du ballon rond */
            bx += bvx;
            by += bvy;
            if (by <= WALL_H) {
                by = (float)WALL_H;
                bvy = -bvy;
            } else if (by + BALL_SIZE >= SCREEN_H - WALL_H) {
                by = (float)(SCREEN_H - WALL_H - BALL_SIZE);
                bvy = -bvy;
            }

            if (bvx < 0.0f &&
                bx <= PADDLE_L_X + PADDLE_W && bx + BALL_SIZE >= PADDLE_L_X &&
                by + BALL_SIZE >= py0 && by <= py0 + PADDLE_H) {
                float hit = (by + BALL_SIZE * 0.5f) - (py0 + PADDLE_H * 0.5f);
                bx = (float)(PADDLE_L_X + PADDLE_W);
                bvx = -bvx;
                bvy = hit * 0.14f;
                if (bvy > -1.5f && bvy < 1.5f) bvy = (hit >= 0.0f) ? 2.0f : -2.0f;
                last_hitter = 0;
            } else if (bvx > 0.0f &&
                       bx + BALL_SIZE >= PADDLE_R_X && bx <= PADDLE_R_X + PADDLE_W &&
                       by + BALL_SIZE >= py1 && by <= py1 + PADDLE_H) {
                float hit = (by + BALL_SIZE * 0.5f) - (py1 + PADDLE_H * 0.5f);
                bx = (float)(PADDLE_R_X - BALL_SIZE);
                bvx = -bvx;
                bvy = hit * 0.14f;
                if (bvy > -1.5f && bvy < 1.5f) bvy = (hit >= 0.0f) ? 2.0f : -2.0f;
                last_hitter = 1;
            }

            for (int k = 0; k < NUM_BRICKS; k++) {
                if (brick_type[k] == BRICK_DEAD) continue;
                int rx = (int)(sprites[SPR_BRICK0 + k].xy & 0xFFF);
                int ry = (int)((sprites[SPR_BRICK0 + k].xy >> 16) & 0xFFF);
                int rw = (int)(sprites[SPR_BRICK0 + k].wh & 0xFFF);
                int rh = (int)((sprites[SPR_BRICK0 + k].wh >> 16) & 0xFFF);
                if (bx + BALL_SIZE > rx && bx < rx + rw &&
                    by + BALL_SIZE > ry && by < ry + rh) {
                    int btype = brick_type[k];
                    brick_type[k] = BRICK_DEAD;
                    set_sprite(&sprites[SPR_BRICK0 + k], 0, 0, 0, 0, 0);
                    bricks_left--;

                    int pts = (btype == BRICK_YELLOW) ? 15 : 10;
                    if (last_hitter == 0) score_l += pts;
                    else score_r += pts;
                    update_hud(sprites, lives_l, lives_r, score_l, score_r, mg_used_l, mg_used_r);
                    dirty_static = 1;

                    float ol = (bx + BALL_SIZE) - rx;
                    float or_ = (rx + rw) - bx;
                    float ot = (by + BALL_SIZE) - ry;
                    float ob = (ry + rh) - by;
                    float mx = (ol < or_) ? ol : or_;
                    float my = (ot < ob) ? ot : ob;
                    if (mx < my) bvx = -bvx;
                    else bvy = -bvy;

                    /* Brique jaune cassee -> salve de 2 lasers rapides */
                    if (btype == BRICK_YELLOW) {
                        spawn_proj(lasers, MAX_LASERS, rx - 14, ry + 28, -laser_speed, 0.0f, 0);
                        spawn_proj(lasers, MAX_LASERS, rx + rw, ry + 28, laser_speed, 0.0f, 1);
                    }
                    break;
                }
            }

            if (bricks_left == 0) {
                victory = 1;
                break;
            }

            if (bx < 0.0f || bx + BALL_SIZE > SCREEN_W) {
                int out_left = (bx < 0.0f);
                if (out_left) lives_l--;
                else lives_r--;
                update_hud(sprites, lives_l, lives_r, score_l, score_r, mg_used_l, mg_used_r);
                dirty_static = 1;
                printf("%s rate le ballon ! Vies : %s=%d | %s=%d\n",
                       out_left ? cfg->name1 : cfg->name2,
                       cfg->name1, lives_l, cfg->name2, lives_r);
                if (lives_l <= 0 || lives_r <= 0) {
                    victory = 0;
                    break;
                }
                bx = (float)((SCREEN_W - BALL_SIZE) / 2);
                by = (float)((SCREEN_H - BALL_SIZE) / 2);
                bvx = out_left ? base_ball_vx : -base_ball_vx;
                bvy = ((rand() % 2) == 0) ? 3.5f : -3.5f;
                pause_frames = 40;
            }

            /* Lasers des briques jaunes */
            for (int i = 0; i < MAX_LASERS; i++) {
                if (!lasers[i].active) continue;
                lasers[i].x += lasers[i].vx;
                if (lasers[i].x <= PADDLE_L_X + PADDLE_W && lasers[i].x + 30 >= PADDLE_L_X &&
                    lasers[i].y + 6 >= py0 && lasers[i].y <= py0 + PADDLE_H) {
                    lasers[i].active = 0;
                    lives_l--;
                    flash_l = 16;
                    update_hud(sprites, lives_l, lives_r, score_l, score_r, mg_used_l, mg_used_r);
                    dirty_static = 1;
                    printf("LASER sur %s ! Vies : %s=%d | %s=%d\n",
                           cfg->name1, cfg->name1, lives_l, cfg->name2, lives_r);
                } else if (lasers[i].x + 30 >= PADDLE_R_X && lasers[i].x <= PADDLE_R_X + PADDLE_W &&
                           lasers[i].y + 6 >= py1 && lasers[i].y <= py1 + PADDLE_H) {
                    lasers[i].active = 0;
                    lives_r--;
                    flash_r = 16;
                    update_hud(sprites, lives_l, lives_r, score_l, score_r, mg_used_l, mg_used_r);
                    dirty_static = 1;
                    printf("LASER sur %s ! Vies : %s=%d | %s=%d\n",
                           cfg->name2, cfg->name1, lives_l, cfg->name2, lives_r);
                } else if (lasers[i].x < -34.0f || lasers[i].x > SCREEN_W + 34.0f) {
                    lasers[i].active = 0;
                }
                if (lives_l <= 0 || lives_r <= 0) {
                    victory = 0;
                    goto match_over;
                }
            }
        }

        set_round_ball(sprites, (int)(bx + 0.5f), (int)(by + 0.5f), 1, 0xFFE600);
        set_sprite(&sprites[SPR_PADDLE_L], PADDLE_L_X, py0, PADDLE_W, PADDLE_H,
                   flash_l ? 0xFF2D20 : (mg_frames_l ? 0xFFD700 : 0xFFFFFF));
        set_sprite(&sprites[SPR_PADDLE_R], PADDLE_R_X, py1, PADDLE_W, PADDLE_H,
                   flash_r ? 0xFF2D20 : (mg_frames_r ? 0xFFD700 : 0x00E5FF));

        for (int i = 0; i < MAX_MINIGUN; i++) {
            set_sprite(&sprites[SPR_MG0 + i], (int)mg[i].x, (int)mg[i].y,
                       mg[i].active ? 20 : 0, 5, mg[i].owner == 0 ? 0xFFFFFF : 0x00E5FF);
        }
        for (int i = 0; i < MAX_LASERS; i++) {
            set_sprite(&sprites[SPR_LASER0 + i], (int)lasers[i].x, (int)lasers[i].y,
                       lasers[i].active ? 30 : 0, 6, 0xFF3B00);
        }

        int tw = (timer_frames * 400) / match_total_frames;
        if (timer_frames > 0 && tw < 2) tw = 2;
        uint32_t tcol = (timer_frames > match_total_frames / 3) ? 0x30D158 :
                        ((timer_frames > 600) ? 0xFF9F0A : (((frame / 8) % 2) ? 0xFF3B30 : 0xFFFFFF));
        set_sprite(&sprites[SPR_TIMER_BAR], SCREEN_W / 2 - tw / 2, 16, tw, 10, tcol);

        if (dirty_static) {
            pwrite(game_fd, sprites, sizeof(sprites), 0);
            dirty_static = 0;
        } else {
            pwrite(game_fd, sprites, 17 * sizeof(sprite_hw_t), 0);
        }
        uint32_t commit = 1;
        pwrite(game_fd, &commit, sizeof(commit), REG_COMMIT);
    }

match_over:
    if (!running)
        return;

    /* Determination du gagnant + affichage des resultats */
    const char *winner_txt = "EGALITE";
    uint32_t winner_col = 0xFFE600;
    if (lives_l <= 0 && lives_r > 0) {
        winner_txt = cfg->name2;
        winner_col = 0x00E5FF;
    } else if (lives_r <= 0 && lives_l > 0) {
        winner_txt = cfg->name1;
        winner_col = 0xFFFFFF;
    } else if (score_l > score_r) {
        winner_txt = cfg->name1;
        winner_col = 0xFFFFFF;
    } else if (score_r > score_l) {
        winner_txt = cfg->name2;
        winner_col = 0x00E5FF;
    }

    printf("\n==============================================\n");
    printf("          RESULTATS DE LA PARTIE\n");
    printf("==============================================\n");
    printf("  Statut   : %s\n", victory ? "VICTOIRE (TOUTES LES BRIQUES CASSEES) !" : "GAME OVER");
    printf("  Gagnant  : %s\n", winner_txt);
    printf("  %-12s : %3d pts | %d/%d vies rouges | Minigun: %s\n",
           cfg->name1, score_l, lives_l, cfg->start_lives, mg_used_l ? "Oui" : "Non");
    printf("  %-12s : %3d pts | %d/%d vies rouges | Minigun: %s\n",
           cfg->name2, score_r, lives_r, cfg->start_lives, mg_used_r ? "Oui" : "Non");
    printf("  Briques  : %d / %d detruites | Temps restant : %ds\n",
           NUM_BRICKS - bricks_left, NUM_BRICKS, timer_frames / 60);
    printf("  Perf     : %u frames (%u manquees)\n", frame, missed);
    printf("==============================================\n");

    spark_t sparks[32];
    if (victory)
        init_fireworks(sparks, 32);

    /* Animation de fin sur HDMI (3,5 s) */
    for (int f = 0; f < 210 && running; f++) {
        uint32_t fr = 0;
        if (read(game_fd, &fr, sizeof(fr)) != sizeof(fr))
            break;
        memset(sprites, 0, sizeof(sprites));
        if (victory) {
            static const uint32_t rainbow[6] = {
                0xFFE600, 0x00E5FF, 0xFF2D95, 0x34C759, 0xFF9500, 0xFFFFFF
            };
            int idx = draw_text(sprites, 0, "WOAAH!", SCREEN_W / 2, 230, 18, rainbow[(f / 5) % 6], 6);
            idx = draw_text(sprites, idx, winner_txt, SCREEN_W / 2, 470, 11, winner_col, 7);
            for (int i = 0; i < 32 && idx < NUM_SPRITES; i++) {
                sparks[i].x += sparks[i].vx;
                sparks[i].y += sparks[i].vy;
                sparks[i].vy += 0.08f;
                set_sprite(&sprites[idx++], (int)sparks[i].x, (int)sparks[i].y, 10, 10, sparks[i].color);
            }
        } else {
            uint32_t gc = ((f / 10) % 2) ? 0xFF2D20 : 0xFF6B60;
            int idx = draw_text(sprites, 0, "GAME OVER", SCREEN_W / 2, 230, 14, gc, 9);
            draw_text(sprites, idx, winner_txt, SCREEN_W / 2, 470, 11, winner_col, 7);
        }
        push_all_sprites(game_fd, sprites);
    }
}

int main(void)
{
    int game_fd = open("/dev/game", O_RDWR);
    int enc0_fd = open("/dev/encoder0", O_RDONLY);
    int enc1_fd = open("/dev/encoder1", O_RDONLY);

    if (game_fd < 0 || enc0_fd < 0 || enc1_fd < 0) {
        perror("open devices (/dev/game, /dev/encoder0, /dev/encoder1)");
        if (game_fd >= 0) close(game_fd);
        if (enc0_fd >= 0) close(enc0_fd);
        if (enc1_fd >= 0) close(enc1_fd);
        return EXIT_FAILURE;
    }

    signal(SIGINT, on_sigint);
    srand(42);

    uint32_t bg = 0x101828;
    pwrite(game_fd, &bg, sizeof(bg), REG_BG_COLOR);

    game_cfg_t cfg = {
        .name1 = "JOUEUR1",
        .name2 = "JOUEUR2",
        .duration_sec = 60,
        .start_lives = 3,
        .speed_level = 2
    };

    int open_menu = 1;
    while (running) {
        if (open_menu) {
            if (!run_start_menu(game_fd, &cfg))
                break;
        }
        play_match(game_fd, enc0_fd, enc1_fd, &cfg);
        if (!running)
            break;

        char choice[16];
        printf("\n[1] Rejouer   [2] Menu START / Parametres   [0] Quitter : ");
        fflush(stdout);
        read_line(choice, sizeof(choice));
        if (choice[0] == '0' || choice[0] == 'q' || choice[0] == 'Q')
            break;
        open_menu = (choice[0] == '2');
    }

    close(enc1_fd);
    close(enc0_fd);
    close(game_fd);
    return EXIT_SUCCESS;
}
