/*
 * NUC140 學習板 — 圈圈叉叉 
 * 開發環境：Keil uVision4 + NUC100SeriesBSP_CMSIS_v1.05.003 + NUC1xx-LB_002
 *
 * 配置：
 *   Keypad 3x3 (GPA0~5)       : 1~9 代表棋盤九格
 *   LCD 128x64 (SPI3)         : Framebuffer 全繪圖模式 (大井字棋盤 + 勝利劃線)
 *   7-Segment (GPE0~7, GPC4~7): Timer0 中斷自動掃描
 *   Buzzer (GPB11 / PWM4)     : 硬體 PWM 驅動無雜音音效
 *   RGB LED (GPA12~14)        : 綠=玩家 / 藍=思考 / 紅=失敗 / 旋轉=獲勝
 *   LED C12~C15 (GPC12~15)    : 玩家連勝紀錄指示燈 (0~4 連勝)
 *
 * 密技輸入 (Cheat Mode)       :  只有 VS robot (單人模式() 模式有效
 *                               九宮格中間 3 次 + 上下左右 (5 -> 5 -> 5 -> 2 -> 8 -> 4 -> 6)
 *                               啟動後玩家隨便按哪格，都必定直接達成三連線獲勝！
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "NUC1xx.h"
#include "Driver\DrvSYS.h"
#include "Driver\DrvGPIO.h"
#include "Driver\DrvPWM.h"
#include "Driver\DrvTIMER.h"
#include "LCD_Driver.h"
#include "Seven_Segment.h"

#define EMPTY 0
#define USER  1    /* P1 / 玩家 (X) */
#define robot   2    /* P2 / 電腦 (O) */

#define MODE_PVE 1 /* VS robot (單人模式) */
#define MODE_PVP 2 /* 雙人模式(同一台機器) */

/* ---------------- 全域狀態 ---------------- */
static uint8_t gameMode = MODE_PVE;
static uint8_t board[9];
static uint8_t robotScore  = 0;  /* PvE: robot / PvP: Player 2 */
static uint8_t userScore = 0;  /* Player 1 */
static uint8_t winStreak = 0;  /* 玩家連勝紀錄 (最多 4) */

static volatile uint8_t segDigit[4] = {0, 0, 0, 0}; /* [3]=左 ... [0]=右 */
static volatile uint8_t segIdx = 0;
static uint32_t seedCnt = 0;
static uint8_t  cheatActive = 0; /* 密技啟動旗標 (僅 PvE 有效) */

static const uint8_t LINES[8][3] = {
    {0,1,2},{3,4,5},{6,7,8},  /* 橫 */
    {0,3,6},{1,4,7},{2,5,8},  /* 直 */
    {0,4,8},{2,4,6}           /* 斜 */
};

