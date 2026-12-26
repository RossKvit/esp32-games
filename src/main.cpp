// =====================================================================
//  ESP32 ARCADE — меню + платформер (3 рівні) + змійка
//  Дисплей: SSD1306 128x64 I2C (SDA=21, SCL=22), адреса 0x3C
//  Кнопки:  UP=32, DOWN=33, LEFT=25, RIGHT=26 (на GND, INPUT_PULLUP)
//
//  Меню:      UP/DOWN — вибір, RIGHT — грати
//  У грі:     затисни LEFT+RIGHT на 1 секунду — вихід у меню
//  Після гри: UP/RIGHT — ще раз, DOWN/LEFT — у меню
// =====================================================================
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Preferences.h>

// ================== Дисплей ==================
#define SCREEN_W 128
#define SCREEN_H 64
const int HUD_H = 16;   // верхні 16 рядків — жовта зона двоколірного дисплея

Adafruit_SSD1306 display(SCREEN_W, SCREEN_H, &Wire, -1);
Preferences prefs;      // енергонезалежна пам'ять (NVS) для рекордів

const unsigned long FRAME_MS = 33;   // ~30 кадрів на секунду для всього застосунку

// ================== Кнопки ==================
enum Button { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_COUNT };
const uint8_t BTN_PINS[B_COUNT] = { 32, 33, 25, 26 };

// Стан кнопок читається ОДИН раз на кадр. Це заодно й захист від дребезгу:
// контакт «тремтить» кілька мілісекунд, а ми дивимось на нього раз на 33 мс.
struct Input {
  bool held[B_COUNT] = {};   // затиснута зараз
  bool prev[B_COUNT] = {};   // була затиснута минулого кадру

  void begin() {
    for (int i = 0; i < B_COUNT; i++) pinMode(BTN_PINS[i], INPUT_PULLUP);
  }
  void update() {
    for (int i = 0; i < B_COUNT; i++) {
      prev[i] = held[i];
      held[i] = digitalRead(BTN_PINS[i]) == LOW;   // INPUT_PULLUP: натиснуто = LOW
    }
  }
  bool pressed(int b)  const { return held[b] && !prev[b]; }   // щойно натиснули
  bool released(int b) const { return !held[b] && prev[b]; }   // щойно відпустили
};
Input input;

// ================== Спільні помічники ==================
void printCentered(const char *s, int y, int size) {
  display.setTextSize(size);
  int w = strlen(s) * 6 * size;   // стандартний шрифт: 6 px на символ при size=1
  display.setCursor((SCREEN_W - w) / 2, y);
  display.print(s);
}

// ================== Рекорди ==================
uint32_t snakeBest = 0;
float platBestTime = 0;   // 0 = рекорду ще немає

void loadRecords() {
  snakeBest    = prefs.getUInt("snakeBest", 0);
  platBestTime = prefs.getFloat("platBest", 0);
}

