// visuals.h — все визуалы. Локальный рендер + переключение на Stick.
// ESP32-C3: RISC-V без FPU → тяжёлые float-анимации оптимизированы под integer.
// Требует: u8g2 объявлен, enum VisualType объявлен, coproc.h подключён.

#ifndef VISUALS_H
#define VISUALS_H

#include <math.h>
#include <stdint.h>

// ============ Extern declarations from main .ino ============
extern bool useCoprocessor;
extern bool coprocOnline;
extern VisualType visualType;
extern void drawCoprocFrame();

// ============ Флаг: рендерить на Stick ============
// Определение в главном .ino. В coproc.h — extern.

// ============ Общие переменные ============
int animSpeed = 3;
int32_t mandelZoomFP = 32, mandelCxFP = -2048, mandelCyFP = 0;
uint32_t lastMandel = 0;
float juliaAngle = 0;
int32_t jCx = 0, jCy = 0;
uint32_t lastJulia = 0;
static int8_t sinTbl[256];
static bool sinTblReady = false;
uint32_t plasmaPhase = 0;
uint32_t lastPlasma = 0;
static uint8_t fireBuf[64][128];
uint32_t lastFire = 0;
bool fireInited = false;
#define NUM_STARS 70
struct Star { int16_t x, y; int16_t z; };
Star starsArr[NUM_STARS];
uint32_t lastStars = 0;
bool starsInited = false;
#define MATRIX_COLS 21
struct MatrixCol { int y; int speed; int len; };
MatrixCol matrixArr[MATRIX_COLS];
uint32_t lastMatrix = 0;
bool matrixInited = false;
uint32_t lastWaves = 0;
float wavePhaseA = 0;
uint32_t lastTunnel = 0;
float tunnelPhase = 0;

#define LIFE_W 32
#define LIFE_H 16
uint8_t lifeGrid[LIFE_W][LIFE_H];
uint8_t lifeNext[LIFE_W][LIFE_H];
uint32_t lastLife = 0;
int lifeDelay = 200;

// ============ Быстрая целочисленная математика (для C3 без FPU) ============
// Целочисленный sqrt через метод Ньютона. Для n <= ~5120 сходится за ~8-10 итераций.
// На RV32IM (C3) деление — аппаратное, так что это быстрее, чем sqrtf().
static inline int fastSqrt(int n) {
    if (n <= 0) return 0;
    if (n < 4) return 1;
    int x = n;
    int y = (x + 1) >> 1;
    while (y < x) { x = y; y = (x + n / x) >> 1; }
    return x;
}

// Возвращает угол в [0, 255] для [0, 2π). Разрешение ~1.4°, как у atan2f()*32.
// Октат-аппроксимация: max ошибка ~3-4° — для визуала незаметно.
static inline uint8_t fastAtan2_256(int y, int x) {
    if (x == 0) {
        if (y == 0) return 0;
        return y > 0 ? 64 : 192;
    }
    int ax = x < 0 ? -x : x;
    int ay = y < 0 ? -y : y;
    uint8_t angle;
    if (ax >= ay) {
        angle = (uint8_t)((ay * 32) / ax);           // 0..32
        if (x < 0) angle = 128 - angle;
    } else {
        angle = (uint8_t)(64 - (ax * 32) / ay);      // 32..64
        if (x < 0) angle = 128 - angle;
    }
    if (y < 0) angle = (uint8_t)(256 - angle);
    return angle;
}

// ============ Локальные функции ============
void initSinTbl() {
    if (sinTblReady) return;
    for (int i = 0; i < 256; i++) sinTbl[i] = (int8_t)(sinf(i * 6.2832f / 256.0f) * 127.0f);
    sinTblReady = true;
}

