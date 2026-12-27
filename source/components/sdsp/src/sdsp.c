// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      sdsp.c
//      Purpose :   S-DSP, the sound chip : eight voices, noise and an echo
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      It makes a sample each 32 of the SPC700's cycles, so about 32000 a second. Here up to BLOCK are made at once, a voice at a
//      time, which is much quicker. The machine has it make those before now when a register is used, so a change is at the right
//      sample. What isn't as it is in the chip is what happens inside a sample : in which cycle of the 32 each thing is read.
//
//      A voice : its samples are in blocks of 16, packed in 9 bytes (BRR). 16 are unpacked at once, after the last three of the
//      block before, as each sample that is heard is made from four. Its volume (the envelope) is 11 bits, and goes up and down at
//      one of 32 rates : each is so many samples, counted by one counter for them all.
//

#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "sdsp_module.h"

#define BLOCK           (32)                                                        // Samples at once, at most
#define COUNTER         (30720)                                                     // The rates' counter goes round in this many
#define KEY_DELAY       (5)                                                         // Samples of silence after a voice is started

enum { R_MVOLL = 0x0C,R_EFB = 0x0D,R_MVOLR = 0x1C,R_EVOLL = 0x2C,R_PMON = 0x2D,R_EVOLR = 0x3C,R_NON = 0x3D,R_KON = 0x4C,R_EON = 0x4D,
       R_KOFF = 0x5C,R_DIR = 0x5D,R_FLG = 0x6C,R_ESA = 0x6D,R_ENDX = 0x7C,R_EDL = 0x7D };
enum { V_VOLL,V_VOLR,V_PITCHL,V_PITCHH,V_SRCN,V_ADSR1,V_ADSR2,V_GAIN,V_ENVX,V_OUTX };

enum { RELEASE,ATTACK,DECAY,SUSTAIN };

typedef struct {
    int16_t buffer[3 + 16];                                                         // The last three, and a block
    int32_t at;                                                                     // Where it is in it, with 12 bits after the point
    uint16_t address;                                                               // Of the block in the buffer
    uint8_t header;                                                                 // Its first byte
    int env,mode;
    int delay;                                                                      // Until it starts
    bool isLoaded;
} VOICE;

static uint8_t *memory;
static uint8_t regs[128];
static VOICE voices[SDSP_VOICES];
static int64_t sample = 0;
static int counter = 0;                                                             // Goes down
static int keyOn = 0;                                                               // Voices to be started at the next even sample
static int muted = 0;
static uint32_t noise = 0x4000;
static int echoAt = 0,echoLength = 4;
static int16_t history[2][16];                                                      // The echo's last 8, twice, so that they are together
static int historyAt = 0;

static int16_t gauss[512];
static const uint16_t periods[32] = { 0,2048,1536,1280,1024,768,640,512,384,320,256,192,160,128,96,80,64,48,40,32,24,20,16,12,10,8,6,5,4,3,2,1 };
static const uint16_t offsets[32] = { 1,0,1040,536,0,1040,536,0,1040,536,0,1040,536,0,1040,536,0,1040,536,0,1040,536,0,1040,536,0,1040,536,0,1040,0,0 };

static inline int _Clamp(int v) { return (v > 32767) ? 32767 : (v < -32768) ? -32768 : v; }

/**
 * @brief      How many samples there are until a rate next does something : 1 is this one.
 */
static int KEEPINRAM(_Until)(int rate,int count) {
    if (rate == 0) return 0x7FFFFFFF;
    return (count + offsets[rate]) % periods[rate] + 1;
}

/**
 * @brief      The table that the four samples are multiplied by. It is a part of a wave (sin x / x) under a window, and each four
 *             that are used together are made to add up to 2048.
 */
static void _MakeGauss(void) {
    static double t[512];
    for (int n = 0;n < 512;n++) {
        const double k = n + 0.5;
        const double window = 1.0 + (cos(M_PI * k * 2.0 / 1023.0) - 1.0) * 0.5 + (cos(M_PI * k * 4.0 / 1023.0) - 1.0) * 0.08;
        t[511 - n] = sin(M_PI * k * 1.28 / 1024.0) * window / k;
    }
    for (int p = 0;p < 128;p++) {
        const int four[4] = { p,p + 256,511 - p,255 - p };
        const double all = t[four[0]] + t[four[1]] + t[four[2]] + t[four[3]];
        for (int i = 0;i < 4;i++) gauss[four[i]] = (int)(t[four[i]] * 2048.0 / all + 0.5);
    }
}

// *******************************************************************************************
//
//                                          A voice
//
// *******************************************************************************************

/**
 * @brief      Unpack the block at its address, after the last three samples.
 */