// =====================================================================
//  ПЛАТФОРМЕР
// =====================================================================
namespace Platformer {

// '#' земля  'B' цегла  'o' монета  '^' шипи  'e' слиз (точка появи)  'D' двері
// Усі 8 рядків одного рівня мають бути однакової довжини (не більше MAX_LEVEL_W)
const int TILE = 8;
const int ROWS = 8;
const int MAX_LEVEL_W = 128;
const int NUM_LEVELS = 3;

const char *const LEVEL_NAMES[NUM_LEVELS] = { "Green hills", "Sky bridges", "Spike fortress" };

const char *const LEVELS[NUM_LEVELS][ROWS] = {
  { // ---- 1: Green hills (100)
    "....................................................................................................",
    "..............................................oooo..................................................",
    "...............................o..............BBBB..................................................",
    "................oooo...........#.......................oo.............o....ooooo....................",
    "......ooo.......BBBB..........##.........BBBB..........BB.............#....BBBBB..........ooo..D....",
    ".............e...............###.e...^^.....e................e....e...#....^^^^^....e..........D....",
    "#######################...###########################.....#############################..###########",
    "#######################...###########################.....#############################..###########",
  },
  { // ---- 2: Sky bridges (110)
    "..............................................................................................................",
    "..............................................................................................................",
    "............................oeo...............................................................................",
    "...............oo........o..BBB............oooo.........o............oo....ooeoo..............................",
    ".....ooo.......BB.......BBB.....BB.........BBBB.........#............BB....BBBBB.............ooo.........D....",
    "..........e.........e.................^^.....e.........##...e...e..........^^^^^..........e..............D....",
    "##############....######..........################...###############....############...###########..##########",
    "##############....######..........################...###############....############...###########..##########",
  },
  { // ---- 3: Spike fortress (120). Широку прірву перестрибнеш лише з розгону (тримай DOWN)
    "........................................................................................................................",
    "..............................................................................ooo.......................................",
    "................oo.................................ooo..e.....................BBB.......................................",
    "................##.....oeoo.........oooo...........BBB.BBB...............oooo........................o..................",
    "....ooo.......######..BBBBBB.....................#.......................BBBB.........BB.............#......ooo....D....",
    ".........e...########.^^^^^^...e.............e..##^^^^^^^^........e...e..^^^^^^^^^..........e...e...##.............D....",
    "###################################......####################...#####################....###############...#############",
    "###################################......####################...#####################....###############...#############",
  },
};

char level[ROWS][MAX_LEVEL_W + 1];   // поточний рівень у RAM (монети зникають)
int levelW = 0;
int levelIndex = 0;

// ---- Фізика (пікселі за кадр) ----
const float GRAVITY       = 0.35f;
const float MAX_FALL      = 4.5f;
const float WALK_SPEED    = 1.4f;
const float RUN_SPEED     = 2.2f;
const float ACCEL_GROUND  = 0.25f;
const float ACCEL_AIR     = 0.15f;
const float DECEL_GROUND  = 0.3f;
const float DECEL_AIR     = 0.05f;
const float JUMP_VELOCITY = -4.3f;
const float JUMP_CUT      = 0.45f;
const float STOMP_BOUNCE      = -3.0f;
const float STOMP_BOUNCE_HIGH = -4.6f;
const int   COYOTE_FRAMES      = 5;
const int   JUMP_BUFFER_FRAMES = 5;
const float ENEMY_SPEED   = 0.5f;
const int HB_X = 1, HB_W = 6, BODY_H = 8;

// ---- Спрайти 8x8 ----
const uint8_t SPR_HERO_IDLE[8] = {0x18,0x7E,0x7A,0x7E,0x3C,0x7E,0x24,0x66};
const uint8_t SPR_HERO_WALK[8] = {0x18,0x7E,0x7A,0x7E,0x3C,0x7E,0x24,0x42};
const uint8_t SPR_HERO_JUMP[8] = {0x18,0x7E,0x7A,0x7E,0xBD,0x3C,0x24,0x24};
const uint8_t SPR_SLIME1[8]    = {0x00,0x00,0x3C,0x7E,0xDB,0xFF,0xFF,0xA5};
const uint8_t SPR_SLIME2[8]    = {0x00,0x00,0x00,0x3C,0x7E,0xDB,0xFF,0xFF};
const uint8_t SPR_SLIME_FLAT[8]= {0x00,0x00,0x00,0x00,0x00,0x00,0x7E,0xFF};
const uint8_t SPR_COIN1[8]     = {0x3C,0x42,0x99,0x99,0x99,0x99,0x42,0x3C};
const uint8_t SPR_COIN2[8]     = {0x18,0x24,0x24,0x24,0x24,0x24,0x24,0x18};
const uint8_t SPR_GROUND_TOP[8]= {0xFF,0xFF,0x00,0xAA,0x55,0xAA,0x55,0xAA};
const uint8_t SPR_GROUND[8]    = {0x55,0xAA,0x55,0xAA,0x55,0xAA,0x55,0xAA};
const uint8_t SPR_BRICK[8]     = {0xFF,0x88,0x88,0x88,0xFF,0x22,0x22,0x22};
const uint8_t SPR_SPIKES[8]    = {0x00,0x00,0x22,0x22,0x77,0x77,0xFF,0xFF};
const uint8_t SPR_DOOR_TOP[8]  = {0x3C,0x42,0x81,0x81,0x81,0x81,0x81,0x81};
const uint8_t SPR_DOOR_BOT[8]  = {0x81,0x81,0x81,0x85,0x81,0x81,0x81,0xFF};

struct Player {
  float x, y, vx, vy;
  bool onGround;
  bool facingRight;
  float animTimer;
  int coyote;
  int jumpBuffer;
};

struct Enemy {
  bool alive;
  int squash;
  float x, y, vx, vy;
  bool onGround;
};

enum State { INTRO, PLAYING, DYING, WON, GAME_OVER };

const int MAX_ENEMIES = 16;
Player p;
Enemy enemies[MAX_ENEMIES];
int enemyCount = 0;

State state = INTRO;
int lives = 3, coins = 0, coinsAtLevelStart = 0;
int camX = 0;
int stateTimer = 0;
unsigned long frameCount = 0;
unsigned long runStart = 0, stateAt = 0;
float finalTime = 0;
bool newRecord = false;

// ---- Тайли ----
char tileAt(int col, int row) {
  if (row < 0 || row >= ROWS) return '.';
  if (col < 0 || col >= levelW) return '#';
  return level[row][col];
}

bool isSolidTile(char t) { return t == '#' || t == 'B'; }

bool solidAtPixel(float px, float py) {
  return isSolidTile(tileAt((int)floorf(px / TILE), (int)floorf(py / TILE)));
}

bool boxHitsSolid(float x, float y, int w, int h) {
  float r = x + w - 0.01f, b = y + h - 0.01f;
  return solidAtPixel(x, y) || solidAtPixel(r, y) ||
         solidAtPixel(x, b) || solidAtPixel(r, b);
}

// ---- Рух із колізіями: спочатку X, потім Y ----
const int HIT_WALL = 1, HIT_FLOOR = 2, HIT_CEIL = 4;

int moveBody(float &x, float &y, float &vx, float &vy) {
  int result = 0;

  float nx = x + vx;
  if (boxHitsSolid(nx + HB_X, y, HB_W, BODY_H)) {
    if (vx > 0) {
      int c = (int)floorf((nx + HB_X + HB_W - 0.01f) / TILE);
      nx = c * TILE - HB_X - HB_W;
    } else {
      int c = (int)floorf((nx + HB_X) / TILE);
      nx = (c + 1) * TILE - HB_X;
    }
    vx = 0;
    result |= HIT_WALL;
  }
  x = nx;

  float ny = y + vy;
  if (boxHitsSolid(x + HB_X, ny, HB_W, BODY_H)) {
    if (vy > 0) {
      int r = (int)floorf((ny + BODY_H - 0.01f) / TILE);
      ny = r * TILE - BODY_H;
      result |= HIT_FLOOR;
    } else {
      int r = (int)floorf(ny / TILE);
      ny = (r + 1) * TILE;
      result |= HIT_CEIL;
    }
    vy = 0;
  }
  y = ny;

  return result;
}

// ---- Рівні й стани ----
void loadLevel(int idx) {
  levelIndex = idx;
  levelW = strlen(LEVELS[idx][0]);
  if (levelW > MAX_LEVEL_W) levelW = MAX_LEVEL_W;   // захист від надто довгого рівня

  for (int r = 0; r < ROWS; r++) {
    strncpy(level[r], LEVELS[idx][r], levelW);
    level[r][levelW] = '\0';
  }

  enemyCount = 0;
  for (int r = 0; r < ROWS; r++)
    for (int c = 0; c < levelW; c++)
      if (level[r][c] == 'e') {
        level[r][c] = '.';
        if (enemyCount < MAX_ENEMIES) {
          Enemy &e = enemies[enemyCount++];
          e.alive = true; e.squash = 0;
          e.x = c * TILE; e.y = r * TILE;
          e.vx = -ENEMY_SPEED; e.vy = 0;
          e.onGround = false;
        }
      }

  p.x = 16; p.y = 40;
  p.vx = p.vy = 0;
  p.onGround = false;
  p.facingRight = true;
  p.animTimer = 0;
  p.coyote = 0; p.jumpBuffer = 0;

  coinsAtLevelStart = coins;
  camX = 0;
  state = INTRO;
  stateTimer = 45;   // ~1.5 с заставки «LEVEL N»
}

void start() {
  lives = 3;
  coins = 0;
  newRecord = false;
  runStart = millis();
  loadLevel(0);
}

void die() {
  state = DYING;
  stateTimer = 45;
  p.vx = 0;
  p.vy = -4.0f;
}

void finishRun() {
  state = WON;
  stateAt = millis();
  finalTime = (stateAt - runStart) / 1000.0f;
  newRecord = (platBestTime == 0 || finalTime < platBestTime);
  if (newRecord) {
    platBestTime = finalTime;
    prefs.putFloat("platBest", finalTime);   // пишемо у flash тільки коли є новий рекорд
  }
}

// ---- Оновлення ----
void updatePlayer() {
  bool left  = input.held[B_LEFT];
  bool right = input.held[B_RIGHT];
  bool run   = input.held[B_DOWN];

  float maxSpeed = run ? RUN_SPEED : WALK_SPEED;
  float accel = p.onGround ? ACCEL_GROUND : ACCEL_AIR;
  if (left && !right) {
    p.vx -= accel;
    if (p.vx < -maxSpeed) p.vx = -maxSpeed;
    p.facingRight = false;
  } else if (right && !left) {
    p.vx += accel;
    if (p.vx > maxSpeed) p.vx = maxSpeed;
    p.facingRight = true;
  } else {
    float dec = p.onGround ? DECEL_GROUND : DECEL_AIR;
    if (p.vx > dec) p.vx -= dec;
    else if (p.vx < -dec) p.vx += dec;
    else p.vx = 0;
  }

  // Стрибок: буфер + «час койота» + змінна висота
  if (input.pressed(B_UP)) p.jumpBuffer = JUMP_BUFFER_FRAMES;
  else if (p.jumpBuffer > 0) p.jumpBuffer--;

  if (p.onGround) p.coyote = COYOTE_FRAMES;
  else if (p.coyote > 0) p.coyote--;

  if (p.jumpBuffer > 0 && p.coyote > 0) {
    p.vy = JUMP_VELOCITY;
    p.jumpBuffer = 0;
    p.coyote = 0;
  }
  if (input.released(B_UP) && p.vy < 0) p.vy *= JUMP_CUT;

  p.vy += GRAVITY;
  if (p.vy > MAX_FALL) p.vy = MAX_FALL;

  int hit = moveBody(p.x, p.y, p.vx, p.vy);
  p.onGround = (hit & HIT_FLOOR) != 0;

  if (p.onGround && fabsf(p.vx) > 0.1f) p.animTimer += fabsf(p.vx);
  else p.animTimer = 0;

  if (p.y > SCREEN_H) { die(); return; }

  float pts[5][2] = {
    { p.x + HB_X,            p.y + 1 },
    { p.x + HB_X + HB_W - 1, p.y + 1 },
    { p.x + HB_X,            p.y + 7 },
    { p.x + HB_X + HB_W - 1, p.y + 7 },
    { p.x + 4,               p.y + 4 },
  };
  for (int i = 0; i < 5; i++) {
    int c = (int)floorf(pts[i][0] / TILE);
    int r = (int)floorf(pts[i][1] / TILE);
    char t = tileAt(c, r);
    if (t == 'o') {
      level[r][c] = '.';
      coins++;
    } else if (t == '^' && fmodf(pts[i][1], TILE) >= 3) {
      die();
      return;
    } else if (t == 'D') {
      if (levelIndex + 1 < NUM_LEVELS) loadLevel(levelIndex + 1);   // наступний рівень
      else finishRun();                                            // це був останній
      return;
    }
  }
}

void updateEnemies() {
  for (int i = 0; i < enemyCount; i++) {
    Enemy &e = enemies[i];
    if (!e.alive) {
      if (e.squash > 0) e.squash--;
      continue;
    }
    if (e.x < camX - 32 || e.x > camX + SCREEN_W + 32) continue;   // далеко — «спить»

    e.vy += GRAVITY;
    if (e.vy > MAX_FALL) e.vy = MAX_FALL;

    if (e.onGround) {
      float aheadX = (e.vx > 0) ? e.x + HB_X + HB_W + 0.5f : e.x + HB_X - 0.5f;
      bool noFloor = !solidAtPixel(aheadX, e.y + BODY_H + 1);
      bool spikes  = tileAt((int)floorf(aheadX / TILE), (int)floorf((e.y + 4) / TILE)) == '^';
      if (noFloor || spikes) e.vx = -e.vx;
    }

    float dirVx = e.vx;
    int hit = moveBody(e.x, e.y, e.vx, e.vy);
    if (hit & HIT_WALL) e.vx = -dirVx;
    e.onGround = (hit & HIT_FLOOR) != 0;

    if (e.y > SCREEN_H) e.alive = false;
  }
}

void checkEnemyCollisions() {
  float px0 = p.x + HB_X, px1 = px0 + HB_W;
  float py0 = p.y,        py1 = p.y + BODY_H;

  for (int i = 0; i < enemyCount; i++) {
    Enemy &e = enemies[i];
    if (!e.alive) continue;

    float ex0 = e.x + HB_X, ex1 = ex0 + HB_W;
    float ey0 = e.y + 3,    ey1 = e.y + BODY_H;

    if (px1 <= ex0 || px0 >= ex1 || py1 <= ey0 || py0 >= ey1) continue;

    if (p.vy > 0 && (py1 - p.vy) <= ey0 + 2) {
      e.alive = false;
      e.squash = 15;
      p.vy = input.held[B_UP] ? STOMP_BOUNCE_HIGH : STOMP_BOUNCE;
    } else {
      die();
      return;
    }
  }
}

void updateDying() {
  p.vy += GRAVITY;
  p.y += p.vy;
  if (--stateTimer > 0) return;

  lives--;
  if (lives <= 0) {
    state = GAME_OVER;
    stateAt = millis();
  } else {
    coins = coinsAtLevelStart;   // монети цього рівня треба зібрати заново
    loadLevel(levelIndex);
  }
}

void updateCamera() {
  int target = (int)p.x - 48;
  int maxCam = levelW * TILE - SCREEN_W;
  if (target < 0) target = 0;
  if (target > maxCam) target = maxCam;
  camX = target;
}

// ---- Малювання ----
void drawSprite(const uint8_t *bmp, int sx, int sy, bool flip) {
  for (int r = 0; r < 8; r++) {
    uint8_t bits = bmp[r];
    if (!bits) continue;
    for (int c = 0; c < 8; c++) {
      int bit = flip ? c : 7 - c;
      if (bits & (1 << bit)) display.drawPixel(sx + c, sy + r, SSD1306_WHITE);
    }
  }
}

void drawBackground() {
  for (int i = 0; i < 12; i++) {
    int span = SCREEN_W + 20;
    int sx = ((i * 53 + 17) - camX / 6) % span;
    if (sx < 0) sx += span;
    int sy = 10 + (i * 29) % 20;
    display.drawPixel(sx, sy, SSD1306_WHITE);
  }
  for (int sx = 0; sx < SCREEN_W; sx += 2) {
    float wx = sx + camX / 3.0f;
    int h = 8 + (int)(5 * sinf(wx * 0.045f) + 3 * sinf(wx * 0.11f));
    display.drawPixel(sx, 46 - h, SSD1306_WHITE);
  }
}

void drawTiles() {
  int firstCol = camX / TILE;
  bool coinFrame = (frameCount / 8) % 2;

  for (int r = 0; r < ROWS; r++) {
    for (int c = firstCol; c <= firstCol + SCREEN_W / TILE; c++) {
      int sx = c * TILE - camX;
      int sy = r * TILE;
      switch (tileAt(c, r)) {
        case '#':
          drawSprite(isSolidTile(tileAt(c, r - 1)) ? SPR_GROUND : SPR_GROUND_TOP, sx, sy, false);
          break;
        case 'B': drawSprite(SPR_BRICK, sx, sy, false); break;
        case 'o': drawSprite(coinFrame ? SPR_COIN2 : SPR_COIN1, sx, sy, false); break;
        case '^': drawSprite(SPR_SPIKES, sx, sy, false); break;
        case 'D':
          drawSprite(tileAt(c, r - 1) == 'D' ? SPR_DOOR_BOT : SPR_DOOR_TOP, sx, sy, false);
          break;
      }
    }
  }
}

void drawEnemies() {
  for (int i = 0; i < enemyCount; i++) {
    Enemy &e = enemies[i];
    int sx = (int)e.x - camX;
    if (sx < -8 || sx > SCREEN_W) continue;
    if (e.alive) {
      bool f = ((frameCount / 10) + i) % 2;
      drawSprite(f ? SPR_SLIME2 : SPR_SLIME1, sx, (int)e.y, false);
    } else if (e.squash > 0) {
      drawSprite(SPR_SLIME_FLAT, sx, (int)e.y, false);
    }
  }
}

void drawPlayer() {
  const uint8_t *spr = SPR_HERO_IDLE;
  if (state == DYING || !p.onGround) spr = SPR_HERO_JUMP;
  else if (p.animTimer > 0 && ((int)(p.animTimer / 5) % 2)) spr = SPR_HERO_WALK;
  drawSprite(spr, (int)p.x - camX, (int)p.y, !p.facingRight);
}

void drawHUD() {
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE, SSD1306_BLACK);

