/*
 * Conway's Game of Life — LilyGo T-Display-S3
 *
 * MODE 1 — Solo Evolution : single colony, GA evolves seeds for longevity + spread
 * MODE 2 — Battle         : two teams (A vs B), each with their own GA pool,
 *                           majority-colour birth rule, last team standing wins
 *
 * Button GPIO 0  (BOOT) → cycle colour / select mode
 * Button GPIO 14 (side) → skip round / confirm mode
 * Both held 1s           → pause / unpause
 *
 * Display : 170 x 320 pixels  (TFT_eSPI parallel 8-bit ST7789)
 * Libraries: TFT_eSPI (Setup206_LilyGo_T_Display_S3.h)
 */

#include <TFT_eSPI.h>
#include <math.h>

// ── Hardware ──────────────────────────────────────────────────────────────────
#define BACKLIGHT_PIN  38
#define BTN_A           0   // BOOT button
#define BTN_B          14   // Side button
#define DEBOUNCE_MS   500

// ── Display / Grid ────────────────────────────────────────────────────────────
#define CELL_SIZE      2
#define HUD_PX         10
#define COLS           (TFT_WIDTH  / CELL_SIZE)              // 85
#define ROWS           ((TFT_HEIGHT - HUD_PX) / CELL_SIZE)  // 155
#define GRID_Y         HUD_PX

// ── Simulation ────────────────────────────────────────────────────────────────
#define FRAME_DELAY_MS   45
#define STALE_LIMIT      60

// millis() overflows after 4,294,967,295ms — detect when we get close
// We check if millis() has wrapped by comparing to last known value
#define OVERFLOW_THRESHOLD 0xFFFF0000UL  // trigger when millis nears max

// ── Colour palettes ───────────────────────────────────────────────────────────
// Solo palette
const uint16_t SOLO_PALETTE[] = {
  TFT_GREEN, TFT_CYAN, TFT_YELLOW, TFT_ORANGE,
  TFT_RED, TFT_MAGENTA, TFT_WHITE, 0x07FF, 0xFD20,
};
const uint8_t SOLO_PALETTE_SIZE = sizeof(SOLO_PALETTE) / sizeof(SOLO_PALETTE[0]);

// Battle palette pairs {teamA, teamB} — always visually distinct
const uint16_t BATTLE_PAIRS[][2] = {
  { TFT_GREEN,   TFT_RED     },
  { TFT_CYAN,    TFT_ORANGE  },
  { TFT_WHITE,   TFT_MAGENTA },
  { 0x07FF,      0xFD20      },  // aqua vs amber
  { TFT_GREEN,   TFT_MAGENTA },
  { TFT_CYAN,    TFT_RED     },
};
const uint8_t BATTLE_PAIRS_SIZE = sizeof(BATTLE_PAIRS) / sizeof(BATTLE_PAIRS[0]);

uint8_t soloColourIdx  = 6;   // start on white
uint8_t battlePairIdx  = 0;   // start on green vs red

#define COL_DEAD       TFT_BLACK
#define COL_HUD_BG     0x1082
#define COL_HUD_FG     TFT_WHITE

// ── Game mode ─────────────────────────────────────────────────────────────────
enum GameMode { MODE_SOLO, MODE_BATTLE };
GameMode gameMode = MODE_SOLO;

// ── GA Chromosome ─────────────────────────────────────────────────────────────
struct Chromosome {
  float    seedRadius;   // 0.03–0.28
  float    density;      // 0.10–0.75
  float    noiseFrac;    // 0.00–0.45
  float    shape;        // 0=circle … 1=square
  uint32_t fitness;
};

#define GA_POP_SIZE       8
#define GA_MUTATION_RATE  0.20f
#define GA_MUTATION_STR   0.15f
#define FIT_GEN_WEIGHT    1.0f
#define FIT_SPREAD_WEIGHT 200.0f

// Solo GA
Chromosome soloPool[GA_POP_SIZE];
uint8_t    soloChrom  = 0;
uint32_t   soloEpoch  = 0;
uint32_t   soloBest   = 0;

