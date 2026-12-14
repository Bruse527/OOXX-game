/*
 * NUC140 學習板 — 圈圈叉叉 
 * 開發環境：Keil uVision4 + NUC100SeriesBSP_CMSIS_v1.05.003 + NUC1xx-LB_002
 *
 * 配置：
 *   Keypad 3x3 (GPA0~5)       : 1~9 代表棋盤九格
 *   LCD 128x64 (SPI3)         : Framebuffer 全繪圖模式 (大井字棋盤 + 勝利劃線)
 *   7-Segment (GPE0~7, GPC4~7): Timer0 中斷自動掃描
 *   Buzzer (GPB11)            : GPIO 輸出方波產生音高（Low = 響）
 *   RGB LED (GPA12~14)        : 綠=玩家 / 藍=思考 / 紅=失敗 / 旋轉=獲勝
 *   LED C12~C15 (GPC12~15)    : 玩家連勝紀錄指示燈 (0~4 連勝)
 *   SW_INT 按鈕 (GPB15 / EINT1): 隨時按下回到開機選單
 *
 * 密技輸入 (Cheat Mode) 修復版：
 *   ★ 僅在單人模式 (VS robot) 且「輪到玩家回合」有效！
 *   ★ 操作方式：
 *      1. 按住九宮格「5 號鍵（中央）」約 1.5 秒不放，聽到提示音且右側出現 [CODE]
 *      2. 接著依序按下：5 -> 5 -> 2 -> 8 -> 4 -> 6 (密技：中中上下左右)
 *      3. 成功會響起雙頻高音並顯示 *CHEAT*，此時隨便按任一格直接保證三連線獲勝！
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "NUC1xx.h"
#include "Driver\DrvSYS.h"
#include "Driver\DrvGPIO.h"
#include "Driver\DrvTIMER.h"
#include "LCD_Driver.h"
#include "Seven_Segment.h"

extern void SetPACA(unsigned char PA, unsigned char CA);
extern void WriteData(unsigned char data);

#define EMPTY 0
#define USER  1    /* P1 / 玩家 (X) */
#define robot 2    /* P2 / 電腦 (O) */

#define MODE_PVE 1 /* VS robot (單人模式) */
#define MODE_PVP 2 /* 雙人模式(同一台機器) */

#define LEVEL_EASY   1
#define LEVEL_NORMAL 2
#define LEVEL_HARD   3

#define TURN_TIME_SEC 10
#define TIMER_HZ      400

#define KEY_TIMEOUT 0xFE
#define KEY_MENU    0xFF

#define MOVE_OK      0
#define MOVE_TIMEOUT 1
#define MOVE_MENU    2

/* ---------------- 全域狀態 ---------------- */
static uint8_t gameMode = MODE_PVE;
static uint8_t board[9];
static uint8_t robotScore  = 0;
static uint8_t userScore = 0;
static uint8_t winStreak = 0;

static volatile uint8_t segDigit[4] = {0, 0, 0, 0};
static volatile uint8_t segIdx = 0;
static uint32_t seedCnt = 0;
static uint8_t  cheatActive = 0; /* 密技啟動旗標 (僅 PvE 有效) */
static uint8_t  aiLevel = LEVEL_NORMAL;
static uint8_t  soundEnabled = 1;

static volatile uint16_t tickCount    = 0;
static volatile uint8_t  timeLeft     = 0;
static volatile uint8_t  timerRunning = 0;
static volatile uint8_t  menuRequest  = 0;

static const uint8_t LINES[8][3] = {
    {0,1,2},{3,4,5},{6,7,8},
    {0,3,6},{1,4,7},{2,5,8},
    {0,4,8},{2,4,6}
};