  display.fillRect(0, 0, 34, 8, SSD1306_BLACK);
  drawSprite(SPR_COIN1, 0, 0, false);
  display.setCursor(10, 0);
  display.print(coins);

  display.fillRect(54, 0, 20, 8, SSD1306_BLACK);
  display.setCursor(58, 0);
  display.print("L");
  display.print(levelIndex + 1);

  display.fillRect(100, 0, 28, 8, SSD1306_BLACK);
  drawSprite(SPR_HERO_IDLE, 102, 0, false);
  display.setCursor(112, 0);
  display.print("x");
  display.print(lives);
}

void drawScene() {
  display.clearDisplay();
  drawBackground();
  drawTiles();
  drawEnemies();
  drawPlayer();
  drawHUD();
  display.display();
}

void drawIntro() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  char buf[20];
  snprintf(buf, sizeof(buf), "LEVEL %d", levelIndex + 1);
  printCentered(buf, 0, 2);                       // жовта зона
  printCentered(LEVEL_NAMES[levelIndex], 26, 1);
  drawSprite(SPR_HERO_IDLE, 52, 44, false);
  display.setTextSize(1);
  display.setCursor(64, 44);
  display.print("x");
  display.print(lives);
  display.display();
}

void drawEndScreen() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  printCentered(state == WON ? "YOU WIN!" : "GAME OVER", 0, 2);

  display.setTextSize(1);
  display.setCursor(22, 22);
  display.print("Coins: ");
  display.print(coins);
  if (state == WON) {
    display.setCursor(22, 32);
    display.print("Time:  ");
    display.print(finalTime, 1);
    display.print("s");
    display.setCursor(22, 42);
    if (newRecord) {
      display.print("NEW RECORD!");
    } else {
      display.print("Best:  ");
      display.print(platBestTime, 1);
      display.print("s");
    }
  }
  display.setCursor(10, 56);
  display.print("UP:again DOWN:menu");
  display.display();
}

