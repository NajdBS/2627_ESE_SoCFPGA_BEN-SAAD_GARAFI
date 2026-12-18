#define _POSIX_C_SOURCE 200809L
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

#define NUM_SPRITES  64
#define MAX_BALLS    3
#define MAX_GIFTS    2
#define MAX_MISSILES 4
#define MAX_LIVES    5

#define BRICK_COLS   4
#define BRICK_ROWS   8
#define NUM_BRICKS   (BRICK_COLS * BRICK_ROWS)

#define MATCH_FRAMES (60 * 60) /* 60 secondes a 60 Hz */

/* Sprites mobiles (0..14) : envoyes a chaque frame (15 * 16 = 240 octets) */
#define SPR_BALL0      0  /* 2 sprites par ballon rond : 0..5 */
#define SPR_PADDLE_L   6
#define SPR_PADDLE_R   7
#define SPR_GIFT0      8  /* 8..9 */
#define SPR_MISSILE0   10 /* 10..13 */
#define SPR_TIMER_BAR  14

/* Sprites statiques / evenementiels (15..63) */
#define SPR_TIMER_BG   15
#define SPR_WALL_TOP   16
#define SPR_WALL_BOT   17
#define SPR_SCORE_L    18
#define SPR_SCORE_R    19
#define SPR_LIFE_L0    20 /* 20..24 */
#define SPR_LIFE_R0    25 /* 25..29 */
#define SPR_BRICK0     30 /* 30..61 */

#define WALL_H         10
#define PADDLE_W       18
#define PADDLE_H       110
#define PADDLE_L_X     44
#define PADDLE_R_X     (SCREEN_W - 44 - PADDLE_W)
#define BALL_SIZE      14

enum {
    BRICK_DEAD = 0,
    BRICK_NORMAL,
    BRICK_YELLOW,
    BRICK_GIFT
};

enum {
    STATE_PLAYING = 0,
    STATE_GAMEOVER,
    STATE_WOAAH
};

typedef struct {
    uint32_t xy;
    uint32_t wh;
    uint32_t rgb;
    uint32_t reserved;
} sprite_hw_t;

typedef struct {
    int active;
    float x, y, vx, vy;
    int last_hitter; /* 0 = gauche, 1 = droite */
} ball_t;

typedef struct {
    int active;
    float x, y, vx, vy;
} moving_obj_t;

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

/* Ballon rond compose de 2 rectangles croises (14x8 + 8x14) */
static void set_round_ball(sprite_hw_t *sprites, int slot, int bx, int by, int active, uint32_t rgb)
{
    int idx = SPR_BALL0 + slot * 2;
    if (!active) {
        set_sprite(&sprites[idx], 0, 0, 0, 0, 0);
        set_sprite(&sprites[idx + 1], 0, 0, 0, 0, 0);
        return;
    }
    set_sprite(&sprites[idx],     bx,     by + 3, 14, 8,  rgb);
    set_sprite(&sprites[idx + 1], bx + 3, by,     8,  14, rgb);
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

static void update_life_and_score_hud(sprite_hw_t *sprites, int lives_l, int lives_r,
                                      int score_l, int score_r)
{
    for (int p = 0; p < MAX_LIVES; p++) {
        set_sprite(&sprites[SPR_LIFE_L0 + p],
                   24 + p * 20, 18,
                   (p < lives_l) ? 14 : 0, 14, 0xFFFFFF);
        set_sprite(&sprites[SPR_LIFE_R0 + p],
                   SCREEN_W - 38 - p * 20, 18,
                   (p < lives_r) ? 14 : 0, 14, 0x00E5FF);
    }

    int wl = (score_l * 240) / 300;
    int wr = (score_r * 240) / 300;
    if (score_l > 0 && wl < 8) wl = 8;
    if (score_r > 0 && wr < 8) wr = 8;
    if (wl > 240) wl = 240;
    if (wr > 240) wr = 240;

    set_sprite(&sprites[SPR_SCORE_L], 24, 38, wl, 8, 0xFFFFFF);
    set_sprite(&sprites[SPR_SCORE_R], SCREEN_W - 24 - wr, 38, wr, 8, 0x00E5FF);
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
                col = 0xFFD60A; /* Jaune : lance des missiles */
            } else if ((c == 2 && (r == 2 || r == 5)) ||
                       (c == 3 && (r == 1 || r == 6))) {
                brick_type[idx] = BRICK_GIFT;
                col = 0xFF2D95; /* Rose cadeau : garantit le boost 3 ballons */
            } else {
                brick_type[idx] = BRICK_NORMAL;
                col = (c == 0) ? 0xFF3B30 : (c == 2 ? 0x34C759 : 0xAF52DE);
            }
            set_sprite(&sprites[SPR_BRICK0 + idx], bx, by, brick_w, brick_h, col);
        }
    }
}