// Battle GA — one pool per team
Chromosome battlePoolA[GA_POP_SIZE];
Chromosome battlePoolB[GA_POP_SIZE];
uint8_t    battleChromA = 0;
uint8_t    battleChromB = 0;
uint32_t   battleEpochA = 0;
uint32_t   battleEpochB = 0;
uint32_t   battleBestA  = 0;
uint32_t   battleBestB  = 0;

// ── Grid ──────────────────────────────────────────────────────────────────────
// 0=dead  1=team A (solo alive)  2=team B
uint8_t  grid[ROWS][COLS];
uint8_t  next_grid[ROWS][COLS];

// ── Sim state ─────────────────────────────────────────────────────────────────
uint32_t generation    = 0;
uint32_t staleCount    = 0;
uint32_t prevCells[4]  = {0,0,0,0};
float    maxSpreadEver = 0.0f;
uint32_t runStartMs    = 0;
bool     forceEnd      = false;

uint32_t lastBtnA = 0;
uint32_t lastBtnB = 0;
uint32_t lastMillis = 0;  // overflow detection

TFT_eSPI tft = TFT_eSPI();

// ── Helpers ───────────────────────────────────────────────────────────────────
float randf()                             { return (float)random(10000)/10000.0f; }
float clampf(float v, float lo, float hi) { return v<lo?lo:v>hi?hi:v; }

void waitForRelease() {
  while (digitalRead(BTN_A)==LOW || digitalRead(BTN_B)==LOW) delay(10);
  delay(50);
}
void waitForAnyPress() {
  while (digitalRead(BTN_A)==HIGH && digitalRead(BTN_B)==HIGH) delay(10);
  waitForRelease();
}

// ── GA ────────────────────────────────────────────────────────────────────────
void gaInitPool(Chromosome* pool) {
  for (int i=0; i<GA_POP_SIZE; i++) {
    pool[i].seedRadius = 0.05f + randf()*0.15f;
    pool[i].density    = 0.20f + randf()*0.40f;
    pool[i].noiseFrac  = randf()*0.30f;
    pool[i].shape      = randf();
    pool[i].fitness    = 0;
  }
}

void gaEvolve(Chromosome* pool, uint32_t &epoch, uint32_t &best) {
  for (int i=0; i<GA_POP_SIZE-1; i++)
    for (int j=i+1; j<GA_POP_SIZE; j++)
      if (pool[j].fitness > pool[i].fitness) {
        Chromosome tmp=pool[i]; pool[i]=pool[j]; pool[j]=tmp;
      }
  if (pool[0].fitness > best) best = pool[0].fitness;

  int half = GA_POP_SIZE/2;
  for (int i=half; i<GA_POP_SIZE; i++) {
    int p1=random(half), p2;
    do { p2=random(half); } while (p2==p1 && half>1);
    Chromosome &c = pool[i];
    c.seedRadius = (randf()<0.5f)?pool[p1].seedRadius:pool[p2].seedRadius;
    c.density    = (randf()<0.5f)?pool[p1].density   :pool[p2].density;
    c.noiseFrac  = (randf()<0.5f)?pool[p1].noiseFrac :pool[p2].noiseFrac;
    c.shape      = (randf()<0.5f)?pool[p1].shape     :pool[p2].shape;
    auto mutate=[](float v,float lo,float hi){
      return clampf(v+(randf()-0.5f)*GA_MUTATION_STR*2.0f,lo,hi);
    };
    if (randf()<GA_MUTATION_RATE) c.seedRadius=mutate(c.seedRadius,0.03f,0.28f);
    if (randf()<GA_MUTATION_RATE) c.density   =mutate(c.density,   0.10f,0.75f);
    if (randf()<GA_MUTATION_RATE) c.noiseFrac =mutate(c.noiseFrac, 0.00f,0.45f);
    if (randf()<GA_MUTATION_RATE) c.shape     =mutate(c.shape,     0.00f,1.00f);
    c.fitness=0;
  }
  epoch++;
}