/* ---------------- 5x7 ASCII 字型表 ---------------- */
static const uint8_t FONT5x7[][5] = {
    [' '] = {0x00, 0x00, 0x00, 0x00, 0x00},
    ['!'] = {0x00, 0x00, 0x5F, 0x00, 0x00},
    ['('] = {0x00, 0x1C, 0x22, 0x41, 0x00},
    [')'] = {0x00, 0x41, 0x22, 0x1C, 0x00},
    ['*'] = {0x14, 0x08, 0x3E, 0x08, 0x14},
    [':'] = {0x00, 0x36, 0x36, 0x00, 0x00},
    ['-'] = {0x08, 0x08, 0x08, 0x08, 0x08},
    ['/'] = {0x20, 0x10, 0x08, 0x04, 0x02},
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
    ['F'] = {0x7F, 0x09, 0x09, 0x09, 0x01},
    ['G'] = {0x3E, 0x41, 0x49, 0x49, 0x7A},
    ['H'] = {0x7F, 0x08, 0x08, 0x08, 0x7F},
    ['I'] = {0x00, 0x41, 0x7F, 0x41, 0x00},
    ['J'] = {0x20, 0x40, 0x41, 0x3F, 0x01},
    ['K'] = {0x7F, 0x08, 0x14, 0x22, 0x41},
    ['L'] = {0x7F, 0x40, 0x40, 0x40, 0x40},
    ['M'] = {0x7F, 0x02, 0x0C, 0x02, 0x7F},
    ['N'] = {0x7F, 0x04, 0x08, 0x10, 0x7F},
    ['O'] = {0x3E, 0x41, 0x41, 0x41, 0x3E},
    ['P'] = {0x7F, 0x09, 0x09, 0x09, 0x06},
    ['Q'] = {0x3E, 0x41, 0x51, 0x21, 0x5E},
    ['R'] = {0x7F, 0x09, 0x19, 0x29, 0x46},
    ['S'] = {0x46, 0x49, 0x49, 0x49, 0x31},
    ['T'] = {0x01, 0x01, 0x7F, 0x01, 0x01},
    ['U'] = {0x3F, 0x40, 0x40, 0x40, 0x3F},
    ['V'] = {0x1F, 0x20, 0x40, 0x20, 0x1F},
    ['W'] = {0x7F, 0x20, 0x18, 0x20, 0x7F},
    ['X'] = {0x63, 0x14, 0x08, 0x14, 0x63},
    ['Y'] = {0x07, 0x08, 0x70, 0x08, 0x07},
    ['Z'] = {0x61, 0x51, 0x49, 0x45, 0x43},
    ['['] = {0x00, 0x7F, 0x41, 0x41, 0x00},
    [']'] = {0x00, 0x41, 0x41, 0x7F, 0x00}
};
#define FONT_COUNT (sizeof(FONT5x7) / sizeof(FONT5x7[0]))

static void delay_us(uint32_t us)
{
    while (us > 300000) {
        DrvSYS_Delay(300000);
        us -= 300000;
    }
    if (us > 0) DrvSYS_Delay(us);
}

/* ---------------- 點陣 LCD 緩衝區 (128x64) ---------------- */
static uint8_t fb[8][128];

static void fb_clear(void) { memset(fb, 0x00, sizeof(fb)); }

static void fb_update(void)
{
    int page, x;
    for (page = 0; page < 8; page++) {
        SetPACA((unsigned char)page, 2);
        for (x = 127; x >= 0; x--) WriteData(fb[page][x]);
    }
}

static void fb_set_pixel(int x, int y, uint8_t color)
{
    /* 嚴格邊界保護：y 絕不能小於 0 或大於等於 64 */
    if (x < 0 || x >= 128 || y < 0 || y >= 64) return;
    
    if (color) {
        fb[y >> 3][x] |=  (uint8_t)(1 << (y & 7));
    } else {
        fb[y >> 3][x] &= (uint8_t)~(1 << (y & 7));
    }
}

static void fb_clear_rect(int x, int y, int w, int h)
{
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++)
            fb_set_pixel(i, j, 0);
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
    /* 如果是偏水平線或對角線，往上下加粗 1 像素 */
    if (abs(x1 - x0) >= abs(y1 - y0)) {
        fb_draw_line(x0, y0 - 1, x1, y1 - 1, color);
        fb_draw_line(x0, y0 + 1, x1, y1 + 1, color);
    } else { /* 偏垂直線，往左右加粗 1 像素 */
        fb_draw_line(x0 - 1, y0, x1 - 1, y1, color);
        fb_draw_line(x0 + 1, y0, x1 + 1, y1, color);
    }
}

