// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      snes_dsp1.c
//      Purpose :   DSP-1, a chip in some cartridges that does sums for turning and perspective
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      It is a small processor (NEC's uPD77C25) with a program of the console maker's in it. That isn't here : what each of its
//      commands does is. It is sent a byte for the command, then words (low byte first), and then its answers are read.
//
//      Numbers are 16 bits, with 15 after the point, and an angle is 65536 for a whole turn. Sums are done just as the chip does,
//      with what is lost at each step, as games compare the answers. A number with an exponent is c x 2^e : _Normalise() moves c up
//      until it is big. The chip's tables are worked out here.
//

#include <string.h>
#include <math.h>
#include "snes_module.h"

#define MOST_WORDS      (1024)
#define READY           (0x80)

static int16_t sines[256 + 64],turns[256],inverses[128 + 1],roots[64 + 2];
static uint8_t in[16];
static int16_t out[MOST_WORDS];
static int command,inWanted,inCount,outWanted,outCount;                             // In bytes. command is -1 when it waits for one

#define MUL(a,b)        (((int)(a) * (int)(b)) >> 15)

// *******************************************************************************************
//
//                                      Its sums
//
// *******************************************************************************************

static void _MakeTables(void) {
    for (int i = 0;i < 320;i++) {
        const int v = (int)floor(32768.0 * sin(i * M_PI / 128.0) + 0.5);
        sines[i] = (v > 32767) ? 32767 : v;
    }
    for (int i = 0;i < 256;i++) turns[i] = (int)(i * M_PI + 0.5);
    for (int i = 0;i <= 128;i++) { const int v = (int)(536870912.0 / (0x4000 + i * 128) + 0.5);inverses[i] = (v > 32767) ? 32767 : v; }
    for (int i = 0;i < 66;i++) { const int v = (int)(32768.0 * sqrt(i / 64.0) + 0.5);roots[i] = (v > 32767) ? 32767 : v; }
}

static int16_t _Sin(int16_t a) {
    if (a == -32768) return 0;
    if (a < 0) return -_Sin(-a);
    const int s = sines[a >> 8] + MUL(turns[a & 0xFF],sines[64 + (a >> 8)]);
    return (s > 32767) ? 32767 : s;
}

static int16_t _Cos(int16_t a) {
    if (a == -32768) return -32768;
    if (a < 0) a = -a;
    const int s = sines[64 + (a >> 8)] - MUL(turns[a & 0xFF],sines[a >> 8]);
    return (s < -32768) ? -32767 : s;
}

static void _Inverse(int16_t c,int16_t e,int16_t *ic,int16_t *ie) {
    if (c == 0) { *ic = 0x7FFF;*ie = 0x002F;return; }
    int sign = 1;
    if (c < 0) { if (c < -32767) c = -32767;c = -c;sign = -1; }
    while (c < 0x4000) { c <<= 1;e--; }
    if (c == 0x4000) {
        if (sign == 1) *ic = 0x7FFF; else { *ic = -0x4000;e--; }
    } else {
        int16_t i = inverses[(c - 0x4000) >> 7];
        i = (i + MUL(-i,MUL(c,i))) << 1;                                            // Nearer, twice
        i = (i + MUL(-i,MUL(c,i))) << 1;
        *ic = i * sign;
    }
    *ie = 1 - e;
}

/**
 * @brief      How many places a number (of 15 bits and a sign) can go up.
 */
static int _Spare(int m) {
    int e = 0;
    for (int i = 0x4000;i != 0 && ((m & i) != 0) == (m < 0);i >>= 1) e++;
    return e;
}

static void _Normalise(int16_t m,int16_t *c,int16_t *e) { const int n = _Spare(m);*c = m * (1 << n);*e -= n; }

static void _NormaliseDouble(int32_t product,int16_t *c,int16_t *e) {
    const int n = product & 0x7FFF;
    const int16_t m = product >> 15;
    int by = _Spare(m);
    if (by < 15) *c = (by > 0) ? m * (1 << by) + (n >> (15 - by)) : m;
    else {
        for (int i = 0x4000;i != 0 && ((n & i) != 0) == (m < 0);i >>= 1) by++;
        *c = (by > 15) ? n << (by - 15) : m * 32768 + n;
    }
    *e = by;
}

static int16_t _Truncate(int16_t c,int e) {
    if (e > 0) return (c > 0) ? 32767 : (c < 0) ? -32767 : 0;
    return (e < -15) ? (c < 0 ? -1 : 0) : c >> -e;
}

static inline int16_t _Down(int16_t c,int by) { return (by > 15) ? (c < 0 ? -1 : 0) : c >> by; }

// *******************************************************************************************
//
//                                      Perspective
//
// *******************************************************************************************

static int16_t sinAas,cosAas,sinAzs,cosAzs,sinAZS,cosAZS;                           // The angles of the view, and with it kept from the horizon
static int16_t secC1,secE1,secC2,secE2;
static int16_t nx,ny,nz,gx,gy,gz,cLes,eLes,gLes,planeC,planeE,centreX,centreY,centreZ,vOffset;

static void _Parameter(const int16_t *p) {                                          // Where from, how far, and which way
    static const int16_t most[16] = { 0x38B4,0x38B7,0x38BA,0x38BE,0x38C0,0x38C4,0x38C7,0x38CA,0x38CE,0x38D0,0x38D4,0x38D7,0x38DA,0x38DD,0x38E0,0x38E4 };
    const int16_t lfe = p[3],les = p[4],aas = p[5];
    int16_t azs = p[6],kept = azs,c,e;
    sinAas = _Sin(aas);cosAas = _Cos(aas);sinAzs = _Sin(azs);cosAzs = _Cos(azs);
    nx = MUL(sinAzs,-sinAas);ny = MUL(sinAzs,cosAas);nz = MUL(cosAzs,0x7FFF);
    centreX = p[0] + MUL(lfe,nx);centreY = p[1] + MUL(lfe,ny);centreZ = p[2] + MUL(lfe,nz);
    gx = centreX - MUL(les,nx);gy = centreY - MUL(les,ny);gz = centreZ - MUL(les,nz);
    eLes = 0;_Normalise(les,&cLes,&eLes);gLes = les;
    e = 0;_Normalise(centreZ,&c,&e);planeC = c;planeE = e;
    int16_t limit = most[-e & 15];
    if (kept < 0) { limit = -limit;if (kept < limit + 1) kept = limit + 1; } else if (kept > limit) kept = limit;
    sinAZS = _Sin(kept);cosAZS = _Cos(kept);
    _Inverse(cosAZS,0,&secC1,&secE1);
    _Normalise(MUL(c,secC1),&c,&e);e += secE1;
    c = MUL(_Truncate(c,e),sinAZS);
    centreX += MUL(c,sinAas);centreY -= MUL(c,cosAas);
    int16_t vof = 0;
    if (azs != kept || azs == limit) {                                              // Past the horizon
        if (azs == -32768) azs = -32767;
        c = azs - limit;
        if (c >= 0) c--;
        const int16_t aux = ~(c << 2);
        c = MUL(aux,0x14AC);c = MUL(c,aux) + 0x6488;                                // (The start of tan's series)
        vof -= MUL(MUL(c,aux),les);
        c = MUL(aux,aux);
        const int16_t more = MUL(c,0x0A26) + 0x277A;                                // and of sec's
        cosAZS += MUL(MUL(c,more),cosAZS);
    }
    vOffset = MUL(les,cosAZS);
    int16_t cosec;
    _Inverse(sinAZS,0,&cosec,&e);
    _Normalise(vOffset,&c,&e);_Normalise(MUL(c,cosec),&c,&e);
    if (c == -32768) { c >>= 1;e++; }
    out[0] = vof;out[1] = _Truncate(-c,e);out[2] = centreX;out[3] = centreY;
    _Inverse(cosAZS,0,&secC2,&secE2);
}

static void _Raster(int16_t vs) {                                                   // Mode 7's four numbers for a line
    int16_t c,e;
    _Inverse(MUL(vs,sinAzs) + vOffset,7,&c,&e);
    e += planeE;
    const int16_t c1 = MUL(c,planeC);
    int16_t e1 = e + secE2;
    _Normalise(c1,&c,&e);c = _Truncate(c,e);
    out[0] = MUL(c,cosAas);out[2] = MUL(c,sinAas);
    _Normalise(MUL(c1,secC2),&c,&e1);c = _Truncate(c,e1);
    out[1] = MUL(c,-sinAas);out[3] = MUL(c,cosAas);
}

static void _Project(const int16_t *p) {                                            // Where a place is on the screen, and how big
    int16_t px,py,pz,ex,ey,ez,c,e,e2,e4 = 0,e6 = 0,e7 = 0;
    _NormaliseDouble((int32_t)p[0] - gx,&px,&ex);_NormaliseDouble((int32_t)p[1] - gy,&py,&ey);_NormaliseDouble((int32_t)p[2] - gz,&pz,&ez);
    px >>= 1;ex--;py >>= 1;ey--;pz >>= 1;ez--;
    int ref = (ex < ey) ? ex : ey;
    if (ez < ref) ref = ez;
    px = _Down(px,ex - ref);py = _Down(py,ey - ref);pz = _Down(pz,ez - ref);
    const int16_t distance = (int16_t)-MUL(px,nx) + (int16_t)-MUL(py,ny) + (int16_t)-MUL(pz,nz);
    int32_t far = distance;
    ref = 16 - ref;
    if (ref >= 0) far = (int32_t)((uint32_t)far << ref); else far >>= -ref;
    if (far == -1) far = 0;
    far >>= 1;
    _NormaliseDouble((uint16_t)gLes + far,&c,&e2);e2 = 15 - e2;
    int16_t inverse;
    _Inverse(c,0,&inverse,&e4);
    const int16_t c2 = MUL(inverse,cLes);
    int16_t s = MUL(px,MUL(cosAas,0x7FFF)) + MUL(py,MUL(sinAas,0x7FFF));
    _Normalise(MUL(s,c2),&c,&e7);out[0] = _Truncate(c,eLes - e2 + ref + e7);
    s = MUL(px,MUL(cosAzs,-sinAas)) + MUL(py,MUL(cosAzs,cosAas)) + MUL(pz,MUL(-sinAzs,0x7FFF));
    _Normalise(MUL(s,c2),&c,&e6);out[1] = _Truncate(c,eLes - e2 + ref + e6);
    e = e4;_Normalise(c2,&c,&e);out[2] = _Truncate(c,e + eLes - e2 - 7);
}

static void _Target(int16_t h,int16_t v) {                                          // The other way : what is at a place on the screen
    int16_t c,e;
    _Inverse(MUL(v,sinAzs) + vOffset,8,&c,&e);
    e += planeE;
    const int16_t c1 = MUL(c,planeC);
    int16_t e1 = e + secE1;
    h = (int16_t)(h * 256);v = (int16_t)(v * 256);
    _Normalise(c1,&c,&e);c = MUL(_Truncate(c,e),h);
    out[0] = centreX + MUL(c,cosAas);out[1] = centreY - MUL(c,sinAas);
    _Normalise(MUL(c1,secC1),&c,&e1);c = MUL(_Truncate(c,e1),v);
    out[0] += MUL(c,-sinAas);out[1] += MUL(c,cosAas);
}

// *******************************************************************************************
//
//                                      Turning
//
// *******************************************************************************************

static int16_t attitudes[3][3][3];

static void _Attitude(int which,const int16_t *p) {
    int16_t (*m)[3] = attitudes[which];
    const int16_t s = p[0] >> 1,sz = _Sin(p[1]),cz = _Cos(p[1]),sy = _Sin(p[2]),cy = _Cos(p[2]),sx = _Sin(p[3]),cx = _Cos(p[3]);
    const int ssz = MUL(s,sz),scz = MUL(s,cz);
    m[0][0] = MUL(scz,cy);m[0][1] = -MUL(ssz,cy);m[0][2] = MUL(s,sy);
    m[1][0] = MUL(ssz,cx) + MUL(MUL(scz,sx),sy);m[1][1] = MUL(scz,cx) - MUL(MUL(ssz,sx),sy);m[1][2] = -MUL(MUL(s,sx),cy);
    m[2][0] = MUL(ssz,sx) - MUL(MUL(scz,cx),sy);m[2][1] = MUL(scz,sx) + MUL(MUL(ssz,cx),sy);m[2][2] = MUL(MUL(s,cx),cy);
}

static void _Objective(int which,const int16_t *p) {
    for (int i = 0;i < 3;i++) { const int16_t *m = attitudes[which][i];out[i] = MUL(p[0],m[0]) + MUL(p[1],m[1]) + MUL(p[2],m[2]); }
}

static void _Subjective(int which,const int16_t *p) {
    int16_t (*m)[3] = attitudes[which];
    for (int i = 0;i < 3;i++) out[i] = MUL(p[0],m[0][i]) + MUL(p[1],m[1][i]) + MUL(p[2],m[2][i]);
}

static void _Polar(const int16_t *p) {
    int16_t x = p[3],y = p[4],z = p[5],s = _Sin(p[0]),c = _Cos(p[0]),t;
    t = MUL(y,s) + MUL(x,c);y = MUL(y,c) - MUL(x,s);x = t;
    s = _Sin(p[1]);c = _Cos(p[1]);
    t = MUL(x,s) + MUL(z,c);x = MUL(x,c) - MUL(z,s);z = t;
    s = _Sin(p[2]);c = _Cos(p[2]);
    t = MUL(z,s) + MUL(y,c);z = MUL(z,c) - MUL(y,s);y = t;
    out[0] = x;out[1] = y;out[2] = z;
}

static void _Gyrate(const int16_t *p) {
    int16_t secC,secE,c,e,sine;
    const int16_t sy = _Sin(p[2]),cy = _Cos(p[2]),u = p[3],f = p[4];
    _Inverse(_Cos(p[1]),0,&secC,&secE);
    _NormaliseDouble(u * cy - f * sy,&c,&e);
    e = secE - e;_Normalise(MUL(c,secC),&c,&e);
    out[0] = p[0] + _Truncate(c,e);
    out[1] = p[1] + MUL(u,sy) + MUL(f,cy);
    _NormaliseDouble(u * cy + f * sy,&c,&e);
    e = secE - e;_Normalise(_Sin(p[1]),&sine,&e);
    const int16_t tangent = MUL(secC,sine);
    _Normalise(-MUL(c,tangent),&c,&e);
    out[2] = p[2] + _Truncate(c,e) + p[5];
}

static int16_t _Distance(const int16_t *p) {
    const int32_t square = p[0] * p[0] + p[1] * p[1] + p[2] * p[2];
    if (square == 0) return 0;
    int16_t c,e;
    _NormaliseDouble(square,&c,&e);
    if (e & 1) c >>= 1;
    const int at = c >> 9;
    return (((roots[at + 1] - roots[at]) * (c & 0x1FF) >> 9) + roots[at]) >> (e >> 1);
}

// *******************************************************************************************
//
//                                      Its commands
//
// *******************************************************************************************

/**
 * @brief      The commands, by their low 6 bits. Several do the same, and a few do nothing that is known.
 */
static const struct { uint8_t does,in;uint16_t out; } commands[64] = {              // The first that does it, and how many words
    { 0x00,2,1 },{ 0x01,4,0 },{ 0x02,7,4 },{ 0x03,3,3 },{ 0x04,2,2 },{ 0x01,4,0 },{ 0x06,3,3 },{ 0x0F,1,1 },
    { 0x08,3,2 },{ 0x0D,3,3 },{ 0x0A,1,4 },{ 0x0B,3,1 },{ 0x0C,3,2 },{ 0x0D,3,3 },{ 0x0E,2,2 },{ 0x0F,1,1 },
    { 0x10,2,2 },{ 0x11,4,0 },{ 0x02,7,4 },{ 0x13,3,3 },{ 0x14,6,3 },{ 0x11,4,0 },{ 0x06,3,3 },{ 0x1F,1,1024 },
    { 0x18,4,1 },{ 0x1D,3,3 },{ 0x0A,1,4 },{ 0x1B,3,1 },{ 0x1C,6,3 },{ 0x1D,3,3 },{ 0x0E,2,2 },{ 0x1F,1,1024 },
    { 0x20,2,1 },{ 0x21,4,0 },{ 0x02,7,4 },{ 0x23,3,3 },{ 0x04,2,2 },{ 0x21,4,0 },{ 0x06,3,3 },{ 0x2F,1,1 },
    { 0x28,3,1 },{ 0x2D,3,3 },{ 0x0A,1,4 },{ 0x2B,3,1 },{ 0x0C,3,2 },{ 0x2D,3,3 },{ 0x0E,2,2 },{ 0x2F,1,1 },
    { 0x10,2,2 },{ 0x01,4,0 },{ 0x02,7,4 },{ 0x03,3,3 },{ 0x14,6,3 },{ 0x01,4,0 },{ 0x06,3,3 },{ 0x1F,1,1024 },
    { 0x38,4,1 },{ 0x0D,3,3 },{ 0x0A,1,4 },{ 0x0B,3,1 },{ 0x1C,6,3 },{ 0x0D,3,3 },{ 0x0E,2,2 },{ 0x1F,1,1024 }
};

static void _Do(void) {
    int16_t p[8];
    for (int i = 0;i < 8;i++) p[i] = in[i * 2] | (in[i * 2 + 1] << 8);
    const int does = commands[command].does,which = does >> 4;
    switch (does) {
        case 0x00: out[0] = MUL(p[0],p[1]);break;
        case 0x20: out[0] = MUL(p[0],p[1]) + 1;break;
        case 0x10: _Inverse(p[0],p[1],&out[0],&out[1]);break;
        case 0x04: out[0] = MUL(_Sin(p[0]),p[1]);out[1] = MUL(_Cos(p[0]),p[1]);break;
        case 0x08: { const uint32_t s = (uint32_t)(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]) << 1;out[0] = s;out[1] = s >> 16;break; }
        case 0x18: case 0x38: out[0] = ((p[0] * p[0] + p[1] * p[1] + p[2] * p[2] - p[3] * p[3]) >> 15) + (does == 0x38);break;
        case 0x28: out[0] = _Distance(p);break;
        case 0x0C: { const int s = _Sin(p[0]),c = _Cos(p[0]);out[0] = MUL(p[2],s) + MUL(p[1],c);out[1] = MUL(p[2],c) - MUL(p[1],s);break; }
        case 0x1C: _Polar(p);break;
        case 0x14: _Gyrate(p);break;
        case 0x02: _Parameter(p);break;
        case 0x0A: _Raster(p[0]);break;
        case 0x06: _Project(p);break;
        case 0x0E: _Target(p[0],p[1]);break;
        case 0x01: case 0x11: case 0x21: _Attitude(which,p);break;
        case 0x0D: case 0x1D: case 0x2D: _Objective(which,p);break;
        case 0x03: case 0x13: case 0x23: _Subjective(which,p);break;
        case 0x0B: case 0x1B: case 0x2B: { const int16_t *m = attitudes[which][0];out[0] = (p[0] * m[0] + p[1] * m[1] + p[2] * m[2]) >> 15;break; }
        case 0x0F: out[0] = 0;break;                                                // Its memory is good.
        case 0x2F: out[0] = 0x100;break;                                            // How much there is
        case 0x1F: memset(out,0,sizeof(out));break;                                 // Its table : no game wants it
    }
}