// Seed a region of the grid with a chromosome
// teamVal: 1 = team A, 2 = team B
// centreRow: normalised centre of seed (0.0–1.0 within the grid)
void gaApplyChromosome(const Chromosome &c, uint8_t teamVal, float centreRowFrac) {
  float cx   = COLS / 2.0f;
  float cy   = centreRowFrac * ROWS;
  float rC   = c.seedRadius * COLS;
  float rR   = c.seedRadius * ROWS;

  for (int r=0; r<ROWS; r++) {
    for (int col=0; col<COLS; col++) {
      float dx = (col-cx)/rC;
      float dy = (r -cy)/rR;
      float dCirc  = sqrtf(dx*dx+dy*dy);
      float dSq    = fmaxf(fabsf(dx),fabsf(dy));
      float dist   = dCirc*(1.0f-c.shape)+dSq*c.shape;
      float prob   = 0.0f;
      if (dist<=1.0f)  prob = c.density;
      else             prob = c.noiseFrac*c.density*expf(-dist*1.5f);
      if (randf()<clampf(prob,0.0f,1.0f)) {
        // Only write if cell is currently dead (don't overwrite other team)
        if (grid[r][col]==0) grid[r][col]=teamVal;
      }
    }
  }
}

// ── Spread metric (team-agnostic, measures furthest cell from grid centre) ────
float computeSpread() {
  float cx=COLS/2.0f, cy=ROWS/2.0f;
  float maxD=0.0f, maxP=sqrtf(cx*cx+cy*cy);
  for (int r=0; r<ROWS; r++)
    for (int c=0; c<COLS; c++)
      if (grid[r][c]) {
        float d=sqrtf((c-cx)*(c-cx)+(r-cy)*(r-cy));
        if (d>maxD) maxD=d;
      }
  return maxP>0 ? clampf(maxD/maxP,0.0f,1.0f) : 0.0f;
}

// ── Drawing ───────────────────────────────────────────────────────────────────
uint16_t cellColour(uint8_t val) {
  if (val==0) return COL_DEAD;
  if (gameMode==MODE_SOLO) return SOLO_PALETTE[soloColourIdx];
  return (val==1) ? BATTLE_PAIRS[battlePairIdx][0]
                  : BATTLE_PAIRS[battlePairIdx][1];
}

void drawGrid() {
  for (int r=0; r<ROWS; r++)
    for (int c=0; c<COLS; c++)
      tft.fillRect(c*CELL_SIZE, GRID_Y+r*CELL_SIZE,
                   CELL_SIZE, CELL_SIZE, cellColour(grid[r][c]));
}

void drawDiff() {
  for (int r=0; r<ROWS; r++)
    for (int c=0; c<COLS; c++)
      if (next_grid[r][c]!=grid[r][c])
        tft.fillRect(c*CELL_SIZE, GRID_Y+r*CELL_SIZE,
                     CELL_SIZE, CELL_SIZE, cellColour(next_grid[r][c]));
}

// ── HUD ───────────────────────────────────────────────────────────────────────
void drawHUD() {
  tft.fillRect(0, 0, TFT_WIDTH, HUD_PX, COL_HUD_BG);
  tft.setTextSize(1);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(COL_HUD_FG, COL_HUD_BG);

  uint32_t elapsed = (millis()-runStartMs)/1000;
  uint32_t hh = elapsed/3600;
  uint32_t mm = (elapsed%3600)/60;
  uint32_t ss = elapsed%60;
  char clk[14];
  if      (hh < 99)   snprintf(clk, sizeof(clk), "%02lu:%02lu:%02lu", hh, mm, ss);
  else if (hh < 9999) snprintf(clk, sizeof(clk), "%04lu:%02lu",       hh, mm);
  else                snprintf(clk, sizeof(clk), "%06lu h",            hh);

  if (gameMode==MODE_SOLO) {
    char buf[40];
    snprintf(buf, sizeof(buf), "G:%-4lu B:%-4lu S:%u/%u",
             generation, soloBest, soloChrom+1, GA_POP_SIZE);
    tft.drawString(buf, 2, HUD_PX/2);
  } else {
    char buf[40];
    snprintf(buf, sizeof(buf), "G:%-4lu A:%-4lu B:%-4lu",
             generation, battleBestA, battleBestB);
    tft.drawString(buf, 2, HUD_PX/2);
  }
  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(TFT_CYAN, COL_HUD_BG);
  tft.drawString(clk, TFT_WIDTH-2, HUD_PX/2);
}

// ── Arrow drawing ─────────────────────────────────────────────────────────────
void drawArrow(int x, int y, uint16_t colour) {
  tft.fillRect(x-1, y-14, 2, 16, colour);
  for (int i=0; i<7; i++)
    tft.drawFastHLine(x-(6-i), y+2+i, (6-i)*2+1, colour);
}