// Повертає false, коли гравець хоче в меню
bool update() {
  frameCount++;

  switch (state) {
    case INTRO:
      drawIntro();
      if (--stateTimer <= 0) state = PLAYING;
      return true;

    case WON:
    case GAME_OVER:
      if (millis() - stateAt > 800) {   // пауза, щоб не перезапустити випадково
        if (input.pressed(B_UP) || input.pressed(B_RIGHT)) start();
        else if (input.pressed(B_DOWN) || input.pressed(B_LEFT)) return false;
      }
      return true;

    case PLAYING:
      updatePlayer();
      if (state == PLAYING) updateEnemies();
      if (state == PLAYING) checkEnemyCollisions();
      break;

    case DYING:
      updateDying();
      break;
  }

  if (state == WON || state == GAME_OVER) {   // щойно закінчили — малюємо фінал один раз
    drawEndScreen();
    return true;
  }
  if (state == INTRO) return true;            // заставка намалюється наступного кадру

  updateCamera();
  drawScene();
  return true;
}

}  // namespace Platformer

// =====================================================================
//  ЗМІЙКА
// =====================================================================
namespace Snake {

const int CELL = 4;
const int TOP  = HUD_H;                       // поле під жовтою зоною
const int COLS = SCREEN_W / CELL;             // 32
const int ROWS = (SCREEN_H - TOP) / CELL;     // 12
const int MAX_LEN = COLS * ROWS;

int8_t snakeX[MAX_LEN], snakeY[MAX_LEN];
int snakeLen;
int dirX, dirY, nextDirX, nextDirY;
int foodX, foodY;
uint32_t score;
bool over;
bool newRecord;
unsigned long lastMove, moveInterval, overAt;

bool onSnake(int x, int y) {
  for (int i = 0; i < snakeLen; i++)
    if (snakeX[i] == x && snakeY[i] == y) return true;
  return false;
}

void spawnFood() {
  if (snakeLen >= MAX_LEN) return;   // поле заповнене — нікуди ставити
  do {
    foodX = random(COLS);
    foodY = random(ROWS);
  } while (onSnake(foodX, foodY));
}

void drawGame() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);

  // HUD у жовтій зоні
  display.setCursor(0, 4);
  display.print("SCORE ");
  display.print(score);
  String best = "BEST " + String(snakeBest);
  display.setCursor(SCREEN_W - best.length() * 6, 4);
  display.print(best);

  display.drawRect(foodX * CELL, TOP + foodY * CELL, CELL, CELL, SSD1306_WHITE);
  for (int i = 0; i < snakeLen; i++) {
    int size = (i == 0) ? CELL : CELL - 1;
    display.fillRect(snakeX[i] * CELL, TOP + snakeY[i] * CELL, size, size, SSD1306_WHITE);
  }
  display.display();
}