static void _Write(uint8_t d) {
    if (command >= 0 && commands[command].does == 0x0A && outWanted > 0 && outCount < outWanted) { outCount++;return; }
    if (command < 0 || inCount >= inWanted) {                                       // A new one, even if there was more to read
        if (d & 0xC0) { command = -1;inWanted = inCount = outWanted = outCount = 0;return; }
        command = d;inWanted = commands[d].in * 2;inCount = outWanted = outCount = 0;
        return;
    }
    in[inCount++] = d;
    if (inCount == inWanted) { _Do();outWanted = commands[command].out * 2;outCount = 0;if (outWanted == 0) command = -1; }
}

static uint8_t _Read(void) {
    if (outCount >= outWanted) return 0x80;
    const uint8_t d = out[outCount >> 1] >> ((outCount & 1) * 8);
    if (++outCount == outWanted) {
        if (commands[command].does == 0x0A) {                                       // It goes on, with the next line.
            const int16_t line = (int16_t)(in[0] | (in[1] << 8)) + 1;
            in[0] = line;in[1] = line >> 8;
            _Raster(line);outCount = 0;
        } else { command = -1;outWanted = outCount = 0; }
    }
    return d;
}

/**
 * @brief      Where it is. -1 : not here. 0 is its data, and 1 its status.
 */
