// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      snes_sound.c
//      Purpose :   The sound chip's samples, on their way to the loudspeaker
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      The chip makes about 32040 a second, and they wait in a ring. The sound's own task (AUDFill) wants another number, usually
//      48000, so each that it has is worked out from the four around it. It goes slightly quicker or slower to keep the ring about
//      as full as it should be, as the machine's clock and the sound's aren't the same.
//

#include <stdlib.h>
#include "common_module.h"
#include "sdsp_module.h"
#include "snes_module.h"
#ifndef RUNTIME
#include "esp_heap_caps.h"
#endif

#define RING            (8192)                                                      // Samples, a power of 2
#define BEHIND_MS       (45)                                                        // More than two frames
#define MOST_MS         (130)                                                       // Any more, and miss some out
#define PART_BITS       (16)
#define MOST_CHANGE     (0.01f)
#define SLOW_CHANGE     (0.05f)                                                     // The same, when it can't keep up
#define SLOW            (0.97f)                                                     // Slower than this, it can't keep up
#define SLOWEST         (0.5f)                                                      // The sound goes no lower than this
#define FASTEST         (1.5f)                                                      // After a stop, it soon forgets that it caught up

#define GET(v)          __atomic_load_n(&(v),__ATOMIC_ACQUIRE)
#define SET(v,n)        __atomic_store_n(&(v),n,__ATOMIC_RELEASE)

typedef struct { int16_t left,right; } STEREO;

static STEREO *ring = NULL;
static uint32_t in = 0,out = 0;                                                     // Ever
static uint32_t part = 0,step = 1 << PART_BITS;                                     // Between two of them, and to the next
static int rate = 48000;
static STEREO last[4];                                                              // It is between the middle two

bool AUDInitialise(int sampleRate) {
    #ifdef RUNTIME
    ring = malloc(RING * sizeof(STEREO));
    #else
    ring = heap_caps_malloc(RING * sizeof(STEREO),MALLOC_CAP_SPIRAM);
    #endif
    rate = sampleRate;step = (uint32_t)(((uint64_t)MCH_SOUND_RATE << PART_BITS) / rate);
    return ring != NULL;
}

void KEEPINRAM(SDSPOutput)(const int16_t *stereo,int count) {
    if (ring == NULL || in - GET(out) + count > RING) return;                       // (Full : it is running flat out.)
    uint32_t to = in;
    for (;count > 0;count--,stereo += 2) ring[to++ % RING] = (STEREO){ stereo[0],stereo[1] };
    SET(in,to);
}

static inline int _Between(int a,int b,int c,int d,int t) {                         // t is 0 to 32767, from b to c
    const int c1 = (c - a) >> 1,c2 = a - ((5 * b) >> 1) + 2 * c - (d >> 1),c3 = ((d - a) >> 1) + ((3 * (b - c)) >> 1);
    int v = (int)(((int64_t)c3 * t) >> 15) + c2;
    v = (int)(((int64_t)v * t) >> 15) + c1;
    v = (int)(((int64_t)v * t) >> 15) + b;
    return (v > 32767) ? 32767 : (v < -32768) ? -32768 : v;
}

static bool _Next(int16_t *stereo,uint32_t by) {
    while (part >= 1 << PART_BITS) {
        if (out == GET(in)) return false;
        last[0] = last[1];last[1] = last[2];last[2] = last[3];last[3] = ring[out % RING];
        SET(out,out + 1);part -= 1 << PART_BITS;
    }
    const int t = part >> (PART_BITS - 15);
    stereo[0] = _Between(last[0].left,last[1].left,last[2].left,last[3].left,t);
    stereo[1] = _Between(last[0].right,last[1].right,last[2].right,last[3].right,t);
    part += by;
    return true;
}

int AUDTake(int16_t *stereo,int most) {
    int count = 0;
    while (count < most && _Next(stereo,step)) { stereo += 2;count++; }
    return count;
}

/**
 * @brief      Fill the display's sound buffer. If the machine is too slow (the Super FX on the board), it is played as slowly as it is made, so it is
 *             lower but doesn't break up.
 */
void AUDFill(int16_t *stereo,int frames) {
    static float average = 0.0f,left = 0.0f,right = 0.0f,latest = 1.0f,speed = 1.0f;
    static uint32_t inBefore = 0;
    static bool isWaiting = true;
    const int usual = MCH_SOUND_RATE * BEHIND_MS / 1000;
    const int ready = GET(in) - out;
    if (ready > MCH_SOUND_RATE * MOST_MS / 1000) { SET(out,out + ready - usual);average = usual; } // Faster than real
    if (isWaiting && ready >= usual) { isWaiting = false;average = usual; }
    average += ((float)ready - average) * 0.02f;
    const uint32_t inNow = GET(in);
    const float made = (float)(inNow - inBefore) * (1 << PART_BITS) / ((float)frames * step);
    inBefore = inNow;
    if (!isWaiting) {                                                               // Twice smoothed, as it is made in bursts
        latest += (made - latest) * 8.0f * frames / rate;
        latest = (latest > FASTEST) ? FASTEST : latest;
        speed += (latest - speed) * 8.0f * frames / rate;
    }
    const bool isSlow = speed < SLOW;
    const float most = isSlow ? SLOW_CHANGE : MOST_CHANGE;
    float change = (average - usual) / usual * most * 2;
    change = (change > most) ? most : (change < -most) ? -most : change;
    const uint32_t by = (float)step * (1.0f + change) * (!isSlow ? 1.0f : (speed < SLOWEST) ? SLOWEST : speed);
    for (;frames > 0;frames--,stereo += 2) {
        if (!isWaiting && _Next(stereo,by)) { left = stereo[0];right = stereo[1];continue; }
        isWaiting = true;left *= 0.995f;right *= 0.995f;                            // (Stopped : it goes quietly.)
        stereo[0] = left;stereo[1] = right;
    }
}