/* ---------------- 5x7 ASCII 字型表 ---------------- */
static const uint8_t FONT5x7[][5] = {
    [' '] = {0x00, 0x00, 0x00, 0x00, 0x00},
    ['!'] = {0x00, 0x00, 0x5F, 0x00, 0x00},
    ['*'] = {0x14, 0x08, 0x3E, 0x08, 0x14},
    [':'] = {0x00, 0x36, 0x36, 0x00, 0x00},
    ['-'] = {0x08, 0x08, 0x08, 0x08, 0x08},
    ['0'] = {0x3E, 0x51, 0x49, 0x45, 0x3E},
    ['1'] = {0x00, 0x42, 0x7F, 0x40, 0x00},
    ['2'] = {0x42, 0x61, 0x51, 0x49, 0x46},
    ['3'] = {0x21, 0x41, 0x45, 0x4B, 0x31},
    ['4'] = {0x18, 0x14, 0x12, 0x7F, 0x10},
    ['5'] = {0x27, 0x45, 0x45, 0x45, 0x39},
    ['6'] = {0x3C, 0x4A, 0x49, 0x49, 0x30},
    ['7'] = {0x01, 0x71, 0x09, 0x05, 0x03},
    ['8'] = {0x36, 0x49, 0x49, 0x49, 0x36},
    ['9'] = {0x06, 0x49, 0x49, 0x29, 0x1E},
    ['A'] = {0x7E, 0x11, 0x11, 0x11, 0x7E},
    ['B'] = {0x7F, 0x49, 0x49, 0x49, 0x36},
    ['C'] = {0x3E, 0x41, 0x41, 0x41, 0x22},
    ['D'] = {0x7F, 0x41, 0x41, 0x22, 0x1C},
    ['E'] = {0x7F, 0x49, 0x49, 0x49, 0x41},
    ['G'] = {0x3E, 0x41, 0x49, 0x49, 0x7A},
    ['H'] = {0x7F, 0x08, 0x08, 0x08, 0x7F},
    ['I'] = {0x00, 0x41, 0x7F, 0x41, 0x00},
    ['K'] = {0x7F, 0x08, 0x14, 0x22, 0x41},
    ['L'] = {0x7F, 0x40, 0x40, 0x40, 0x40},
    ['M'] = {0x7F, 0x02, 0x0C, 0x02, 0x7F},
    ['N'] = {0x7F, 0x04, 0x08, 0x10, 0x7F},
    ['O'] = {0x3E, 0x41, 0x41, 0x41, 0x3E},
    ['P'] = {0x7F, 0x09, 0x09, 0x09, 0x06},
    ['R'] = {0x7F, 0x09, 0x19, 0x29, 0x46},
    ['S'] = {0x46, 0x49, 0x49, 0x49, 0x31},
    ['T'] = {0x01, 0x01, 0x7F, 0x01, 0x01},
    ['U'] = {0x3F, 0x40, 0x40, 0x40, 0x3F},
    ['V'] = {0x1F, 0x20, 0x40, 0x20, 0x1F},
    ['W'] = {0x7F, 0x20, 0x18, 0x20, 0x7F},
    ['X'] = {0x63, 0x14, 0x08, 0x14, 0x63},
    ['Y'] = {0x07, 0x08, 0x70, 0x08, 0x07}
};

/* ---------------- 點陣 LCD 緩衝區 (128x64) ---------------- */
static uint8_t fb[8][128];

static void fb_clear(void)
{
    memset(fb, 0x00, sizeof(fb));
}

static void fb_update(void)
{
    draw_LCD((unsigned char *)fb);
}

static void fb_set_pixel(int x, int y, uint8_t color)
{
    if (x < 0 || x >= 128 || y < 0 || y >= 64) return;
    if (color) fb[y >> 3][x] |=  (1 << (y & 7));
    else       fb[y >> 3][x] &= ~(1 << (y & 7));
}