static int _Where(uint32_t a) {
    const int bank = (a >> 16) & 0x7F,at = a & 0xFFFF;
    if (cart.map == CAR_HIROM) return (bank < 0x20 && at >= 0x6000 && at < 0x8000) ? (at >= 0x7000) : -1;
    if (cart.romSize > 0x100000) return (bank >= 0x60 && bank < 0x70 && at < 0x8000) ? (at >= 0x4000) : -1;
    return (bank >= 0x20 && bank < 0x40 && at >= 0x8000) ? (at >= 0xC000) : -1;
}

static int _ReadAt(uint32_t a) { const int w = _Where(a);return (w < 0) ? -1 : (w == 1) ? READY : _Read(); }
static bool _WriteAt(uint32_t a,uint8_t d) { const int w = _Where(a);if (w == 0) _Write(d);return w >= 0; }

static void _Reset(void) {
    _MakeTables();
    command = -1;inWanted = inCount = outWanted = outCount = 0;memset(attitudes,0,sizeof(attitudes));
}

static void _Map(void) {                                                            // So that its addresses come here
    for (uint32_t p = 0;p < 2048;p++) if (_Where(p << C816_PAGE_BITS) >= 0) mchReads[p].base = mchWrites[p].base = 0;
}

const CARCHIP dsp1Chip = { _Reset,_ReadAt,_WriteAt,NULL,NULL,_Map };