static void spawn_single_ball(ball_t *balls, int dir)
{
    for (int i = 0; i < MAX_BALLS; i++)
        balls[i].active = 0;
    balls[0].active = 1;
    balls[0].x = (float)((SCREEN_W - BALL_SIZE) / 2);
    balls[0].y = (float)((SCREEN_H - BALL_SIZE) / 2);
    balls[0].vx = (dir >= 0) ? 6.5f : -6.5f;
    balls[0].vy = ((rand() % 2) == 0) ? 3.5f : -3.5f;
    balls[0].last_hitter = (dir >= 0) ? 0 : 1;
}

static void spawn_triple_balls(ball_t *balls, int side, int paddle_y)
{
    static const float v_angles[3] = { -4.2f, 0.0f, 4.2f };
    int sx = (side == 0) ? (PADDLE_L_X + PADDLE_W + 6) : (PADDLE_R_X - BALL_SIZE - 6);
    int sy = paddle_y + PADDLE_H / 2 - BALL_SIZE / 2;
    float vx = (side == 0) ? 7.0f : -7.0f;

    for (int i = 0; i < MAX_BALLS; i++) {
        balls[i].active = 1;
        balls[i].x = (float)sx;
        balls[i].y = (float)sy;
        balls[i].vx = vx;
        balls[i].vy = v_angles[i];
        balls[i].last_hitter = side;
    }
}

static void spawn_gift(moving_obj_t *gifts, int x, int y, int dir)
{
    for (int i = 0; i < MAX_GIFTS; i++) {
        if (!gifts[i].active) {
            gifts[i].active = 1;
            gifts[i].x = (float)x;
            gifts[i].y = (float)y;
            gifts[i].vx = (dir == 0) ? -4.0f : 4.0f;
            gifts[i].vy = (float)((rand() % 3) - 1) * 1.2f;
            return;
        }
    }
}

static void spawn_missile(moving_obj_t *missiles, int x, int y, int dir)
{
    for (int i = 0; i < MAX_MISSILES; i++) {
        if (!missiles[i].active) {
            missiles[i].active = 1;
            missiles[i].x = (float)x;
            missiles[i].y = (float)y;
            missiles[i].vx = (dir == 0) ? -7.5f : 7.5f;
            missiles[i].vy = 0.0f;
            return;
        }
    }
}

static int add_letter(sprite_hw_t *sprites, int idx, char ch, int x, int y, int s, uint32_t col)
{
    int w = 4 * s;
    int h = 6 * s;
    int t = s;

    switch (ch) {
        case 'G':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            set_sprite(&sprites[idx++], x + w - t, y + h / 2, t, h - h / 2, col);
            set_sprite(&sprites[idx++], x + w / 2, y + h / 2, w - w / 2, t, col);
            break;
        case 'A':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + h / 2, w, t, col);
            break;
        case 'M':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x + (w - t) / 2, y, t, h / 2 + t, col);
            break;
        case 'E':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y + h / 2, w - t, t, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case 'O':
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            break;
        case 'V':
            set_sprite(&sprites[idx++], x, y, t, h - t, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h - t, col);
            set_sprite(&sprites[idx++], x + t, y + h - t, w - 2 * t, t, col);
            break;
        case 'R':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x, y, w, t, col);
            set_sprite(&sprites[idx++], x, y + h / 2, w, t, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h / 2, col);
            set_sprite(&sprites[idx++], x + w - t, y + h / 2 + t, t, h - (h / 2 + t), col);
            break;
        case 'W':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x + (w - t) / 2, y + h / 2, t, h - h / 2, col);
            set_sprite(&sprites[idx++], x, y + h - t, w, t, col);
            break;
        case 'H':
            set_sprite(&sprites[idx++], x, y, t, h, col);
            set_sprite(&sprites[idx++], x + w - t, y, t, h, col);
            set_sprite(&sprites[idx++], x, y + h / 2, w, t, col);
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