static void fb_draw_line(int x0, int y0, int x1, int y1, uint8_t color)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, e2;
    while (1) {
        fb_set_pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void fb_draw_thick_line(int x0, int y0, int x1, int y1, uint8_t color)
{
    fb_draw_line(x0, y0, x1, y1, color);
    fb_draw_line(x0 + 1, y0, x1 + 1, y1, color);
    fb_draw_line(x0, y0 + 1, x1, y0 + 1, color);
}

static void fb_draw_char(int x, int y, char ch)
{
    uint8_t c = (uint8_t)ch;
    int i, j;
    if (c > 127) return;
    for (i = 0; i < 5; i++) {
        uint8_t line = FONT5x7[c][i];
        for (j = 0; j < 7; j++) {
            if (line & (1 << j)) fb_set_pixel(x + i, y + j, 1);
        }
    }
}

static void fb_draw_string(int x, int y, const char *str)
{
    while (*str) {
        fb_draw_char(x, y, *str);
        x += 6;
        str++;
    }
}

static void draw_big_x(int cx, int cy)
{
    int i;
    for (i = -7; i <= 7; i++) {
        fb_set_pixel(cx + i, cy + i, 1);
        fb_set_pixel(cx + i + 1, cy + i, 1);
        fb_set_pixel(cx + i, cy - i, 1);
        fb_set_pixel(cx + i + 1, cy - i, 1);
    }
}

static void draw_big_o(int cx, int cy)
{
    int x = 0, y = 7, d = 3 - (2 * 7);
    while (x <= y) {
        fb_set_pixel(cx + x, cy + y, 1); fb_set_pixel(cx - x, cy + y, 1);
        fb_set_pixel(cx + x, cy - y, 1); fb_set_pixel(cx - x, cy - y, 1);
        fb_set_pixel(cx + y, cy + x, 1); fb_set_pixel(cx - y, cy + x, 1);
        fb_set_pixel(cx + y, cy - x, 1); fb_set_pixel(cx - y, cy - x, 1);
        if (d < 0) d += (4 * x) + 6;
        else { d += 4 * (x - y) + 10; y--; }
        x++;
    }
}

/* ============================================================
 * 七段顯示器：Timer0 中斷驅動（2.5ms 自動掃描）
 * ============================================================ */
void TMR0_IRQHandler(void)
{
    TIMER0->TISR.TIF = 1;
    close_seven_segment();
    show_seven_segment(segIdx, segDigit[segIdx]);
    segIdx = (segIdx + 1) & 0x03;
}

static void Init_Timer0(void)
{
    DrvTIMER_Init();
    DrvTIMER_Open(E_TMR0, 400, E_PERIODIC_MODE);
    DrvTIMER_EnableInt(E_TMR0);
    DrvTIMER_Start(E_TMR0);
}

static void update_score(void)
{
    segDigit[3] = robotScore  / 10;      /* 左：P2 / robot 十位 */
    segDigit[2] = robotScore  % 10;      /*     個位 */
    segDigit[1] = userScore / 10;      /* 右：P1 / 玩家 十位 */
    segDigit[0] = userScore % 10;      /*     個位 */
}

/* ============================================================
 * 蜂鳴器：硬體 PWM4 驅動 (GPB11)
 * ============================================================ */
static void buzzer_init(void)
{
    DrvPWM_Open();
    DrvGPIO_InitFunction(E_FUNC_PWM4);
    DrvPWM_SetTimerCounter(E_PWM0, 0);
}

static void play_tone(uint32_t freq, uint32_t ms)
{
    if (freq == 0) {
        DrvPWM_Disable(E_PWM4);
        DrvSYS_Delay(ms * 1000);
        return;
    }
    DrvPWM_SetTimerClk(E_PWM4, 1);
    DrvPWM_SetTimerFreq(E_PWM4, freq);
    DrvPWM_SetTimerDuty(E_PWM4, 50);
    DrvPWM_Enable(E_PWM4);
    DrvSYS_Delay(ms * 1000);
    DrvPWM_Disable(E_PWM4);
}

/* ============================================================
 * RGB LED (GPA12~14) & GPC12~15 LED
 * ============================================================ */
typedef enum { RGB_OFF, RGB_GREEN, RGB_BLUE, RGB_RED } RGB_COLOR;

static void rgb_set(RGB_COLOR c)
{
    DrvGPIO_SetBit(E_GPA, 12);
    DrvGPIO_SetBit(E_GPA, 13);
    DrvGPIO_SetBit(E_GPA, 14);

    if (c == RGB_GREEN) DrvGPIO_ClrBit(E_GPA, 13);
    else if (c == RGB_BLUE)  DrvGPIO_ClrBit(E_GPA, 12);
    else if (c == RGB_RED)   DrvGPIO_ClrBit(E_GPA, 14);
}

static void update_streak_leds(void)
{
    uint8_t i;
    for (i = 0; i < 4; i++) {
        if (i < winStreak) DrvGPIO_ClrBit(E_GPC, 12 + i);
        else              DrvGPIO_SetBit(E_GPC, 12 + i);
    }
}

/* ============================================================
 * Keypad 掃描與密技辨識
 * ============================================================ */
static void OpenKeyPad(void)
{
    uint8_t i;
    for (i = 0; i < 6; i++) DrvGPIO_Open(E_GPA, i, E_IO_QUASI);
}

static uint8_t ScanKey(void)
{
    const uint8_t act[3] = {0x3b, 0x3d, 0x3e};
    uint8_t i, pin, temp;
    for (i = 0; i < 3; i++) {
        temp = act[i];
        for (pin = 0; pin < 6; pin++) {
            if (temp & 0x01) DrvGPIO_SetBit(E_GPA, pin);
            else DrvGPIO_ClrBit(E_GPA, pin);
            temp >>= 1;
        }
        if (DrvGPIO_GetBit(E_GPA, 3) == 0) return (uint8_t)(i + 1);
        if (DrvGPIO_GetBit(E_GPA, 4) == 0) return (uint8_t)(i + 4);
        if (DrvGPIO_GetBit(E_GPA, 5) == 0) return (uint8_t)(i + 7);
    }
    return 0;
}

/* 密技檢查狀態機：5 -> 5 -> 5 -> 2 -> 8 -> 4 -> 6 (只在 MODE_PVE 有效) */
static void check_cheat_sequence(uint8_t k)
{
    static const uint8_t seq[7] = {5, 5, 5, 2, 8, 4, 6};
    static uint8_t seqIdx = 0;

    /* 雙人對戰模式完全忽略密技，保持公平 */
    if (gameMode != MODE_PVE) {
        seqIdx = 0;
        return;
    }

    if (k == seq[seqIdx]) {
        seqIdx++;
        if (seqIdx == 7) {
            cheatActive = 1;
            seqIdx = 0;
            play_tone(1760, 80);
            play_tone(2349, 120);
        }
    } else {
        seqIdx = (k == seq[0]) ? 1 : 0;
    }
}

static uint8_t get_key(void)
{
    uint8_t k;
    while (1) {
        seedCnt++;
        k = ScanKey();
        if (k != 0) {
            DrvSYS_Delay(20000);
            if (ScanKey() == k) break;
        }
        DrvSYS_Delay(1000);
    }
    while (ScanKey() != 0) DrvSYS_Delay(1000);
    DrvSYS_Delay(20000);

    check_cheat_sequence(k);
    return k;
}

/* ============================================================
 * 遊戲盤面圖形繪製
 * ============================================================ */
static void get_cell_center(int idx, int *cx, int *cy)
{
    int col = idx % 3;
    int row = idx / 3;
    *cx = 10 + col * 21;
    *cy = 10 + row * 21;
}

static void draw_board_gui(const char *status, int flashIdx)
{
    int i, cx, cy;
    char hint[2];
    fb_clear();

    /* 井字框 */
    fb_draw_line(21, 1, 21, 62, 1);
    fb_draw_line(42, 1, 42, 62, 1);
    fb_draw_line(1, 21, 62, 21, 1);
    fb_draw_line(1, 42, 62, 42, 1);

    /* 繪製 9 格 */
    for (i = 0; i < 9; i++) {
        if (i == flashIdx) continue;
        get_cell_center(i, &cx, &cy);

        if (board[i] == USER) {
            draw_big_x(cx, cy);
        } else if (board[i] == robot) {
            draw_big_o(cx, cy);
        } else {
            hint[0] = '1' + i;
            hint[1] = '\0';
            fb_draw_string(cx - 2, cy - 3, hint);
        }
    }

    /* 右側面板 */
    if (gameMode == MODE_PVE) {
        fb_draw_string(68, 4, "VS robot");
        fb_draw_string(68, 16, "U:X C:O");
        if (cheatActive) {
            fb_draw_string(68, 28, "*CHEAT*");
        }
    } else {
        fb_draw_string(68, 4, "2-PLAYER");
        fb_draw_string(68, 16, "P1:X P2:O");
    }

    fb_draw_string(68, 50, status);
    fb_update();
}

static void draw_win_line(int lineIdx)
{
    int x0, y0, x1, y1;
    get_cell_center(LINES[lineIdx][0], &x0, &y0);
    get_cell_center(LINES[lineIdx][2], &x1, &y1);

    if (lineIdx < 3)       { x0 = 3;  x1 = 60; }
    else if (lineIdx < 6)  { y0 = 3;  y1 = 60; }
    else if (lineIdx == 6) { x0 = 4;  y0 = 4;  x1 = 59; y1 = 59; }
    else                   { x0 = 59; y0 = 4;  x1 = 4;  y1 = 59; }

    fb_draw_thick_line(x0, y0, x1, y1, 1);
    fb_update();
}

/* ============================================================
 * 遊戲邏輯與 AI
 * ============================================================ */
static int get_winning_line(uint8_t who)
{
    int i;
    for (i = 0; i < 8; i++) {
        if (board[LINES[i][0]] == who &&
            board[LINES[i][1]] == who &&
            board[LINES[i][2]] == who) return i;
    }
    return -1;
}

static int board_full(void)
{
    int i;
    for (i = 0; i < 9; i++) if (board[i] == EMPTY) return 0;
    return 1;
}

static int find_winning_move(uint8_t who)
{
    int i, win;
    for (i = 0; i < 9; i++) {
        if (board[i] != EMPTY) continue;
        board[i] = who;
        win = (get_winning_line(who) >= 0);
        board[i] = EMPTY;
        if (win) return i;
    }
    return -1;
}

static int random_empty(const uint8_t *list, int n)
{
    int cand[9], c = 0, i;
    for (i = 0; i < n; i++) {
        if (board[list[i]] == EMPTY) cand[c++] = list[i];
    }
    if (c == 0) return -1;
    return cand[rand() % c];
}

static int robot_move(void)
{
    static const uint8_t corners[4] = {0, 2, 6, 8};
    static const uint8_t all[9]     = {0,1,2,3,4,5,6,7,8};
    int m;

    if ((m = find_winning_move(robot))  >= 0) return m;
    if ((m = find_winning_move(USER)) >= 0) return m;
    if (board[4] == EMPTY && (rand() % 4) != 0) return 4;
    if ((m = random_empty(corners, 4)) >= 0) return m;
    return random_empty(all, 9);
}

/* 密技必勝引擎：挑選包含 chosenCell 且破壞最小的線，自動強行補成三連線 */
static void execute_cheat_win(int chosenCell)
{
    int i, j;
    int bestLine = -1;
    int minRobotCount = 99;

    board[chosenCell] = USER;

    /* 尋找包含剛下格子中，被 robot(O) 佔據最少的一條線 */
    for (i = 0; i < 8; i++) {
        int containsChosen = 0;
        int robotCount = 0;
        for (j = 0; j < 3; j++) {
            if (LINES[i][j] == chosenCell) containsChosen = 1;
            if (board[LINES[i][j]] == robot) robotCount++;
        }
        if (containsChosen && robotCount < minRobotCount) {
            minRobotCount = robotCount;
            bestLine = i;
        }
    }

    if (bestLine == -1) bestLine = 0;

    /* 將該線全部強制設為 USER，確保此手必勝 */
    board[LINES[bestLine][0]] = USER;
    board[LINES[bestLine][1]] = USER;
    board[LINES[bestLine][2]] = USER;
}

/* ============================================================
 * 獲勝慶祝
 * ============================================================ */
static void win_celebration(void)
{
    static const uint32_t melody[][2] = {
        {523,120},{659,120},{784,120},{1047,250},{0,50},
        {784,120},{1047,400},{0,70},
        {880,120},{988,120},{1047,120},{1175,120},{1319,450}
    };
    const int N = sizeof(melody) / sizeof(melody[0]);
    int i;
    RGB_COLOR colors[3] = {RGB_RED, RGB_GREEN, RGB_BLUE};

    for (i = 0; i < N; i++) {
        rgb_set(colors[i % 3]);
        play_tone(melody[i][0], melody[i][1]);
    }
    rgb_set(RGB_GREEN);
}

/* ============================================================
 * 開機選單
 * ============================================================ */
static void show_menu(void)
{
    uint8_t k;
    fb_clear();
    fb_draw_string(20, 8,  "TIC-TAC-TOE");
    fb_draw_string(14, 24, "1: VS robot");
    fb_draw_string(14, 38, "2: 2-PLAYER");
    fb_draw_string(14, 52, "SELECT (1/2)");
    fb_update();

    while (1) {
        k = get_key();
        if (k == 1) { gameMode = MODE_PVE; break; }
        if (k == 2) { gameMode = MODE_PVP; break; }
        play_tone(200, 100);
    }
    cheatActive = 0; /* 切換模式重設密技 */
    play_tone(1200, 80);
}

/* ============================================================
 * 單局流程
 * ============================================================ */
static void play_round(int userFirst)
{
    uint8_t turn = userFirst ? USER : robot;
    uint8_t k;
    int m, winLine;

    memset(board, EMPTY, sizeof(board));

    while (1) {
        if (turn == USER) {
            rgb_set(RGB_GREEN);
            draw_board_gui(gameMode == MODE_PVE ? "YOUR TURN" : "P1 TURN", -1);

            while (1) {
                k = get_key();
                if (k >= 1 && k <= 9) {
                    /* 如果是 VS robot 模式且密技已啟動：直接亂按任一格都會自動獲勝！ */
                    if (gameMode == MODE_PVE && cheatActive) {
                        execute_cheat_win(k - 1);
                        cheatActive = 0; /* 密技生效後自動關閉 */
                        break;
                    }
                    /* 正常下棋：格子不能被佔用 */
                    if (board[k - 1] == EMPTY) {
                        board[k - 1] = USER;
                        break;
                    }
                }
                play_tone(220, 100); /* 佔用警告音 */
            }

            play_tone(1500, 30); /* 落子音效 */

        } else {
            /* robot 或 Player 2 回合 */
            if (gameMode == MODE_PVE) {
                rgb_set(RGB_BLUE);
                draw_board_gui("THINKING", -1);
                DrvSYS_Delay(400000);

                m = robot_move();
                if (m >= 0 && m < 9) {
                    board[m] = robot;

                    play_tone(900, 40); /* 電腦落子音效 */

                    /* 剛下的格子閃爍兩次提示 */
                    draw_board_gui("ROBOT MOVED", m);
                    DrvSYS_Delay(120000);
                    draw_board_gui("ROBOT MOVED", -1);
                    DrvSYS_Delay(120000);
                    draw_board_gui("ROBOT MOVED", m);
                    DrvSYS_Delay(120000);
                    draw_board_gui("ROBOT MOVED", -1);
                }
            } else {
                /* PvP 模式 P2 回合 (密技對 P2 完全無效) */
                rgb_set(RGB_BLUE);
                draw_board_gui("P2 TURN", -1);
                while (1) {
                    k = get_key();
                    if (k >= 1 && k <= 9 && board[k - 1] == EMPTY) break;
                    play_tone(220, 100);
                }
                board[k - 1] = robot; /* P2 也用 robot 代表 O */
                play_tone(1000, 30);
            }
        }

        /* 檢查獲勝者 */
        winLine = get_winning_line(USER);
        if (winLine >= 0) {
            draw_board_gui("WIN!", -1);
            draw_win_line(winLine);

            if (userScore < 99) userScore++;
            if (winStreak < 4)  winStreak++;
            update_score();
            update_streak_leds();

            DrvSYS_Delay(1000000);

            if (winStreak == 4) {
                play_tone(1047, 100); play_tone(1319, 100);
                play_tone(1568, 100); play_tone(2093, 300);
            }

            win_celebration();
            fb_draw_string(68, 50, "PRESS KEY");
            fb_update();
            break;
        }

        winLine = get_winning_line(robot);
        if (winLine >= 0) {
            draw_board_gui("LOSE!", -1);
            draw_win_line(winLine);

            if (robotScore < 99) robotScore++;
            winStreak = 0;
            update_score();
            update_streak_leds();

            rgb_set(RGB_RED);
            DrvSYS_Delay(800000);
            play_tone(330, 250);
            play_tone(262, 500);

            fb_draw_string(68, 50, "PRESS KEY");
            fb_update();
            break;
        }

        if (board_full()) {
            draw_board_gui("DRAW", -1);
            rgb_set(RGB_OFF);
            DrvSYS_Delay(800000);
            fb_draw_string(68, 50, "PRESS KEY");
            fb_update();
            break;
        }

        turn = (turn == USER) ? robot : USER;
    }

    get_key(); /* 按任意鍵開下一局 */
}

/* ============================================================
 * main
 * ============================================================ */
int main(void)
{
    int userFirst = 1;
    uint8_t i;

    /* 1. 系統時脈設定 (50MHz) */
    UNLOCKREG();
    DrvSYS_Open(50000000);
    LOCKREG();

    /* 2. 週邊初始化 */
    Initial_pannel();
    OpenKeyPad();
    buzzer_init();

    /* RGB LED (GPA12~14) */
    for (i = 12; i <= 14; i++) {
        DrvGPIO_Open(E_GPA, i, E_IO_OUTPUT);
        DrvGPIO_SetBit(E_GPA, i);
    }

    /* 連勝 LED (GPC12~15) */
    for (i = 12; i <= 15; i++) {
        DrvGPIO_Open(E_GPC, i, E_IO_OUTPUT);
        DrvGPIO_SetBit(E_GPC, i);
    }

    /* 3. 啟動 Timer0 中斷掃描七段顯示器 */
    Init_Timer0();
    update_score();
    update_streak_leds();

    /* 4. 顯示開機選單 */
    show_menu();
    srand(seedCnt);

    /* 5. 遊戲主迴圈 */
    while (1) {
        play_round(userFirst);
        userFirst = !userFirst;
    }
}