void animMandelZoomLocal(unsigned long now) {
    if (now - lastMandel < (unsigned long)(250 / animSpeed)) return;
    lastMandel = now;
    mandelZoomFP = mandelZoomFP + (mandelZoomFP >> 7);
    if (mandelZoomFP > 8192) { mandelZoomFP = 32; mandelCxFP = -2048; mandelCyFP = 0; }
    const int MAX_ITER = 15;
    u8g2.firstPage();
    do {
        for (int py = 0; py < 64; py++) {
            for (int px = 0; px < 128; px++) {
                int32_t x0 = (int32_t)(((int32_t)(px - 64) * 4 * 4096) / mandelZoomFP) + mandelCxFP;
                int32_t y0 = (int32_t)(((int32_t)(py - 32) * 4 * 4096) / mandelZoomFP) + mandelCyFP;
                int32_t x = 0, y = 0; int iter = 0;
                while (iter < MAX_ITER) {
                    int32_t x2 = (int32_t)(((int64_t)x * x) >> 12);
                    int32_t y2 = (int32_t)(((int64_t)y * y) >> 12);
                    if (x2 + y2 > (4 << 12)) break;
                    int32_t xt = x2 - y2 + x0;
                    y = 2 * (int32_t)(((int64_t)x * y) >> 12) + y0;
                    x = xt; iter++;
                }
                if (iter < MAX_ITER) u8g2.drawPixel(px, py);
            }
            yield();   // feed WDT на ESP32
        }
    } while (u8g2.nextPage());
}

void animJuliaMorphLocal(unsigned long now) {
    if (now - lastJulia < (unsigned long)(80 / animSpeed)) return;
    lastJulia = now;
    juliaAngle += 0.04f; if (juliaAngle > 6.2832f) juliaAngle -= 6.2832f;
    jCx = (int32_t)(cosf(juliaAngle) * 0.7885f * 4096.0f);
    jCy = (int32_t)(sinf(juliaAngle) * 0.7885f * 4096.0f);
    const int MAX_ITER = 15;
    u8g2.firstPage();
    do {
        for (int py = 0; py < 64; py++) {
            for (int px = 0; px < 128; px++) {
                int32_t x = (int32_t)(((int32_t)(px - 64) * 4 * 4096) / 32);
                int32_t y = (int32_t)(((int32_t)(py - 32) * 4 * 4096) / 32);
                int iter = 0;
                while (iter < MAX_ITER) {
                    int32_t x2 = (int32_t)(((int64_t)x * x) >> 12);
                    int32_t y2 = (int32_t)(((int64_t)y * y) >> 12);
                    if (x2 + y2 > (4 << 12)) break;
                    int32_t xt = x2 - y2 + jCx;
                    y = 2 * (int32_t)(((int64_t)x * y) >> 12) + jCy;
                    x = xt; iter++;
                }
                if (iter < MAX_ITER) u8g2.drawPixel(px, py);
            }
            yield();
        }
    } while (u8g2.nextPage());
}

void animPlasmaLocal(unsigned long now) {
    initSinTbl();
    if (now - lastPlasma < (unsigned long)(50 / animSpeed)) return;
    lastPlasma = now;
    plasmaPhase += 4;
    u8g2.firstPage();
    do {
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 128; x++) {
                int t1 = (x + plasmaPhase) & 255;
                int t2 = (y * 2 + plasmaPhase) & 255;
                int t3 = ((x + y) + (plasmaPhase >> 1)) & 255;
                int t4 = (((x*x)>>5) + ((y*y)>>4) + plasmaPhase) & 255;
                int v = sinTbl[t1] + sinTbl[t2] + sinTbl[t3] + sinTbl[t4];
                if (v > 0) u8g2.drawPixel(x, y);
            }
            yield();
        }
    } while (u8g2.nextPage());
}

void initFire() {
    memset(fireBuf, 0, sizeof(fireBuf));
    for (int x = 0; x < 128; x++) fireBuf[63][x] = 255;
    fireInited = true;
}