static int draw_banner_text(sprite_hw_t *sprites, const char *txt, int cx, int cy, int s, uint32_t col)
{
    int len = (int)strlen(txt);
    int step = 5 * s;
    int total_w = len * step - s;
    int x = cx - total_w / 2;
    int y = cy - 3 * s;
    int idx = 0;

    for (int i = 0; i < len; i++) {
        if (txt[i] != ' ' && idx + 5 < NUM_SPRITES)
            idx = add_letter(sprites, idx, txt[i], x + i * step, y, s, col);
    }
    return idx;
}

static void init_fireworks(spark_t *sparks, int count)
{
    static const uint32_t colors[6] = {
        0xFF2D95, 0xFFE600, 0x00E5FF, 0x34C759, 0xFF9500, 0xFFFFFF
    };
    for (int i = 0; i < count; i++) {
        int burst = i / 8;
        float bx = (burst == 0) ? 260.0f : (burst == 1 ? 1020.0f : (burst == 2 ? 320.0f : (burst == 3 ? 960.0f : 640.0f)));
        float by = (burst < 2) ? 160.0f : 560.0f;
        int ang = (i % 8);
        float vx = (ang == 0 || ang == 1 || ang == 7) ? 4.5f : ((ang == 3 || ang == 4 || ang == 5) ? -4.5f : 0.0f);
        float vy = (ang == 1 || ang == 2 || ang == 3) ? -4.5f : ((ang == 5 || ang == 6 || ang == 7) ? 4.5f : 0.0f);
        sparks[i].x = bx;
        sparks[i].y = by;
        sparks[i].vx = vx * (1.0f + (float)(i % 3) * 0.35f);
        sparks[i].vy = vy * (1.0f + (float)((i + 1) % 3) * 0.35f);
        sparks[i].color = colors[i % 6];
    }
}