// ── Welcome screen ────────────────────────────────────────────────────────────
void showWelcome() {
  tft.fillScreen(TFT_BLACK);
  int midX = TFT_WIDTH/2;
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_GREEN,  TFT_BLACK); tft.setTextSize(2);
  tft.drawString("Conway's",      midX, 40);
  tft.drawString("Game of Life",  midX, 60);
  tft.drawFastHLine(10, 76, TFT_WIDTH-20, TFT_DARKGREY);
  tft.setTextColor(TFT_WHITE, TFT_BLACK); tft.setTextSize(1);
  tft.drawString("A cellular automaton where",   midX,  92);
  tft.drawString("simple rules create complex",  midX, 104);
  tft.drawString("and beautiful patterns.",      midX, 116);
  tft.drawFastHLine(10,128,TFT_WIDTH-20,TFT_DARKGREY);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.drawString("Genetic Algorithm enabled:",   midX, 142);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString("Seeds evolve over time to",    midX, 156);
  tft.drawString("grow larger and live longer.", midX, 168);
  tft.drawFastHLine(10,180,TFT_WIDTH-20,TFT_DARKGREY);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.drawString("Controls",                     midX, 194);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString("Left: change colour / select", midX, 208);
  tft.drawString("Right: skip round / confirm",  midX, 220);
  tft.drawFastHLine(10,232,TFT_WIDTH-20,TFT_DARKGREY);
  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.drawString("press any button to continue", midX, 248);
  drawArrow(midX-35, 280, TFT_WHITE);
  drawArrow(midX+35, 280, TFT_WHITE);
  waitForAnyPress();
  tft.fillScreen(TFT_BLACK);
}

// ── Mode selection screen ─────────────────────────────────────────────────────
void showModeSelect() {
  uint8_t selected = 0;  // 0=Solo, 1=Battle

  while (true) {
    tft.fillScreen(TFT_BLACK);
    int midX = TFT_WIDTH/2;

    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextSize(1);
    tft.drawString("Select Game Mode", midX, 20);
    tft.drawFastHLine(10, 30, TFT_WIDTH-20, TFT_DARKGREY);

    // Mode 0: Solo
    uint16_t col0 = (selected==0) ? TFT_GREEN  : TFT_DARKGREY;
    tft.setTextColor(col0, TFT_BLACK);
    tft.setTextSize(selected==0 ? 2 : 1);
    tft.drawString("Solo Evolution", midX, 70);
    tft.setTextSize(1);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    if (selected==0) {
      tft.drawString("One colony evolves to",       midX, 92);
      tft.drawString("live as long as possible.",   midX, 104);
    }

    tft.drawFastHLine(10, 125, TFT_WIDTH-20, TFT_DARKGREY);

    // Mode 1: Battle
    uint16_t col1 = (selected==1) ? TFT_RED    : TFT_DARKGREY;
    tft.setTextColor(col1, TFT_BLACK);
    tft.setTextSize(selected==1 ? 2 : 1);
    tft.drawString("Battle Mode", midX, 165);
    tft.setTextSize(1);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    if (selected==1) {
      tft.drawString("Two colonies fight for",      midX, 187);
      tft.drawString("territory. Last team wins.",  midX, 199);
      tft.drawString("Each evolves independently.", midX, 211);
    }

    tft.drawFastHLine(10, 232, TFT_WIDTH-20, TFT_DARKGREY);

    // Controls hint
    tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
    tft.drawString("Left: toggle   Right: start", midX, 248);
    drawArrow(midX-35, 280, TFT_WHITE);
    drawArrow(midX+35, 280, TFT_WHITE);

    // Wait for button
    while (digitalRead(BTN_A)==HIGH && digitalRead(BTN_B)==HIGH) delay(10);

    uint32_t now = millis();
    if (digitalRead(BTN_A)==LOW) {
      // Toggle selection
      selected = 1 - selected;
      waitForRelease();
    } else if (digitalRead(BTN_B)==LOW) {
      // Confirm
      gameMode = (selected==0) ? MODE_SOLO : MODE_BATTLE;
      waitForRelease();
      break;
    }
  }
  tft.fillScreen(TFT_BLACK);
}