void animFireLocal(unsigned long now) {
    if (!fireInited) initFire();
    if (now - lastFire < (unsigned long)(60 / animSpeed)) return;
    lastFire = now;
    for (int x = 0; x < 128; x++) if (random(0,100) < 50) fireBuf[63][x] = 200 + random(0, 55);
    for (int y = 62; y >= 0; y--)
        for (int x = 0; x < 128; x++) {
            int xl = (x-1) & 127, xr = (x+1) & 127;
            int sum = fireBuf[y+1][xl] + fireBuf[y+1][x] + fireBuf[y+1][xr];
            int v = (sum/3) - random(0,4);
            fireBuf[y][x] = (v < 0) ? 0 : (uint8_t)v;
        }
    u8g2.firstPage();
    do {
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 128; x++) if (fireBuf[y][x] > 130) u8g2.drawPixel(x, y);
            yield();
        }
    } while (u8g2.nextPage());
}

void initStars() {
    for (int i = 0; i < NUM_STARS; i++) {
        starsArr[i].x = random(-64, 65);
        starsArr[i].y = random(-32, 33);
        starsArr[i].z = random(1, 100);
    }
    starsInited = true;
}

void animStarsLocal(unsigned long now) {
    if (!starsInited) initStars();
    if (now - lastStars < (unsigned long)(33 / animSpeed)) return;
    lastStars = now;
    for (int i = 0; i < NUM_STARS; i++) {
        starsArr[i].z -= 3;
        if (starsArr[i].z <= 0) {
            starsArr[i].x = random(-64, 65);
            starsArr[i].y = random(-32, 33);
            starsArr[i].z = 100;
        }
    }
    u8g2.firstPage();
    do {
        for (int i = 0; i < NUM_STARS; i++) {
            int z = starsArr[i].z; if (z < 1) z = 1;
            int sx = (int)starsArr[i].x * 64 / z + 64;
            int sy = (int)starsArr[i].y * 32 / z + 32;
            if (sx < 0 || sx >= 128 || sy < 0 || sy >= 64) continue;
            if (z > 60) u8g2.drawPixel(sx, sy);
            else if (z > 30) u8g2.drawBox(sx, sy, 2, 2);
            else u8g2.drawBox(sx - 1, sy - 1, 3, 3);
        }
    } while (u8g2.nextPage());
}

void initMatrix() {
    for (int i = 0; i < MATRIX_COLS; i++) {
        matrixArr[i].y = random(-40, 10);
        matrixArr[i].speed = 1 + random(0, 3);
        matrixArr[i].len = 6 + random(0, 8);
    }
    matrixInited = true;
}

void animMatrixLocal(unsigned long now) {
    if (!matrixInited) initMatrix();
    if (now - lastMatrix < (unsigned long)(60 / animSpeed)) return;
    lastMatrix = now;
    for (int i = 0; i < MATRIX_COLS; i++) {
        matrixArr[i].y += matrixArr[i].speed;
        if (matrixArr[i].y - matrixArr[i].len > 64) {
            matrixArr[i].y = -random(0, 30);
            matrixArr[i].speed = 1 + random(0, 3);
            matrixArr[i].len = 6 + random(0, 8);
        }
    }
    u8g2.firstPage();
    do {
        for (int i = 0; i < MATRIX_COLS; i++) {
            int x = i * 6 + 2;
            int head = matrixArr[i].y, len = matrixArr[i].len;
            for (int k = 0; k < len; k++) {
                int y = head - k;
                if (y < 0 || y >= 64) continue;
                if (k == 0) u8g2.drawBox(x, y, 2, 2);
                else if (k < 3) { u8g2.drawPixel(x, y); u8g2.drawPixel(x+1, y); }
                else if (k < len - 1) u8g2.drawPixel(x, y);
            }
        }
    } while (u8g2.nextPage());
}