static void KEEPINRAM(_Unpack)(VOICE *v) {
    const uint8_t *from = memory + v->address;
    uint8_t wrapped[9];
    if (v->address > 0x10000 - 9) { for (int i = 0;i < 9;i++) wrapped[i] = memory[(v->address + i) & 0xFFFF];from = wrapped; }
    v->header = from[0];
    const int shift = from[0] >> 4,filter = (from[0] >> 2) & 3;
    int16_t *to = v->buffer;
    to[0] = to[16];to[1] = to[17];to[2] = to[18];
    int old = to[2],older = to[1];
    to += 3;
    for (int i = 0;i < 16;i++) {
        int s = (i & 1) ? (int)((uint32_t)from[1 + (i >> 1)] << 28) >> 28 : (int8_t)from[1 + (i >> 1)] >> 4;
        s = (shift <= 12) ? (int)((uint32_t)s << shift) >> 1 : (s < 0) ? -2048 : 0;
        switch (filter) {
            case 1: s += old + ((-old) >> 4);break;
            case 2: s += old * 2 + ((-old * 3) >> 5) - older + (older >> 4);break;
            case 3: s += old * 2 + ((-old * 13) >> 6) - older + ((older * 3) >> 4);break;
        }
        s = _Clamp(s);
        s = (int16_t)(s << 1) >> 1;                                                 // 15 bits
        older = old;old = s;*to++ = s;
    }
    v->isLoaded = true;
}

static void KEEPINRAM(_NextBlock)(VOICE *v,int n,bool isHeard) {
    if (v->header & 1) {
        const uint16_t entry = (regs[R_DIR] << 8) + regs[(n << 4) + V_SRCN] * 4;
        v->address = memory[(uint16_t)(entry + 2)] | (memory[(uint16_t)(entry + 3)] << 8);
        regs[R_ENDX] |= 1 << n;
    } else v->address += 9;
    if (isHeard) _Unpack(v); else { v->header = memory[v->address];v->isLoaded = false; }
    if ((v->header & 3) == 1) { v->env = 0;v->mode = RELEASE; }                     // The last block of one that doesn't repeat isn't heard.
}

/**
 * @brief      How fast the envelope is changing.
 */
static inline int _Rate(const VOICE *v,const uint8_t *r) {
    if (v->mode == RELEASE) return 31;
    if (!(r[V_ADSR1] & 0x80)) return (r[V_GAIN] & 0x80) ? r[V_GAIN] & 31 : 31;
    return (v->mode == ATTACK) ? (r[V_ADSR1] & 15) * 2 + 1 : (v->mode == DECAY) ? ((r[V_ADSR1] >> 3) & 14) + 16 : r[V_ADSR2] & 31;
}

/**
 * @brief      The envelope's next value.
 */
static void KEEPINRAM(_Envelope)(VOICE *v,const uint8_t *r) {
    int e = v->env;
    if (v->mode == RELEASE) { e -= 8;v->env = (e < 0) ? 0 : e;return; }
    if (r[V_ADSR1] & 0x80) {
        if (v->mode == ATTACK) {
            e += ((r[V_ADSR1] & 15) == 15) ? 1024 : 32;
            if (e > 0x7DF) { v->mode = DECAY;if (e > 0x7FF) e = 0x7FF; }
        } else {
            e -= ((e - 1) >> 8) + 1;
            if (e < 0) e = 0;
            if (v->mode == DECAY && (e >> 8) <= (r[V_ADSR2] >> 5)) v->mode = SUSTAIN;
        }
    } else {
        const int gain = r[V_GAIN];
        if (!(gain & 0x80)) e = gain * 16;
        else switch ((gain >> 5) & 3) {
            case 0: e -= 32;break;
            case 1: e -= ((e - 1) >> 8) + 1;break;
            case 2: e += 32;break;
            case 3: e += (e < 0x600) ? 32 : 8;break;
        }
        e = (e < 0) ? 0 : (e > 0x7FF) ? 0x7FF : e;
        if (v->mode == ATTACK && e > 0x7DF) v->mode = DECAY;
    }
    v->env = e;
}

static void KEEPINRAM(_Start)(VOICE *v,int n) {
    const uint16_t entry = (regs[R_DIR] << 8) + regs[(n << 4) + V_SRCN] * 4;
    v->address = memory[entry] | (memory[(uint16_t)(entry + 1)] << 8);
    memset(v->buffer,0,sizeof(v->buffer));
    _Unpack(v);
    v->at = 3 << 12;                                                                // The first that is heard is made from its first four.
}