// ── Splash (solo) ─────────────────────────────────────────────────────────────
void showSoloSplash(uint32_t survived, float spread) {
  tft.fillRect(0, GRID_Y, TFT_WIDTH, TFT_HEIGHT-GRID_Y, TFT_BLACK);
  int midX=TFT_WIDTH/2;
  int midY=GRID_Y+(TFT_HEIGHT-GRID_Y)/2;
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2); tft.drawString("Game of Life", midX, midY-36);
  tft.setTextSize(1);
  char buf[40];
  snprintf(buf,sizeof(buf),"Survived: %lu gens", survived);
  tft.drawString(buf, midX, midY-10);
  snprintf(buf,sizeof(buf),"Spread:   %d%%", (int)(spread*100));
  tft.drawString(buf, midX, midY+4);
  snprintf(buf,sizeof(buf),"Best ever: %lu", soloBest);
  tft.drawString(buf, midX, midY+18);
  snprintf(buf,sizeof(buf),"Seed %u/%u  Epoch %lu", soloChrom+1, GA_POP_SIZE, soloEpoch);
  tft.drawString(buf, midX, midY+32);
  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.drawString("press any button to continue", midX, midY+52);
  drawArrow(midX-35, midY+88, TFT_WHITE);
  drawArrow(midX+35, midY+88, TFT_WHITE);

  for (int secs=60; secs>0; secs--) {
    char cd[8]; snprintf(cd,sizeof(cd),"%2d",secs);
    tft.setTextSize(1); tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
    tft.drawString(cd, midX, midY+66);
    for (int ms=0; ms<1000; ms+=10) {
      if (digitalRead(BTN_A)==LOW || digitalRead(BTN_B)==LOW) {
        waitForRelease(); return;
      }
      delay(10);
    }
  }
}

// ── Splash (battle) ───────────────────────────────────────────────────────────
void showBattleSplash(uint8_t winner) {
  tft.fillRect(0, GRID_Y, TFT_WIDTH, TFT_HEIGHT-GRID_Y, TFT_BLACK);
  int midX=TFT_WIDTH/2;
  int midY=GRID_Y+(TFT_HEIGHT-GRID_Y)/2;
  tft.setTextDatum(MC_DATUM);

  uint16_t winCol = (winner==1) ? BATTLE_PAIRS[battlePairIdx][0]
                                : BATTLE_PAIRS[battlePairIdx][1];
  const char* winName = (winner==1) ? "TEAM A WINS" : "TEAM B WINS";
  if (winner==0) { winCol=TFT_WHITE; winName="DRAW"; }

  tft.setTextColor(winCol, TFT_BLACK);
  tft.setTextSize(2); tft.drawString(winName, midX, midY-36);

  tft.setTextSize(1); tft.setTextColor(TFT_WHITE, TFT_BLACK);
  char buf[40];
  snprintf(buf,sizeof(buf),"Generations: %lu", generation);
  tft.drawString(buf, midX, midY-10);
  snprintf(buf,sizeof(buf),"Best A: %-4lu  Best B: %-4lu", battleBestA, battleBestB);
  tft.drawString(buf, midX, midY+4);
  snprintf(buf,sizeof(buf),"Epoch A:%lu  Epoch B:%lu", battleEpochA, battleEpochB);
  tft.drawString(buf, midX, midY+18);

  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.drawString("press any button to continue", midX, midY+52);
  drawArrow(midX-35, midY+88, TFT_WHITE);
  drawArrow(midX+35, midY+88, TFT_WHITE);

  for (int secs=60; secs>0; secs--) {
    char cd[8]; snprintf(cd,sizeof(cd),"%2d",secs);
    tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
    tft.drawString(cd, midX, midY+66);
    for (int ms=0; ms<1000; ms+=10) {
      if (digitalRead(BTN_A)==LOW || digitalRead(BTN_B)==LOW) {
        waitForRelease(); return;
      }
      delay(10);
    }
  }
}

// ── Pause ─────────────────────────────────────────────────────────────────────
void doPause() {
  tft.fillRect(0, 0, TFT_WIDTH, HUD_PX, COL_HUD_BG);
  tft.setTextSize(1); tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_YELLOW, COL_HUD_BG);
  tft.drawString("PAUSED - press any button", TFT_WIDTH/2, HUD_PX/2);
  waitForRelease();
  waitForAnyPress();
  tft.fillRect(0, 0, TFT_WIDTH, HUD_PX, TFT_BLACK);
  drawHUD();
}