void animWavesLocal(unsigned long now) {
    initSinTbl();
    if (now - lastWaves < (unsigned long)(100 / animSpeed)) return;
    lastWaves = now;
    wavePhaseA += 0.15f;
    u8g2.firstPage();
    do {
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 128; x++) {
                int dx1 = x - 30, dy1 = y - 32;
                int dx2 = x - 98, dy2 = y - 32;
                int d1 = (dx1<0?-dx1:dx1) + (dy1<0?-dy1:dy1);
                int d2 = (dx2<0?-dx2:dx2) + (dy2<0?-dy2:dy2);
                int i1 = (int)(d1 * 8 + wavePhaseA * 40) & 255;
                int i2 = (int)(d2 * 8 + wavePhaseA * 40) & 255;
                int v = sinTbl[i1] + sinTbl[i2];
                if (v > 60) u8g2.drawPixel(x, y);
            }
            yield();
        }
    } while (u8g2.nextPage());
}

// Туннель: переписан на integer-математику для ESP32-C3 (нет FPU).
// Внешний вид тот же: XOR от dist*3+phase и ang*8, бит 4 → чёрный/белый.
void animTunnelLocal(unsigned long now) {
    if (now - lastTunnel < (unsigned long)(60 / animSpeed)) return;
    lastTunnel = now;
    tunnelPhase += 0.08f;
    int phaseInt = (int)(tunnelPhase * 100.0f);
    u8g2.firstPage();
    do {
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 128; x++) {
                int dx = x - 64, dy = y - 32;
                int dist = fastSqrt(dx*dx + dy*dy);
                uint8_t ang = fastAtan2_256(dy, dx);
                int v = (dist * 3 + phaseInt) ^ ((int)ang * 8);
                if ((v & 16) == 0) u8g2.drawPixel(x, y);
            }
            yield();
        }
    } while (u8g2.nextPage());
}

void initLife() {
    for (int x = 0; x < LIFE_W; x++)
        for (int y = 0; y < LIFE_H; y++)
            lifeGrid[x][y] = (random(0,100) < 35) ? 1 : 0;
}

void stepLife() {
    for (int x = 0; x < LIFE_W; x++) {
        for (int y = 0; y < LIFE_H; y++) {
            int n = 0;
            for (int dx = -1; dx <= 1; dx++)
                for (int dy = -1; dy <= 1; dy++) {
                    if (dx == 0 && dy == 0) continue;
                    n += lifeGrid[(x+dx+LIFE_W) % LIFE_W][(y+dy+LIFE_H) % LIFE_H];
                }
            if (lifeGrid[x][y]) lifeNext[x][y] = (n == 2 || n == 3) ? 1 : 0;
            else lifeNext[x][y] = (n == 3) ? 1 : 0;
        }
    }
    memcpy(lifeGrid, lifeNext, sizeof(lifeGrid));
}

void animLifeLocal(unsigned long now) {
    if (now - lastLife < (unsigned long)(lifeDelay / animSpeed)) return;
    lastLife = now;
    stepLife();
    static int lastAlive = -1;
    static int stagnant = 0;
    int alive = 0;
    for (int x = 0; x < LIFE_W; x++)
        for (int y = 0; y < LIFE_H; y++)
            if (lifeGrid[x][y]) alive++;
    if (lastAlive >= 0) {
        if (abs(alive - lastAlive) < 3) {
            stagnant++;
            if (stagnant >= 10) {
                for (int x = 0; x < LIFE_W; x++)
                    for (int y = 0; y < LIFE_H; y++)
                        if (random(0, 100) < 12) lifeGrid[x][y] ^= 1;
                stagnant = 0;
                lastAlive = -1;
            }
        } else stagnant = 0;
    }
    if (lastAlive != -1) lastAlive = alive;
    u8g2.firstPage();
    do {
        for (int x = 0; x < LIFE_W; x++)
            for (int y = 0; y < LIFE_H; y++)
                if (lifeGrid[x][y]) u8g2.drawBox(x*4, y*4, 3, 3);
    } while (u8g2.nextPage());
}

// ============ 10. 3D Куб (Wireframe Cube) ============
float cubeAx = 0.0f, cubeAy = 0.0f, cubeAz = 0.0f;