void drawGameOver() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  printCentered("GAME OVER", 0, 2);

  display.setTextSize(1);
  display.setCursor(28, 24);
  display.print("Score: ");
  display.print(score);
  display.setCursor(28, 36);
  if (newRecord) {
    display.print("NEW RECORD!");
  } else {
    display.print("Best:  ");
    display.print(snakeBest);
  }
  display.setCursor(10, 56);
  display.print("UP:again DOWN:menu");
  display.display();
}

void start() {
  snakeLen = 3;
  for (int i = 0; i < snakeLen; i++) {
    snakeX[i] = COLS / 2 - i;
    snakeY[i] = ROWS / 2;
  }
  dirX = 1; dirY = 0;
  nextDirX = dirX; nextDirY = dirY;
  score = 0;
  moveInterval = 200;
  over = false;
  newRecord = false;
  spawnFood();
  lastMove = millis();
  drawGame();
}

void readButtons() {
  if (input.held[B_UP]    && dirY != 1)  { nextDirX = 0;  nextDirY = -1; }
  if (input.held[B_DOWN]  && dirY != -1) { nextDirX = 0;  nextDirY = 1;  }
  if (input.held[B_LEFT]  && dirX != 1)  { nextDirX = -1; nextDirY = 0;  }
  if (input.held[B_RIGHT] && dirX != -1) { nextDirX = 1;  nextDirY = 0;  }
}