/**
 * @brief      Some samples of a voice.
 *
 * @param      out     What it sounds like, before its volume. In : the voice before's, for its pitch to be changed by
 * @param[in]  noises  The noise
 *
 * @return     false if there was no sound (out isn't changed)
 */
static bool KEEPINRAM(_Voice)(int n,int count,const int32_t *before,const int16_t *noises,int32_t *out) {
    VOICE *v = &voices[n];
    uint8_t *r = regs + (n << 4);
    const int pitch = (r[V_PITCHL] | (r[V_PITCHH] << 8)) & 0x3FFF;
    const bool isModulated = n > 0 && (regs[R_PMON] & (1 << n)),isNoise = regs[R_NON] & (1 << n);
    int i = 0;
    while (v->delay > 0 && i < count) {                                             // It is starting
        out[i++] = 0;
        if (--v->delay == 0) { _Start(v,n);v->env = 0; }
    }
    if (i == 0 && v->env == 0 && v->mode == RELEASE) {                              // Silent, but it goes on being read
        v->at += pitch * count;
        while (v->at >= (16 << 12)) { v->at -= 16 << 12;_NextBlock(v,n,false); }
        r[V_ENVX] = r[V_OUTX] = 0;
        return false;
    }
    if (!v->isLoaded) _Unpack(v);
    int until = _Until(_Rate(v,r),counter - i);
    int s = 0;
    for (;i < count;i++) {
        if (isNoise) s = noises[i];
        else {
            const int16_t *from = v->buffer + (v->at >> 12);
            const int part = (v->at >> 4) & 0xFF;
            s = (gauss[255 - part] * from[0]) >> 10;
            s += (gauss[511 - part] * from[1]) >> 10;
            s += (gauss[256 + part] * from[2]) >> 10;
            s = (int16_t)s;
            s += (gauss[part] * from[3]) >> 10;
            s = _Clamp(s) & ~1;
        }
        s = ((s * v->env) >> 11) & ~1;
        out[i] = s;
        if (--until == 0) {
            const int mode = v->mode;
            _Envelope(v,r);
            const int rate = _Rate(v,r);
            until = (mode == v->mode) ? (rate == 0 ? 0x7FFFFFFF : periods[rate]) : _Until(rate,(counter - i - 1 + COUNTER) % COUNTER);
        }
        int step = pitch;
        if (isModulated) { step += ((before[i] >> 5) * pitch) >> 10;step = (step < 0) ? 0 : (step > 0x3FFF) ? 0x3FFF : step; }
        v->at += step;
        if (v->at >= (16 << 12)) { v->at -= 16 << 12;_NextBlock(v,n,true);if (v->env == 0) until = 1; }
    }
    r[V_ENVX] = v->env >> 4;r[V_OUTX] = s >> 8;
    return true;
}

// *******************************************************************************************
//
//                                      All of them
//
// *******************************************************************************************

static void KEEPINRAM(_Echo)(int32_t (*in)[2],int32_t (*mix)[2],int count) {
    int c[8];
    for (int i = 0;i < 8;i++) c[i] = (int8_t)regs[(i << 4) + 15];
    const int feedback = (int8_t)regs[R_EFB],volume[2] = { (int8_t)regs[R_EVOLL],(int8_t)regs[R_EVOLR] };
    const bool canWrite = !(regs[R_FLG] & 0x20);
    for (int i = 0;i < count;i++) {
        const uint16_t where = (regs[R_ESA] << 8) + echoAt;
        historyAt = (historyAt + 1) & 7;
        for (int s = 0;s < 2;s++) {
            uint8_t *m = memory + (uint16_t)(where + s * 2);
            int16_t *h = history[s] + historyAt;
            h[0] = h[8] = (int16_t)(m[0] | (m[1] << 8)) >> 1;
            h++;                                                                    // The oldest
            int f = (h[0] * c[0]) >> 6;
            f += (h[1] * c[1]) >> 6;f += (h[2] * c[2]) >> 6;f += (h[3] * c[3]) >> 6;
            f += (h[4] * c[4]) >> 6;f += (h[5] * c[5]) >> 6;f += (h[6] * c[6]) >> 6;
            f = _Clamp((int16_t)f + (int16_t)((h[7] * c[7]) >> 6)) & ~1;
            mix[i][s] += (f * volume[s]) >> 7;
            if (canWrite) {
                const int w = _Clamp(_Clamp(in[i][s]) + ((f * feedback) >> 7)) & ~1;
                m[0] = w;m[1] = w >> 8;
            }
        }
        if (echoAt == 0) { echoLength = (regs[R_EDL] & 15) * 2048;if (echoLength == 0) echoLength = 4; }
        echoAt += 4;
        if (echoAt >= echoLength) echoAt = 0;
    }
}