void animCubeLocal(unsigned long now) {
    (void)now;
    static const int8_t verts[8][3] = {
        {-1,-1,-1}, { 1,-1,-1}, { 1, 1,-1}, {-1, 1,-1},
        {-1,-1, 1}, { 1,-1, 1}, { 1, 1, 1}, {-1, 1, 1}
    };
    static const uint8_t edges[12][2] = {
        {0,1},{1,2},{2,3},{3,0},
        {4,5},{5,6},{6,7},{7,4},
        {0,4},{1,5},{2,6},{3,7}
    };
    float sx = sinf(cubeAx), cx = cosf(cubeAx);
    float sy = sinf(cubeAy), cy = cosf(cubeAy);
    float sz = sinf(cubeAz), cz = cosf(cubeAz);
    int px[8], py[8];
    for (int i = 0; i < 8; i++) {
        float x = verts[i][0], y = verts[i][1], z = verts[i][2];
        // Rotate X
        float y1 = y * cx - z * sx;
        float z1 = y * sx + z * cx;
        // Rotate Y
        float x2 = x * cy + z1 * sy;
        float z2 = -x * sy + z1 * cy;
        // Rotate Z
        float x3 = x2 * cz - y1 * sz;
        float y3 = x2 * sz + y1 * cz;
        float persp = 44.0f / (3.1f + z2);
        px[i] = 64 + (int)lroundf(x3 * persp);
        py[i] = 32 + (int)lroundf(y3 * persp);
    }
    cubeAx += 0.025f;
    cubeAy += 0.035f;
    cubeAz += 0.018f;

    u8g2.firstPage();
    do {
        for (int i = 0; i < 12; i++) {
            u8g2.drawLine(px[edges[i][0]], py[edges[i][0]], px[edges[i][1]], py[edges[i][1]]);
        }
    } while (u8g2.nextPage());
}

// ============ Единая точка входа ============
uint32_t lastCoprocFrame = 0;

void animTick(unsigned long now) {
    uint32_t frameInterval = (useCoprocessor && coprocOnline) ? 40 : 16;
    if (now - lastCoprocFrame < frameInterval) return;
    lastCoprocFrame = now;

    // Если Stick онлайн и разрешён — берём кадр у него
    if (useCoprocessor && coprocOnline) {
        if (coproc_request_visual((uint8_t)visualType)) {
            drawCoprocFrame();
            return;
        }
    }

    // Локальный рендер
    switch (visualType) {
        case VIS_MANDEL_ZOOM: animMandelZoomLocal(now); break;
        case VIS_JULIA_MORPH: animJuliaMorphLocal(now); break;
        case VIS_PLASMA:      animPlasmaLocal(now);     break;
        case VIS_FIRE:        animFireLocal(now);       break;
        case VIS_STARS:       animStarsLocal(now);      break;
        case VIS_MATRIX:      animMatrixLocal(now);     break;
        case VIS_WAVES:       animWavesLocal(now);      break;
        case VIS_TUNNEL:      animTunnelLocal(now);     break;
        case VIS_LIFE:        animLifeLocal(now);       break;
        case VIS_CUBE:        animCubeLocal(now);       break;
    }
}

void animReset() {
    if (visualType == VIS_MANDEL_ZOOM) { mandelZoomFP = 32; mandelCxFP = -2048; mandelCyFP = 0; }
    else if (visualType == VIS_JULIA_MORPH) juliaAngle = 0;
    else if (visualType == VIS_FIRE) fireInited = false;
    else if (visualType == VIS_STARS) starsInited = false;
    else if (visualType == VIS_MATRIX) matrixInited = false;
    else if (visualType == VIS_LIFE) initLife();
    else if (visualType == VIS_PLASMA) plasmaPhase = 0;
    else if (visualType == VIS_WAVES) wavePhaseA = 0;
    else if (visualType == VIS_TUNNEL) tunnelPhase = 0;
    else if (visualType == VIS_CUBE) { cubeAx = 0.0f; cubeAy = 0.0f; cubeAz = 0.0f; }
}

#endif