void gameOver() {
  over = true;
  overAt = millis();
  if (score > snakeBest) {
    snakeBest = score;
    newRecord = true;
    prefs.putUInt("snakeBest", snakeBest);
  }
}

void step() {
  dirX = nextDirX;
  dirY = nextDirY;

  int newX = snakeX[0] + dirX;
  int newY = snakeY[0] + dirY;

  if (newX < 0 || newX >= COLS || newY < 0 || newY >= ROWS) { gameOver(); return; }

  bool eat = (newX == foodX && newY == foodY);
  int checkLen = eat ? snakeLen : snakeLen - 1;
  for (int i = 0; i < checkLen; i++)
    if (snakeX[i] == newX && snakeY[i] == newY) { gameOver(); return; }

  if (eat && snakeLen < MAX_LEN) snakeLen++;

  for (int i = snakeLen - 1; i > 0; i--) {
    snakeX[i] = snakeX[i - 1];
    snakeY[i] = snakeY[i - 1];
  }
  snakeX[0] = newX;
  snakeY[0] = newY;

  if (eat) {
    score++;
    if (moveInterval > 80) moveInterval -= 5;
    spawnFood();
  }
}

// Повертає false, коли гравець хоче в меню
bool update() {
  if (over) {
    if (millis() - overAt > 800) {
      if (input.pressed(B_UP) || input.pressed(B_RIGHT)) start();
      else if (input.pressed(B_DOWN) || input.pressed(B_LEFT)) return false;
    }
    return true;
  }

  readButtons();
  if (millis() - lastMove >= moveInterval) {
    lastMove = millis();
    step();
    if (over) drawGameOver();
    else      drawGame();
  }
  return true;
}

}  // namespace Snake