// ── Solo simulation step ──────────────────────────────────────────────────────
void soloStep() {
  uint32_t liveCells=0;
  for (int r=0; r<ROWS; r++)
    for (int c=0; c<COLS; c++) {
      uint8_t n=0;
      for (int dr=-1;dr<=1;dr++)
        for (int dc=-1;dc<=1;dc++) {
          if (dr==0&&dc==0) continue;
          if (grid[(r+dr+ROWS)%ROWS][(c+dc+COLS)%COLS]) n++;
        }
      next_grid[r][c] = grid[r][c] ? (n==2||n==3) : (n==3);
      liveCells += next_grid[r][c];
    }
  drawDiff();
  memcpy(grid, next_grid, sizeof(grid));
  float sp=computeSpread();
  if (sp>maxSpreadEver) maxSpreadEver=sp;
  bool stale=(liveCells==prevCells[0]||liveCells==prevCells[1]||
              liveCells==prevCells[2]||liveCells==prevCells[3]);
  staleCount = stale ? staleCount+1 : 0;
  prevCells[3]=prevCells[2]; prevCells[2]=prevCells[1];
  prevCells[1]=prevCells[0]; prevCells[0]=liveCells;
  generation++;
}

// ── Battle simulation step ────────────────────────────────────────────────────
void battleStep() {
  uint32_t aliveA=0, aliveB=0;
  for (int r=0; r<ROWS; r++)
    for (int c=0; c<COLS; c++) {
      uint8_t nA=0, nB=0;
      for (int dr=-1;dr<=1;dr++)
        for (int dc=-1;dc<=1;dc++) {
          if (dr==0&&dc==0) continue;
          uint8_t v=grid[(r+dr+ROWS)%ROWS][(c+dc+COLS)%COLS];
          if (v==1) nA++;
          else if (v==2) nB++;
        }
      uint8_t nTotal=nA+nB;
      uint8_t cur=grid[r][c];
      if (cur!=0) {
        // Survival: 2 or 3 total neighbours
        next_grid[r][c] = (nTotal==2||nTotal==3) ? cur : 0;
      } else {
        // Birth: exactly 3 neighbours, majority colour wins (tie = no birth)
        if (nTotal==3) {
          if      (nA>nB) next_grid[r][c]=1;
          else if (nB>nA) next_grid[r][c]=2;
          else            next_grid[r][c]=0;
        } else {
          next_grid[r][c]=0;
        }
      }
      if (next_grid[r][c]==1) aliveA++;
      if (next_grid[r][c]==2) aliveB++;
    }
  drawDiff();
  memcpy(grid, next_grid, sizeof(grid));

  uint32_t total=aliveA+aliveB;
  bool stale=(total==prevCells[0]||total==prevCells[1]||
              total==prevCells[2]||total==prevCells[3]);
  staleCount = stale ? staleCount+1 : 0;
  prevCells[3]=prevCells[2]; prevCells[2]=prevCells[1];
  prevCells[1]=prevCells[0]; prevCells[0]=total;
  generation++;
}

// ── Colour cycling ────────────────────────────────────────────────────────────
void cycleSoloColour() {
  soloColourIdx=(soloColourIdx+1)%SOLO_PALETTE_SIZE;
  for (int r=0; r<ROWS; r++)
    for (int c=0; c<COLS; c++)
      if (grid[r][c])
        tft.fillRect(c*CELL_SIZE, GRID_Y+r*CELL_SIZE,
                     CELL_SIZE, CELL_SIZE, SOLO_PALETTE[soloColourIdx]);
}

void cycleBattleColour() {
  battlePairIdx=(battlePairIdx+1)%BATTLE_PAIRS_SIZE;
  for (int r=0; r<ROWS; r++)
    for (int c=0; c<COLS; c++)
      if (grid[r][c]!=0)
        tft.fillRect(c*CELL_SIZE, GRID_Y+r*CELL_SIZE, CELL_SIZE, CELL_SIZE,
                     cellColour(grid[r][c]));
}