static void fb_draw_char(int x, int y, char ch)
{
    uint8_t c = (uint8_t)ch;
    int i, j;
    if (c >= 'a' && c <= 'z') c = (uint8_t)(c - 'a' + 'A');
    if (c >= FONT_COUNT) return;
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
 * 七段顯示器：Timer0 中斷
 * ============================================================ */
static void Timer0_Tick(uint32_t data)
{
    (void)data;
    close_seven_segment();
    show_seven_segment(segIdx, segDigit[segIdx]);
    segIdx = (segIdx + 1) & 0x03;

    if (timerRunning) {
        if (++tickCount >= TIMER_HZ) {
            tickCount = 0;
            if (timeLeft > 0) timeLeft--;
        }
    }
}

void EINT1Callback(void) { menuRequest = 1; }

static void Init_MenuButton(void)
{
    DrvGPIO_Open(E_GPB, 15, E_IO_INPUT);
    DrvGPIO_EnableEINT1(E_IO_FALLING, E_MODE_EDGE, EINT1Callback);
}

static void start_turn_timer(void)
{
    timerRunning = 0;
    tickCount    = 0;
    timeLeft     = TURN_TIME_SEC;
    timerRunning = 1;
}

static void stop_turn_timer(void) { timerRunning = 0; }

static void Init_Timer0(void)
{
    DrvTIMER_Init();
    DrvTIMER_Open(E_TMR0, TIMER_HZ, E_PERIODIC_MODE);
    DrvTIMER_SetTimerEvent(E_TMR0, 1, Timer0_Tick, 0);
    DrvTIMER_EnableInt(E_TMR0);
    DrvTIMER_Start(E_TMR0);
}

static void update_score(void)
{
    segDigit[3] = robotScore  / 10;
    segDigit[2] = robotScore  % 10;
    segDigit[1] = userScore / 10;
    segDigit[0] = userScore % 10;
}

/* ============================================================
 * 蜂鳴器 (GPB11)
 * ============================================================ */
static void buzzer_init(void)
{
    DrvGPIO_Open(E_GPB, 11, E_IO_OUTPUT);
    DrvGPIO_SetBit(E_GPB, 11);
}

static void play_tone(uint32_t freq, uint32_t ms)
{
    uint32_t half, cycles, i;
    if (!soundEnabled || freq == 0) {
        DrvGPIO_SetBit(E_GPB, 11);
        delay_us(ms * 1000);
        return;
    }
    half   = 500000UL / freq;
    cycles = freq * ms / 1000UL;
    for (i = 0; i < cycles; i++) {
        DrvGPIO_ClrBit(E_GPB, 11);
        DrvSYS_Delay(half);
        DrvGPIO_SetBit(E_GPB, 11);
        DrvSYS_Delay(half);
    }
    DrvGPIO_SetBit(E_GPB, 11);
}

/* ============================================================
 * RGB LED & GPC12~15 LED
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
 * Keypad 掃描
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

/* 單純讀一次按鍵（完全拿掉衝突的狀態機檢查） */
static uint8_t read_key_once(void)
{
    uint8_t k = ScanKey();
    if (k == 0) return 0;
    delay_us(20000);
    if (ScanKey() != k) return 0;
    while (ScanKey() != 0) delay_us(1000);
    delay_us(20000);
    return k;
}

static uint8_t get_key(void)
{
    uint8_t k;
    while (1) {
        if (menuRequest) return KEY_MENU;
        seedCnt++;
        k = read_key_once();
        if (k != 0) return k;
        delay_us(1000);
    }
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

static void draw_timer_text(uint8_t sec)
{
    char buf[8];
    buf[0] = 'T'; buf[1] = 'I'; buf[2] = 'M'; buf[3] = 'E'; buf[4] = ':';
    buf[5] = (char)('0' + sec / 10);
    buf[6] = (char)('0' + sec % 10);
    buf[7] = '\0';
    fb_clear_rect(66, 36, 62, 10);
    fb_draw_string(68, 38, buf);
}

static void show_status(const char *status)
{
    fb_clear_rect(66, 48, 62, 10);
    fb_draw_string(68, 50, status);
    fb_update();
}

static const char *level_label(void)
{
    if (aiLevel == LEVEL_EASY) return "CPU:EASY";
    if (aiLevel == LEVEL_HARD) return "CPU:HARD";
    return "CPU:NORM";
}

static void draw_board_gui(const char *status, int flashIdx)
{
    int i, cx, cy;
    char hint[2];
    fb_clear();

    fb_draw_line(21, 1, 21, 62, 1);
    fb_draw_line(42, 1, 42, 62, 1);
    fb_draw_line(1, 21, 62, 21, 1);
    fb_draw_line(1, 42, 62, 42, 1);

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

    if (gameMode == MODE_PVE) {
        fb_draw_string(68, 4, level_label());
        fb_draw_string(68, 16, "U:X C:O");
        if (cheatActive) {
            fb_draw_string(68, 28, "*CHEAT*");
        } else if (!soundEnabled) {
            fb_draw_string(68, 28, "*MUTE*");
        }
    } else {
        fb_draw_string(68, 4, "2-PLAYER");
        fb_draw_string(68, 16, "P1:X P2:O");
        if (!soundEnabled) {
            fb_draw_string(68, 28, "*MUTE*");
        }
    }

    if (timerRunning) draw_timer_text(timeLeft);

    fb_draw_string(68, 50, status);
    fb_update();
}

/* 讀取玩家按鍵，若按住 5 號鍵超過 1.5 秒則回傳 0xCC (觸發密技解鎖) */
static uint8_t read_key_with_longpress_5(void)
{
    uint8_t k = ScanKey();
    uint16_t hold = 0;
    if (k == 0) return 0;
    delay_us(20000);
    if (ScanKey() != k) return 0;

    /* 只有 5 號鍵支援長按進入密技模式 */
    if (k == 5 && gameMode == MODE_PVE) {
        while (ScanKey() == 5) {
            delay_us(10000); /* 10ms */
            hold++;
            if (hold >= 150) { /* 長按滿 1.5 秒 */
                while (ScanKey() != 0) delay_us(1000);
                delay_us(20000);
                return 0xCC; /* 長按 5 觸發 */
            }
        }
        delay_us(20000);
        return 5; /* 短按 5 號鍵放開，正常回傳 5 */
    }

    /* 其他按鍵等放開 */
    while (ScanKey() != 0) delay_us(1000);
    delay_us(20000);
    return k;
}

static uint8_t get_key_timed(void)
{
    uint8_t k, shown = 0xFF;
    while (1) {
        if (menuRequest) return KEY_MENU;
        if (timeLeft != shown) {
            shown = timeLeft;
            draw_timer_text(shown);
            fb_update();
            if (shown > 0 && shown <= 3) play_tone(1800, 40);
        }
        if (shown == 0) return KEY_TIMEOUT;
        seedCnt++;
        k = read_key_with_longpress_5();
        if (k != 0) return k;
        delay_us(1000);
    }
}

static void draw_win_line(int lineIdx)
{
    int x0, y0, x1, y1;

    if (lineIdx == 0) { x0 = 3;  y0 = 10; x1 = 60; y1 = 10; } /* 橫 1 */
    else if (lineIdx == 1) { x0 = 3;  y0 = 31; x1 = 60; y1 = 31; } /* 橫 2 */
    else if (lineIdx == 2) { x0 = 3;  y0 = 52; x1 = 60; y1 = 52; } /* 橫 3 */
    else if (lineIdx == 3) { x0 = 10; y0 = 3;  x1 = 10; y1 = 60; } /* 直 1 */
    else if (lineIdx == 4) { x0 = 31; y0 = 3;  x1 = 31; y1 = 60; } /* 直 2 */
    else if (lineIdx == 5) { x0 = 52; y0 = 3;  x1 = 52; y1 = 60; } /* 直 3 */
    else if (lineIdx == 6) { x0 = 5;  y0 = 5;  x1 = 57; y1 = 57; } /* 斜：左上到右下 (1-5-9) */
    else                   { x0 = 57; y0 = 5;  x1 = 5;  y1 = 57; } /* 斜：右上到左下 (3-5-7) */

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

static int robot_move_normal(void)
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

static int robot_move_easy(void)
{
    static const uint8_t all[9] = {0,1,2,3,4,5,6,7,8};
    int m;
    if ((m = find_winning_move(robot)) >= 0) return m;
    return random_empty(all, 9);
}

static const uint8_t SEARCH_ORDER[9] = {4, 0, 2, 6, 8, 1, 3, 5, 7};

static int minimax(uint8_t turn, int depth, int alpha, int beta)
{
    int n, i, score, best;

    if (get_winning_line(robot) >= 0) return 10 - depth;
    if (get_winning_line(USER)  >= 0) return depth - 10;
    if (board_full()) return 0;

    best = (turn == robot) ? -100 : 100;
    for (n = 0; n < 9; n++) {
        i = SEARCH_ORDER[n];
        if (board[i] != EMPTY) continue;
        board[i] = turn;
        score = minimax(turn == robot ? USER : robot, depth + 1, alpha, beta);
        board[i] = EMPTY;
        if (turn == robot) {
            if (score > best) best = score;
            if (best > alpha) alpha = best;
        } else {
            if (score < best) best = score;
            if (best < beta)  beta  = best;
        }
        if (alpha >= beta) break;
    }
    return best;
}

static int robot_move_hard(void)
{
    int n, i, score, best = -100, move = -1, ties = 0;
    for (n = 0; n < 9; n++) {
        i = SEARCH_ORDER[n];
        if (board[i] != EMPTY) continue;
        board[i] = robot;
        score = minimax(USER, 1, -100, 100);
        board[i] = EMPTY;
        if (score > best) {
            best = score; move = i; ties = 1;
        } else if (score == best) {
            ties++;
            if (rand() % ties == 0) move = i;
        }
    }
    return move;
}

static int robot_move(void)
{
    if (aiLevel == LEVEL_EASY) return robot_move_easy();
    if (aiLevel == LEVEL_HARD) return robot_move_hard();
    return robot_move_normal();
}

static void execute_cheat_win(int chosenCell)
{
    int i, j;
    int bestLine = -1;
    int minRobotCount = 99;

    board[chosenCell] = USER;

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

    board[LINES[bestLine][0]] = USER;
    board[LINES[bestLine][1]] = USER;
    board[LINES[bestLine][2]] = USER;
}

/* ============================================================
 * 專屬密技輸入通道 (長按 5 觸發，不干擾正常下棋與選單)
 * ============================================================ */
static void enter_cheat_input_mode(void)
{
    /* 密技後續序列：5 -> 5 -> 2 -> 8 -> 4 -> 6 (共 6 步) */
    static const uint8_t seq[6] = {5, 5, 2, 8, 4, 6};
    uint8_t step = 0;
    uint8_t k;

    stop_turn_timer();
    fb_clear_rect(66, 26, 62, 10);
    fb_draw_string(68, 28, "[CODE]");
    fb_update();
    play_tone(1500, 60);

    while (step < 6) {
        k = get_key();
        if (k == KEY_MENU) {
            menuRequest = 1;
            return;
        }
        if (k == seq[step]) {
            step++;
            play_tone(1800, 40);
        } else {
            /* 輸錯：逼逼兩聲退出 */
            play_tone(300, 150);
            draw_board_gui("YOUR TURN", -1);
            start_turn_timer();
            return;
        }
    }

    /* 成功解鎖 */
    cheatActive = 1;
    play_tone(1760, 80);
    play_tone(2349, 150);
    draw_board_gui("YOUR TURN", -1);
    start_turn_timer();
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
static void reset_scores(void)
{
    userScore = 0;
    robotScore = 0;
    winStreak = 0;
    update_score();
    update_streak_leds();
}

static void show_level_menu(void)
{
    uint8_t k;
    fb_clear();
    fb_draw_string(26, 2,  "SELECT LEVEL");
    fb_draw_string(14, 18, "1: EASY");
    fb_draw_string(14, 30, "2: NORMAL");
    fb_draw_string(14, 42, "3: HARD");
    fb_update();

    while (1) {
        k = get_key();
        if (k == KEY_MENU) { menuRequest = 0; continue; }
        if (k >= 1 && k <= 3) { aiLevel = k; break; }
        play_tone(200, 100);
    }
    play_tone(1200, 80);
}

static void draw_main_menu(void)
{
    char sndStr[18];
    fb_clear();
    fb_draw_string(32, 2,  "TIC-TAC-TOE");
    fb_draw_string(14, 14, "1: VS CPU");
    fb_draw_string(14, 25, "2: 2-PLAYER");
    fb_draw_string(14, 36, "3: RESET SCORE");
    
    sprintf(sndStr, "4: SOUND: %s", soundEnabled ? "ON" : "OFF");
    fb_draw_string(14, 47, sndStr);
    
    fb_draw_string(14, 57, "SELECT (1-4)");
    fb_update();
}

static void show_menu(void)
{
    uint8_t k;

    stop_turn_timer();
    rgb_set(RGB_OFF);
    delay_us(200000);
    menuRequest = 0;
    draw_main_menu();

    while (1) {
        k = get_key();
        if (k == KEY_MENU) { menuRequest = 0; continue; }
        if (k == 1) { gameMode = MODE_PVE; show_level_menu(); break; }
        if (k == 2) { gameMode = MODE_PVP; break; }
        if (k == 3) {
            reset_scores();
            play_tone(1047, 80); play_tone(784, 120);
            continue;
        }
        if (k == 4) {
            soundEnabled = !soundEnabled;
            if (soundEnabled) {
                play_tone(1200, 80);
            }
            draw_main_menu();
            continue;
        }
        play_tone(200, 100);
    }
    cheatActive = 0;
    menuRequest = 0;
    play_tone(1200, 80);
}

/* 玩家（P1 或 P2）下一步 */
static uint8_t human_turn(uint8_t who)
{
    uint8_t k;

    start_turn_timer();
    draw_timer_text(timeLeft);
    fb_update();

    while (1) {
        k = get_key_timed();
        if (k == KEY_MENU || k == KEY_TIMEOUT) break;

        /* 觸發進入密技輸入通道 (長按 5 號鍵) */
        if (k == 0xCC) {
            enter_cheat_input_mode();
            continue; /* 解鎖完繼續等玩家正常按鍵落子 */
        }

        if (k >= 1 && k <= 9) {
            /* 密技啟動狀態：玩家隨便點哪一格直接必勝 */
            if (who == USER && gameMode == MODE_PVE && cheatActive) {
                execute_cheat_win(k - 1);
                cheatActive = 0;
                break;
            }
            if (board[k - 1] == EMPTY) {
                board[k - 1] = who;
                break;
            }
        }
        play_tone(220, 100);
    }
    stop_turn_timer();

    if (k == KEY_MENU) return MOVE_MENU;
    if (k == KEY_TIMEOUT) {
        draw_board_gui("TIME UP!", -1);
        play_tone(330, 150);
        play_tone(220, 300);
        delay_us(500000);
        return MOVE_TIMEOUT;
    }
    play_tone(who == USER ? 1500 : 1000, 30);
    return MOVE_OK;
}

/* ============================================================
 * 單局流程
 * ============================================================ */
static void play_round(int userFirst)
{
    uint8_t turn = userFirst ? USER : robot;
    int m, winLine;

    memset(board, EMPTY, sizeof(board));

    while (1) {
        if (turn == USER) {
            rgb_set(RGB_GREEN);
            draw_board_gui(gameMode == MODE_PVE ? "YOUR TURN" : "P1 TURN", -1);
            if (human_turn(USER) == MOVE_MENU) return;

        } else {
            if (gameMode == MODE_PVE) {
                rgb_set(RGB_BLUE);
                draw_board_gui("THINKING", -1);
                delay_us(400000);

                m = robot_move();
                if (m >= 0 && m < 9) {
                    board[m] = robot;

                    play_tone(900, 40);

                    draw_board_gui("CPU MOVED", m);
                    delay_us(120000);
                    draw_board_gui("CPU MOVED", -1);
                    delay_us(120000);
                    draw_board_gui("CPU MOVED", m);
                    delay_us(120000);
                    draw_board_gui("CPU MOVED", -1);
                }
            } else {
                rgb_set(RGB_BLUE);
                draw_board_gui("P2 TURN", -1);
                if (human_turn(robot) == MOVE_MENU) return;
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

            delay_us(1000000);

            if (winStreak == 4) {
                play_tone(1047, 100); play_tone(1319, 100);
                play_tone(1568, 100); play_tone(2093, 300);
            }

            win_celebration();
            show_status("PRESS KEY");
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
            delay_us(800000);
            play_tone(330, 250);
            play_tone(262, 500);

            show_status("PRESS KEY");
            break;
        }

        if (board_full()) {
            draw_board_gui("DRAW", -1);
            rgb_set(RGB_OFF);
            delay_us(800000);
            show_status("PRESS KEY");
            break;
        }

        turn = (turn == USER) ? robot : USER;
    }

    get_key();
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

    /* 七段顯示器：段 GPE0~7、位 GPC4~7 */
    for (i = 0; i < 8; i++) DrvGPIO_Open(E_GPE, i, E_IO_OUTPUT);
    for (i = 4; i < 8; i++) DrvGPIO_Open(E_GPC, i, E_IO_OUTPUT);
    close_seven_segment();

    /* 連勝 LED (GPC12~15) */
    for (i = 12; i <= 15; i++) {
        DrvGPIO_Open(E_GPC, i, E_IO_OUTPUT);
        DrvGPIO_SetBit(E_GPC, i);
    }

    /* 3. 啟動 Timer0 中斷與 SW_INT 按鈕中斷 */
    Init_Timer0();
    Init_MenuButton();
    update_score();
    update_streak_leds();

    /* 4. 主迴圈 */
    while (1) {
        show_menu();
        srand(seedCnt);
        while (!menuRequest) {
            play_round(userFirst);
            userFirst = !userFirst;
        }
    }
}