// =====================================================================
//  МЕНЮ
// =====================================================================
enum App { APP_MENU, APP_PLATFORMER, APP_SNAKE };
App app = APP_MENU;

const int MENU_COUNT = 2;
const char *const MENU_ITEMS[MENU_COUNT] = { "Platformer", "Snake" };
int menuIndex = 0;

void drawMenu() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  printCentered("ARCADE", 0, 2);   // жовта зона

  display.setTextSize(1);
  for (int i = 0; i < MENU_COUNT; i++) {
    int y = 22 + i * 14;
    bool selected = (i == menuIndex);
    if (selected) {   // виділений пункт — інверсний: білий фон, чорний текст
      display.fillRect(0, y - 2, SCREEN_W, 12, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK);
    } else {
      display.setTextColor(SSD1306_WHITE);
    }
    display.setCursor(4, y);
    display.print(MENU_ITEMS[i]);

    String best;
    if (i == 0) best = (platBestTime > 0) ? String(platBestTime, 1) + "s" : String("--");
    else        best = String(snakeBest);
    display.setCursor(SCREEN_W - 4 - best.length() * 6, y);
    display.print(best);
  }

  display.setTextColor(SSD1306_WHITE);
  display.setCursor(4, 56);
  display.print("RIGHT:play L+R:exit");
  display.display();
}