// ── Start run ─────────────────────────────────────────────────────────────────
void resetSimState() {
  generation=0; staleCount=0;
  prevCells[0]=prevCells[1]=prevCells[2]=prevCells[3]=0;
  maxSpreadEver=0.0f; forceEnd=false;
  runStartMs=millis();
}

void startSoloRun() {
  memset(grid,0,sizeof(grid));
  gaApplyChromosome(soloPool[soloChrom], 1, 0.5f);
  tft.fillRect(0, GRID_Y, TFT_WIDTH, TFT_HEIGHT-GRID_Y, COL_DEAD);
  drawGrid();
  resetSimState();
}

void startBattleRun() {
  memset(grid,0,sizeof(grid));
  // Team A seeds in top quarter, Team B in bottom quarter
  gaApplyChromosome(battlePoolA[battleChromA], 1, 0.18f);
  gaApplyChromosome(battlePoolB[battleChromB], 2, 0.82f);
  tft.fillRect(0, GRID_Y, TFT_WIDTH, TFT_HEIGHT-GRID_Y, COL_DEAD);
  drawGrid();
  resetSimState();
}

// ── Battle end-of-round fitness ───────────────────────────────────────────────
uint8_t battleWinner() {
  uint32_t a=0, b=0;
  for (int r=0; r<ROWS; r++)
    for (int c=0; c<COLS; c++) {
      if (grid[r][c]==1) a++;
      if (grid[r][c]==2) b++;
    }
  if (a>b) return 1;
  if (b>a) return 2;
  return 0; // draw
}

// ── Congratulations screen (millis overflow = 49 days achieved!) ──────────────
void showCongratulations() {
  tft.fillScreen(TFT_BLACK);
  int midX = TFT_WIDTH/2;

  // Flash the border a few times
  for (int i=0; i<3; i++) {
    tft.drawRect(0, 0, TFT_WIDTH, TFT_HEIGHT, TFT_GOLD);
    delay(300);
    tft.drawRect(0, 0, TFT_WIDTH, TFT_HEIGHT, TFT_BLACK);
    delay(300);
  }
  tft.drawRect(0, 0, TFT_WIDTH, TFT_HEIGHT, TFT_GOLD);
  tft.drawRect(1, 1, TFT_WIDTH-2, TFT_HEIGHT-2, TFT_GOLD);

  tft.setTextDatum(MC_DATUM);

  tft.setTextColor(TFT_GOLD, TFT_BLACK);
  tft.setTextSize(2);
  tft.drawString("YOU DID IT!", midX, 55);

  tft.drawFastHLine(10, 72, TFT_WIDTH-20, TFT_GOLD);

  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(1);
  tft.drawString("Congratulations!", midX, 90);
  tft.drawString("You have been running", midX, 106);
  tft.drawString("Conway's Game of Life", midX, 118);
  tft.drawString("for 49 days straight.", midX, 130);

  tft.drawFastHLine(10, 142, TFT_WIDTH-20, TFT_GOLD);

  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.drawString("You have officially", midX, 158);
  tft.drawString("completed the game.", midX, 170);

  tft.drawFastHLine(10, 182, TFT_WIDTH-20, TFT_GOLD);

  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.drawString("The GA has now evolved", midX, 198);
  tft.drawString("for", midX, 210);

  // Work out roughly how many epochs ran
  char buf[40];
  uint32_t totalEpochs = soloEpoch + battleEpochA + battleEpochB;
  snprintf(buf, sizeof(buf), "%lu total epochs.", totalEpochs);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString(buf, midX, 222);

  tft.drawFastHLine(10, 234, TFT_WIDTH-20, TFT_GOLD);

  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.drawString("press any button", midX, 252);
  tft.drawString("to start over", midX, 264);

  drawArrow(midX-35, 295, TFT_GOLD);
  drawArrow(midX+35, 295, TFT_GOLD);

  waitForAnyPress();

  // Full reset — back to the very beginning
  gaInitPool(soloPool);
  gaInitPool(battlePoolA);
  gaInitPool(battlePoolB);
  soloChrom=0;  soloEpoch=0;  soloBest=0;
  battleChromA=0; battleChromB=0;
  battleEpochA=0; battleEpochB=0;
  battleBestA=0;  battleBestB=0;
  lastMillis=0;

  tft.fillScreen(TFT_BLACK);
  showWelcome();
  showModeSelect();
  drawHUD();
  if (gameMode==MODE_SOLO) startSoloRun();
  else                     startBattleRun();
}