static void setup_arena(sprite_hw_t *sprites, int *brick_type, ball_t *balls,
                        moving_obj_t *gifts, moving_obj_t *missiles,
                        int *lives_l, int *lives_r, int *score_l, int *score_r,
                        int *timer_frames, int *bricks_left, int *pause_frames)
{
    memset(sprites, 0, NUM_SPRITES * sizeof(sprite_hw_t));
    memset(gifts, 0, MAX_GIFTS * sizeof(moving_obj_t));
    memset(missiles, 0, MAX_MISSILES * sizeof(moving_obj_t));

    set_sprite(&sprites[SPR_TIMER_BG], SCREEN_W / 2 - 202, 14, 404, 14, 0x202A40);
    set_sprite(&sprites[SPR_WALL_TOP], 0, 0, SCREEN_W, WALL_H, 0x3A4A68);
    set_sprite(&sprites[SPR_WALL_BOT], 0, SCREEN_H - WALL_H, SCREEN_W, WALL_H, 0x3A4A68);

    *lives_l = MAX_LIVES;
    *lives_r = MAX_LIVES;
    *score_l = 0;
    *score_r = 0;
    *timer_frames = MATCH_FRAMES;
    *bricks_left = NUM_BRICKS;
    *pause_frames = 45;

    init_bricks(brick_type, sprites);
    update_life_and_score_hud(sprites, *lives_l, *lives_r, *score_l, *score_r);
    spawn_single_ball(balls, 1);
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

    sprite_hw_t sprites[NUM_SPRITES];
    uint32_t bg = 0x101828;
    pwrite(game_fd, &bg, sizeof(bg), REG_BG_COLOR);

    int brick_type[NUM_BRICKS];
    ball_t balls[MAX_BALLS];
    moving_obj_t gifts[MAX_GIFTS];
    moving_obj_t missiles[MAX_MISSILES];
    spark_t sparks[40];

    int py0 = (SCREEN_H - PADDLE_H) / 2;
    int py1 = (SCREEN_H - PADDLE_H) / 2;
    int flash_l = 0, flash_r = 0;
    int lives_l, lives_r, score_l, score_r;
    int timer_frames, bricks_left, pause_frames;
    int state = STATE_PLAYING;
    int state_frames = 0;
    int missile_cooldown = 180;
    int dirty_static = 1;

    setup_arena(sprites, brick_type, balls, gifts, missiles,
                &lives_l, &lives_r, &score_l, &score_r,
                &timer_frames, &bricks_left, &pause_frames);

    read_encoder_delta(enc0_fd);
    read_encoder_delta(enc1_fd);

    uint32_t frame = 0, prev_frame = 0, missed = 0;
    printf("Casse-brique Arcade (60s, 5 vies, cadeaux 3 balles, missiles jaunes) ! Ctrl+C pour quitter.\n");

    while (running) {
        if (read(game_fd, &frame, sizeof(frame)) != sizeof(frame))
            break;
        if (prev_frame != 0 && frame > prev_frame + 1)
            missed += (frame - prev_frame - 1);
        prev_frame = frame;

        /* Lecture encodeurs a chaque frame */
        py0 += read_encoder_delta(enc0_fd) * 6;
        py1 += read_encoder_delta(enc1_fd) * 6;
        if (py0 < WALL_H) py0 = WALL_H;
        if (py0 > SCREEN_H - WALL_H - PADDLE_H) py0 = SCREEN_H - WALL_H - PADDLE_H;
        if (py1 < WALL_H) py1 = WALL_H;
        if (py1 > SCREEN_H - WALL_H - PADDLE_H) py1 = SCREEN_H - WALL_H - PADDLE_H;

        if (state == STATE_GAMEOVER || state == STATE_WOAAH) {
            state_frames--;
            if (state == STATE_WOAAH) {
                static const uint32_t rainbow[6] = {
                    0xFFE600, 0x00E5FF, 0xFF2D95, 0x34C759, 0xFF9500, 0xFFFFFF
                };
                uint32_t tc = rainbow[(frame / 5) % 6];
                memset(sprites, 0, sizeof(sprites));
                int base = draw_banner_text(sprites, "WOAAH!", SCREEN_W / 2, SCREEN_H / 2, 22, tc);
                for (int i = 0; i < 40 && base + i < NUM_SPRITES; i++) {
                    sparks[i].x += sparks[i].vx;
                    sparks[i].y += sparks[i].vy;
                    sparks[i].vy += 0.08f;
                    set_sprite(&sprites[base + i], (int)sparks[i].x, (int)sparks[i].y, 10, 10, sparks[i].color);
                }
            } else {
                uint32_t gc = ((frame / 10) % 2) ? 0xFF3B30 : 0xFF6B60;
                memset(sprites, 0, sizeof(sprites));
                draw_banner_text(sprites, "GAME OVER", SCREEN_W / 2, SCREEN_H / 2, 16, gc);
            }

            if (state_frames <= 0) {
                state = STATE_PLAYING;
                setup_arena(sprites, brick_type, balls, gifts, missiles,
                            &lives_l, &lives_r, &score_l, &score_r,
                            &timer_frames, &bricks_left, &pause_frames);
                flash_l = 0;
                flash_r = 0;
                missile_cooldown = 180;
                dirty_static = 1;
                printf("\n=== NOUVELLE PARTIE (60s, 5 vies chacun) ===\n");
            } else {
                dirty_static = 1;
            }
            goto send_frame;
        }

        /* === ETAT JEU EN COURS === */
        if (flash_l > 0) flash_l--;
        if (flash_r > 0) flash_r--;

        if (pause_frames > 0) {
            pause_frames--;
        } else {
            /* Decompte des 60 secondes */
            if (timer_frames > 0) {
                timer_frames--;
                if (timer_frames % 300 == 0 && timer_frames > 0)
                    printf("Temps restant : %ds | Score J1=%d J2=%d | Briques=%d\n",
                           timer_frames / 60, score_l, score_r, bricks_left);
            }
            if (timer_frames == 0) {
                printf("\n=== TEMPS ECOULE (60s) -> GAME OVER ! (J1=%d pts | J2=%d pts) ===\n",
                       score_l, score_r);
                state = STATE_GAMEOVER;
                state_frames = 240;
                dirty_static = 1;
                goto send_frame;
            }

            /* Tir periodique aleatoire depuis une brique jaune encore vivante */
            missile_cooldown--;
            if (missile_cooldown <= 0) {
                int yellow_ids[BRICK_ROWS];
                int ycount = 0;
                for (int i = 0; i < NUM_BRICKS; i++) {
                    if (brick_type[i] == BRICK_YELLOW)
                        yellow_ids[ycount++] = i;
                }
                if (ycount > 0) {
                    int chosen = yellow_ids[rand() % ycount];
                    int rx = (int)(sprites[SPR_BRICK0 + chosen].xy & 0xFFF);
                    int ry = (int)((sprites[SPR_BRICK0 + chosen].xy >> 16) & 0xFFF);
                    spawn_missile(missiles, rx + 2, ry + 28, rand() % 2);
                }
                missile_cooldown = 180 + (rand() % 90);
            }

            /* Mise a jour des ballons (jusqu'a 3 ballons ronds) */
            for (int b = 0; b < MAX_BALLS; b++) {
                if (!balls[b].active)
                    continue;

                balls[b].x += balls[b].vx;
                balls[b].y += balls[b].vy;

                if (balls[b].y <= WALL_H) {
                    balls[b].y = (float)WALL_H;
                    balls[b].vy = -balls[b].vy;
                } else if (balls[b].y + BALL_SIZE >= SCREEN_H - WALL_H) {
                    balls[b].y = (float)(SCREEN_H - WALL_H - BALL_SIZE);
                    balls[b].vy = -balls[b].vy;
                }

                /* Rebond raquette gauche */
                if (balls[b].vx < 0.0f &&
                    balls[b].x <= PADDLE_L_X + PADDLE_W && balls[b].x + BALL_SIZE >= PADDLE_L_X &&
                    balls[b].y + BALL_SIZE >= py0 && balls[b].y <= py0 + PADDLE_H) {
                    float hit = (balls[b].y + BALL_SIZE * 0.5f) - (py0 + PADDLE_H * 0.5f);
                    balls[b].x = (float)(PADDLE_L_X + PADDLE_W);
                    balls[b].vx = -balls[b].vx;
                    balls[b].vy = hit * 0.14f;
                    if (balls[b].vy > -1.5f && balls[b].vy < 1.5f)
                        balls[b].vy = (hit >= 0.0f) ? 2.0f : -2.0f;
                    balls[b].last_hitter = 0;
                } else if (balls[b].vx > 0.0f &&
                           balls[b].x + BALL_SIZE >= PADDLE_R_X && balls[b].x <= PADDLE_R_X + PADDLE_W &&
                           balls[b].y + BALL_SIZE >= py1 && balls[b].y <= py1 + PADDLE_H) {
                    float hit = (balls[b].y + BALL_SIZE * 0.5f) - (py1 + PADDLE_H * 0.5f);
                    balls[b].x = (float)(PADDLE_R_X - BALL_SIZE);
                    balls[b].vx = -balls[b].vx;
                    balls[b].vy = hit * 0.14f;
                    if (balls[b].vy > -1.5f && balls[b].vy < 1.5f)
                        balls[b].vy = (hit >= 0.0f) ? 2.0f : -2.0f;
                    balls[b].last_hitter = 1;
                }

                /* Collisions avec les briques */
                for (int i = 0; i < NUM_BRICKS; i++) {
                    if (brick_type[i] == BRICK_DEAD)
                        continue;
                    int rx = (int)(sprites[SPR_BRICK0 + i].xy & 0xFFF);
                    int ry = (int)((sprites[SPR_BRICK0 + i].xy >> 16) & 0xFFF);
                    int rw = (int)(sprites[SPR_BRICK0 + i].wh & 0xFFF);
                    int rh = (int)((sprites[SPR_BRICK0 + i].wh >> 16) & 0xFFF);

                    if (balls[b].x + BALL_SIZE > rx && balls[b].x < rx + rw &&
                        balls[b].y + BALL_SIZE > ry && balls[b].y < ry + rh) {
                        int btype = brick_type[i];
                        brick_type[i] = BRICK_DEAD;
                        set_sprite(&sprites[SPR_BRICK0 + i], 0, 0, 0, 0, 0);
                        bricks_left--;

                        int pts = (btype == BRICK_GIFT) ? 20 : ((btype == BRICK_YELLOW) ? 15 : 10);
                        if (balls[b].last_hitter == 0) score_l += pts;
                        else score_r += pts;
                        update_life_and_score_hud(sprites, lives_l, lives_r, score_l, score_r);
                        dirty_static = 1;

                        float ol = (balls[b].x + BALL_SIZE) - rx;
                        float or_ = (rx + rw) - balls[b].x;
                        float ot = (balls[b].y + BALL_SIZE) - ry;
                        float ob = (ry + rh) - balls[b].y;
                        float mx = (ol < or_) ? ol : or_;
                        float my = (ot < ob) ? ot : ob;
                        if (mx < my) balls[b].vx = -balls[b].vx;
                        else balls[b].vy = -balls[b].vy;

                        if (btype == BRICK_GIFT || (btype == BRICK_NORMAL && (rand() % 4) == 0)) {
                            spawn_gift(gifts, rx + 4, ry + 21, balls[b].last_hitter);
                        } else if (btype == BRICK_YELLOW) {
                            /* La brique jaune tire des missiles des deux cotes ! */
                            spawn_missile(missiles, rx - 10, ry + 28, 0);
                            spawn_missile(missiles, rx + rw, ry + 28, 1);
                        }
                        break;
                    }
                }

                /* Victoire si toutes les briques sont detruites avant 60s */
                if (bricks_left == 0) {
                    printf("\n=== WOAAH ! TOUTES LES BRIQUES DETRUITES ! (J1=%d pts | J2=%d pts) ===\n",
                           score_l, score_r);
                    init_fireworks(sparks, 40);
                    state = STATE_WOAAH;
                    state_frames = 240;
                    dirty_static = 1;
                    goto send_frame;
                }

                /* Sortie de balle -> -1 vie s'il n'y a plus d'autre balle en jeu */
                if (balls[b].x < 0.0f || balls[b].x + BALL_SIZE > SCREEN_W) {
                    int out_left = (balls[b].x < 0.0f);
                    balls[b].active = 0;

                    int any_left = 0;
                    for (int k = 0; k < MAX_BALLS; k++)
                        if (balls[k].active) any_left = 1;

                    if (!any_left) {
                        if (out_left) {
                            lives_l--;
                            printf("J1 rate la balle ! Vies : J1=%d | J2=%d\n", lives_l, lives_r);
                        } else {
                            lives_r--;
                            printf("J2 rate la balle ! Vies : J1=%d | J2=%d\n", lives_l, lives_r);
                        }
                        update_life_and_score_hud(sprites, lives_l, lives_r, score_l, score_r);
                        dirty_static = 1;

                        if (lives_l <= 0 || lives_r <= 0) {
                            printf("\n=== GAME OVER ! (J1=%d pts | J2=%d pts) ===\n", score_l, score_r);
                            state = STATE_GAMEOVER;
                            state_frames = 240;
                            goto send_frame;
                        }
                        spawn_single_ball(balls, out_left ? 1 : -1);
                        pause_frames = 40;
                    }
                }
            }

            /* Cadeaux -> si attrape par un joueur, il lance 3 ballons ronds ! */
            for (int g = 0; g < MAX_GIFTS; g++) {
                if (!gifts[g].active)
                    continue;
                gifts[g].x += gifts[g].vx;
                gifts[g].y += gifts[g].vy;
                if (gifts[g].y < WALL_H || gifts[g].y + 20 > SCREEN_H - WALL_H)
                    gifts[g].vy = -gifts[g].vy;

                if (gifts[g].x <= PADDLE_L_X + PADDLE_W && gifts[g].x + 20 >= PADDLE_L_X &&
                    gifts[g].y + 20 >= py0 && gifts[g].y <= py0 + PADDLE_H) {
                    gifts[g].active = 0;
                    score_l += 20;
                    update_life_and_score_hud(sprites, lives_l, lives_r, score_l, score_r);
                    dirty_static = 1;
                    spawn_triple_balls(balls, 0, py0);
                    printf("CADEAU J1 -> 3 BALLONS LANCES ! (J1=%d pts)\n", score_l);
                } else if (gifts[g].x + 20 >= PADDLE_R_X && gifts[g].x <= PADDLE_R_X + PADDLE_W &&
                           gifts[g].y + 20 >= py1 && gifts[g].y <= py1 + PADDLE_H) {
                    gifts[g].active = 0;
                    score_r += 20;
                    update_life_and_score_hud(sprites, lives_l, lives_r, score_l, score_r);
                    dirty_static = 1;
                    spawn_triple_balls(balls, 1, py1);
                    printf("CADEAU J2 -> 3 BALLONS LANCES ! (J2=%d pts)\n", score_r);
                } else if (gifts[g].x < -24.0f || gifts[g].x > SCREEN_W + 24.0f) {
                    gifts[g].active = 0;
                }
            }

            /* Missiles des briques jaunes -> touche une raquette = -1 vie */
            for (int m = 0; m < MAX_MISSILES; m++) {
                if (!missiles[m].active)
                    continue;
                missiles[m].x += missiles[m].vx;

                if (missiles[m].x <= PADDLE_L_X + PADDLE_W && missiles[m].x + 24 >= PADDLE_L_X &&
                    missiles[m].y + 6 >= py0 && missiles[m].y <= py0 + PADDLE_H) {
                    missiles[m].active = 0;
                    lives_l--;
                    flash_l = 16;
                    update_life_and_score_hud(sprites, lives_l, lives_r, score_l, score_r);
                    dirty_static = 1;
                    printf("MISSILE sur J1 ! Vies : J1=%d | J2=%d\n", lives_l, lives_r);
                } else if (missiles[m].x + 24 >= PADDLE_R_X && missiles[m].x <= PADDLE_R_X + PADDLE_W &&
                           missiles[m].y + 6 >= py1 && missiles[m].y <= py1 + PADDLE_H) {
                    missiles[m].active = 0;
                    lives_r--;
                    flash_r = 16;
                    update_life_and_score_hud(sprites, lives_l, lives_r, score_l, score_r);
                    dirty_static = 1;
                    printf("MISSILE sur J2 ! Vies : J1=%d | J2=%d\n", lives_l, lives_r);
                } else if (missiles[m].x < -30.0f || missiles[m].x > SCREEN_W + 30.0f) {
                    missiles[m].active = 0;
                }

                if (lives_l <= 0 || lives_r <= 0) {
                    printf("\n=== GAME OVER (missile) ! (J1=%d pts | J2=%d pts) ===\n", score_l, score_r);
                    state = STATE_GAMEOVER;
                    state_frames = 240;
                    dirty_static = 1;
                    goto send_frame;
                }
            }
        }

        /* Remplissage des 15 sprites mobiles */
        for (int b = 0; b < MAX_BALLS; b++)
            set_round_ball(sprites, b, (int)(balls[b].x + 0.5f), (int)(balls[b].y + 0.5f),
                           balls[b].active, 0xFFE600);

        set_sprite(&sprites[SPR_PADDLE_L], PADDLE_L_X, py0, PADDLE_W, PADDLE_H,
                   flash_l ? 0xFF3B30 : 0xFFFFFF);
        set_sprite(&sprites[SPR_PADDLE_R], PADDLE_R_X, py1, PADDLE_W, PADDLE_H,
                   flash_r ? 0xFF3B30 : 0x00E5FF);

        uint32_t gift_col = ((frame / 6) % 2) ? 0xFF2D95 : 0xFFD60A;
        for (int g = 0; g < MAX_GIFTS; g++) {
            set_sprite(&sprites[SPR_GIFT0 + g],
                       (int)gifts[g].x, (int)gifts[g].y,
                       gifts[g].active ? 20 : 0, 20, gift_col);
        }
        for (int m = 0; m < MAX_MISSILES; m++) {
            set_sprite(&sprites[SPR_MISSILE0 + m],
                       (int)missiles[m].x, (int)missiles[m].y,
                       missiles[m].active ? 24 : 0, 6, 0xFF3B00);
        }

        int tw = (timer_frames * 400) / MATCH_FRAMES;
        if (timer_frames > 0 && tw < 2) tw = 2;
        uint32_t tcol = (timer_frames > 1200) ? 0x30D158 :
                        ((timer_frames > 600) ? 0xFF9F0A : (((frame / 8) % 2) ? 0xFF3B30 : 0xFFFFFF));
        set_sprite(&sprites[SPR_TIMER_BAR], SCREEN_W / 2 - tw / 2, 16, tw, 10, tcol);

send_frame:
        if (dirty_static) {
            pwrite(game_fd, sprites, sizeof(sprites), 0);
            dirty_static = 0;
        } else {
            pwrite(game_fd, sprites, 15 * sizeof(sprite_hw_t), 0);
        }
        uint32_t commit = 1;
        pwrite(game_fd, &commit, sizeof(commit), REG_COMMIT);
    }

    printf("\nFin du jeu : J1=%d pts (%d vies) | J2=%d pts (%d vies) | frames=%u | manquees=%u\n",
           score_l, lives_l, score_r, lives_r, frame, missed);

    close(enc1_fd);
    close(enc0_fd);
    close(game_fd);
    return EXIT_SUCCESS;
}