static void KEEPINRAM(_Make)(int count) {
    int32_t mix[BLOCK][2],echo[BLOCK][2],voice[2][BLOCK];
    int16_t noises[BLOCK],stereo[BLOCK * 2];
    memset(mix,0,sizeof(mix[0]) * count);memset(echo,0,sizeof(echo[0]) * count);

    if (!(sample & 1)) {                                                            // Voices start and stop at even samples.
        for (int n = 0;n < SDSP_VOICES;n++) {
            if (keyOn & (1 << n)) { VOICE *v = &voices[n];v->delay = KEY_DELAY;v->env = 0;v->mode = ATTACK;regs[R_ENDX] &= ~(1 << n); }
            if (regs[R_KOFF] & (1 << n)) voices[n].mode = RELEASE;
        }
        keyOn = 0;
    }
    if (regs[R_FLG] & 0x80) for (int n = 0;n < SDSP_VOICES;n++) { voices[n].env = 0;voices[n].mode = RELEASE; }

    int until = _Until(regs[R_FLG] & 31,counter);
    for (int i = 0;i < count;i++) {
        noises[i] = (int16_t)(noise << 1);
        if (--until == 0) { noise = (((noise << 13) ^ (noise << 14)) & 0x4000) | (noise >> 1);until = periods[regs[R_FLG] & 31]; }
    }

    memset(voice[1],0,sizeof(voice[1]));
    for (int n = 0;n < SDSP_VOICES;n++) {
        int32_t *out = voice[n & 1];
        const uint8_t *r = regs + (n << 4);
        if (!_Voice(n,count,voice[(n & 1) ^ 1],noises,out)) {
            if (n < 7 && (regs[R_PMON] & (2 << n))) memset(out,0,sizeof(voice[0]));
            continue;
        }
        if (muted & (1 << n)) continue;
        const int left = (int8_t)r[V_VOLL],right = (int8_t)r[V_VOLR];
        if (regs[R_EON] & (1 << n)) for (int i = 0;i < count;i++) {
            const int l = (out[i] * left) >> 7,q = (out[i] * right) >> 7;
            mix[i][0] += l;mix[i][1] += q;echo[i][0] += l;echo[i][1] += q;
        } else for (int i = 0;i < count;i++) { mix[i][0] += (out[i] * left) >> 7;mix[i][1] += (out[i] * right) >> 7; }
    }
    const int left = (int8_t)regs[R_MVOLL],right = (int8_t)regs[R_MVOLR];
    for (int i = 0;i < count;i++) { mix[i][0] = (_Clamp(mix[i][0]) * left) >> 7;mix[i][1] = (_Clamp(mix[i][1]) * right) >> 7; }
    _Echo(echo,mix,count);
    const bool isQuiet = regs[R_FLG] & 0x40;
    for (int i = 0;i < count;i++) for (int s = 0;s < 2;s++) stereo[i * 2 + s] = isQuiet ? 0 : _Clamp(mix[i][s]);
    counter -= count;
    if (counter < 0) counter += COUNTER;
    sample += count;
    SDSPOutput(stereo,count);
}

void KEEPINRAM(SDSPRunTo)(int64_t to) {
    while (sample < to) {
        int count = (to - sample > BLOCK) ? BLOCK : (int)(to - sample);
        if (count > 1 && keyOn != 0 && (sample & 1)) count = 1;                     // (To the next even one)
        if (count > counter + 1) count = counter + 1;
        _Make(count);
    }
}

// *******************************************************************************************
//
//                                      Its registers
//
// *******************************************************************************************

uint8_t KEEPINRAM(SDSPRead)(int reg) { return regs[reg & 0x7F]; }
uint8_t SDSPPeek(int reg) { return regs[reg & 0x7F]; }
int64_t KEEPINRAM(SDSPSample)(void) { return sample; }
void SDSPSetMuted(int v) { muted = v; }

void KEEPINRAM(SDSPWrite)(int reg,uint8_t data) {
    if (reg & 0x80) return;
    regs[reg] = data;
    if (reg == R_KON) keyOn = data;
    if (reg == R_ENDX) regs[R_ENDX] = 0;                                            // Whatever is written
}

void SDSPReset(void) {
    memset(regs,0,sizeof(regs));memset(voices,0,sizeof(voices));memset(history,0,sizeof(history));
    regs[R_FLG] = 0xE0;regs[R_ENDX] = 0xFF;
    counter = 0;keyOn = 0;noise = 0x4000;echoAt = 0;echoLength = 4;historyAt = 0;
}

void SDSPInitialise(uint8_t *m) { memory = m;_MakeGauss();SDSPReset(); }