// ── Arduino entry points ──────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  pinMode(BACKLIGHT_PIN, OUTPUT); digitalWrite(BACKLIGHT_PIN, HIGH);
  pinMode(BTN_A, INPUT_PULLUP);
  pinMode(BTN_B, INPUT_PULLUP);

  tft.init();
  tft.setRotation(0);
  tft.fillScreen(TFT_BLACK);

  randomSeed(analogRead(0)^analogRead(1)^micros());

  gaInitPool(soloPool);
  gaInitPool(battlePoolA);
  gaInitPool(battlePoolB);

  showWelcome();
  showModeSelect();
  drawHUD();

  if (gameMode==MODE_SOLO)   startSoloRun();
  else                       startBattleRun();
}

void loop() {
  uint32_t now = millis();

  // ── 49-day achievement: detect millis() overflow ──────────────────────────
  if (now < lastMillis) {
    // millis() has wrapped — 49 days achieved!
    showCongratulations();
    return;
  }
  lastMillis = now;

  // Both buttons held → pause
  if (digitalRead(BTN_A)==LOW && digitalRead(BTN_B)==LOW) {
    uint32_t held=millis();
    while (digitalRead(BTN_A)==LOW && digitalRead(BTN_B)==LOW) {
      if (millis()-held>=1000) { doPause(); lastBtnA=lastBtnB=millis(); return; }
      delay(10);
    }
    lastBtnA=lastBtnB=millis();
  }

  // Single button A — colour cycle
  if (digitalRead(BTN_A)==LOW && digitalRead(BTN_B)==HIGH && (now-lastBtnA)>DEBOUNCE_MS) {
    lastBtnA=now;
    if (gameMode==MODE_SOLO) cycleSoloColour();
    else                     cycleBattleColour();
  }

  // Single button B — skip
  if (digitalRead(BTN_B)==LOW && digitalRead(BTN_A)==HIGH && (now-lastBtnB)>DEBOUNCE_MS) {
    lastBtnB=now;
    forceEnd=true;
  }

  // ── Step simulation ───────────────────────────────────────────────────────
  if (gameMode==MODE_SOLO) soloStep();
  else                     battleStep();
  drawHUD();

  // ── End of run ────────────────────────────────────────────────────────────
  if (forceEnd || staleCount>=STALE_LIMIT || prevCells[0]==0) {

    if (gameMode==MODE_SOLO) {
      uint32_t fit=(uint32_t)(FIT_GEN_WEIGHT*(float)generation +
                              FIT_SPREAD_WEIGHT*maxSpreadEver);
      soloPool[soloChrom].fitness=fit;
      if (fit>soloBest) soloBest=fit;

      if (!forceEnd) showSoloSplash(generation, maxSpreadEver);

      soloChrom++;
      if (soloChrom>=GA_POP_SIZE) {
        gaEvolve(soloPool, soloEpoch, soloBest);
        soloChrom=0;
      }
      startSoloRun();

    } else {
      // Battle fitness: winner gets generation count, loser gets half
      uint8_t winner=battleWinner();
      uint32_t fitA = (winner==1) ? generation : (winner==2) ? generation/2 : generation*3/4;
      uint32_t fitB = (winner==2) ? generation : (winner==1) ? generation/2 : generation*3/4;
      battlePoolA[battleChromA].fitness=fitA;
      battlePoolB[battleChromB].fitness=fitB;
      if (fitA>battleBestA) battleBestA=fitA;
      if (fitB>battleBestB) battleBestB=fitB;

      if (!forceEnd) showBattleSplash(winner);

      battleChromA++;
      if (battleChromA>=GA_POP_SIZE) {
        gaEvolve(battlePoolA, battleEpochA, battleBestA);
        battleChromA=0;
      }
      battleChromB++;
      if (battleChromB>=GA_POP_SIZE) {
        gaEvolve(battlePoolB, battleEpochB, battleBestB);
        battleChromB=0;
      }
      startBattleRun();
    }
  }

  delay(FRAME_DELAY_MS);
}