void goMenu() {
  app = APP_MENU;
  drawMenu();
}

void menuUpdate() {
  if (input.pressed(B_UP)) {
    menuIndex = (menuIndex + MENU_COUNT - 1) % MENU_COUNT;
    drawMenu();
  }
  if (input.pressed(B_DOWN)) {
    menuIndex = (menuIndex + 1) % MENU_COUNT;
    drawMenu();
  }
  if (input.pressed(B_RIGHT)) {
    if (menuIndex == 0) { app = APP_PLATFORMER; Platformer::start(); }
    else                { app = APP_SNAKE;      Snake::start(); }
  }
}

// LEFT+RIGHT затиснуті разом 1 секунду — вихід у меню з будь-якої гри
bool exitComboHeld() {
  static unsigned long since = 0;
  if (input.held[B_LEFT] && input.held[B_RIGHT]) {
    if (since == 0) since = millis();
    if (millis() - since >= 1000) {
      since = 0;
      return true;
    }
  } else {
    since = 0;
  }
  return false;
}

// =====================================================================
//  ARDUINO
// =====================================================================
unsigned long lastFrame = 0;

void setup() {
  Serial.begin(115200);
  Wire.begin(21, 22);

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("OLED не знайдено!");
    while (true) delay(1000);
  }

  input.begin();
  prefs.begin("arcade", false);   // «простір імен» у NVS, false = читання і запис
  loadRecords();
  randomSeed(esp_random());

  goMenu();
}

void loop() {
  if (millis() - lastFrame < FRAME_MS) return;
  lastFrame = millis();

  input.update();

  if (app != APP_MENU && exitComboHeld()) {
    goMenu();
    return;
  }

  switch (app) {
    case APP_MENU:
      menuUpdate();
      break;
    case APP_PLATFORMER:
      if (!Platformer::update()) goMenu();
      break;
    case APP_SNAKE:
      if (!Snake::update()) goMenu();
      break;
  }
}