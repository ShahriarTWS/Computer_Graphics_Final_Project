// ============================================================
//  A Day in the Life of a CSE Student  -  C++ / OpenGL / FreeGLUT
//  Fully automatic, endlessly looping animated short film.
//  No keyboard, no mouse: it starts playing the moment it launches.
//
//  Build (Code::Blocks): link  freeglut  opengl32  glu32   (Windows)
//  Build (Linux):  g++ main.cpp -o film -lGL -lGLU -lglut
//  Render MP4 (optional):
//    g++ main.cpp -DRENDER -o film -lGL -lGLU -lglut
//    ./film | ffmpeg -f rawvideo -pix_fmt rgb24 -s 1000x600 -r 60 -i - -vf vflip -c:v libx264 -pix_fmt yuv420p film.mp4
//    (Windows: also add _setmode(_fileno(stdout), _O_BINARY); with <io.h> and <fcntl.h>)
//
//  Improvements (Remotion-style): frame-exact single timeline, interpolate()/spring(),
//  overlapping scene transitions (fade / slide / wipe / zoom), animated captions,
//  deterministic film grain, optional frame export.
// ============================================================
#include <GL/glut.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>

const float W = 1000.0f, H = 600.0f, PI = 3.14159265f;
const int FPS = 60;

// Active viewport in window pixels (updated by reshape).
int gVX = 0, gVY = 0, gVW = 1000, gVH = 600;

// ---------- global animation state (used by every scene) ----------
float gT = 0;        // local time inside current scene (seconds)
float gDur = 1;      // duration of the current scene
float gClock = 0;    // global timeline time, for looping effects (blinks, sway)

// ---------- math helpers ----------
inline float clampf(float v, float a, float b)
{
    return v < a ? a : (v > b ? b : v);
}
inline float lerpf(float a, float b, float t)
{
    return a + (b - a) * t;
}
// progress of time t between a and b, 0..1, eased (smoothstep)
inline float prog(float t, float a, float b)
{
    float x = clampf((t - a) / (b - a), 0, 1);
    return x * x * (3 - 2 * x);
}
// linear progress (no easing)
inline float lin(float t, float a, float b)
{
    return clampf((t - a) / (b - a), 0, 1);
}
inline float rad(float d)
{
    return d * PI / 180.0f;
}

// ---------- Remotion-style easing / interpolate / spring ----------
inline float easeOutCubic(float x)
{
    x = clampf(x, 0, 1);
    float u = 1 - x;
    return 1 - u * u * u;
}
inline float easeInOutCubic(float x)
{
    x = clampf(x, 0, 1);
    return x < 0.5f ? 4 * x * x * x : 1 - powf(-2 * x + 2, 3) / 2;
}
inline float easeOutBack(float x)
{
    x = clampf(x, 0, 1);
    const float c1 = 1.70158f, c3 = c1 + 1;
    float u = x - 1;
    return 1 + c3 * u * u * u + c1 * u * u;
}
// interpolate(v, [in0,in1], [out0,out1]) with clamped extrapolation and optional easing
inline float interpolate(float v, float in0, float in1, float out0, float out1, float (*ease)(float) = nullptr)
{
    float k = clampf((v - in0) / (in1 - in0), 0, 1);
    if (ease) k = ease(k);
    return out0 + (out1 - out0) * k;
}
// spring(): analytic damped spring going 0 -> 1 (t in seconds). Low damping = bouncy.
inline float spring(float t, float damping = 10, float stiffness = 100, float mass = 1)
{
    if (t <= 0) return 0;
    float w0 = sqrtf(stiffness / mass), z = damping / (2 * sqrtf(stiffness * mass));
    if (z < 1)
    {
        float wd = w0 * sqrtf(1 - z * z);
        return 1 - expf(-z * w0 * t) * (cosf(wd * t) + z * w0 / wd * sinf(wd * t));
    }
    return 1 - expf(-w0 * t) * (1 + w0 * t);
}

// ---------- colour / primitives ----------
float gC[4] = {1, 1, 1, 1};                       // last colour set (used for automatic shading)
inline void col(float r, float g, float b, float a = 1)
{
    gC[0] = r;
    gC[1] = g;
    gC[2] = b;
    gC[3] = a;
    glColor4f(r, g, b, a);
}
inline void shade(float k)
{
    glColor4f(fminf(1, gC[0] * k), fminf(1, gC[1] * k), fminf(1, gC[2] * k), gC[3]);    // current colour x k
}

// rect(): flat colour with a soft top-light / bottom-shadow gradient (gives every surface depth)
inline void rect(float x, float y, float w, float h)
{
    glBegin(GL_QUADS);
    if (w < 3 || h < 3)
    {
        glVertex2f(x, y);
        glVertex2f(x + w, y);
        glVertex2f(x + w, y + h);
        glVertex2f(x, y + h);
    }
    else
    {
        shade(0.88f);
        glVertex2f(x, y);
        glVertex2f(x + w, y);
        shade(1.07f);
        glVertex2f(x + w, y + h);
        glVertex2f(x, y + h);
    }
    glEnd();
    glColor4f(gC[0], gC[1], gC[2], gC[3]);
}
// vertical gradient rectangle: bottom colour -> top colour
inline void rectGrad(float x, float y, float w, float h,
                     float r1, float g1, float b1, float r2, float g2, float b2)
{
    glBegin(GL_QUADS);
    col(r1, g1, b1);
    glVertex2f(x, y);
    glVertex2f(x + w, y);
    col(r2, g2, b2);
    glVertex2f(x + w, y + h);
    glVertex2f(x, y + h);
    glEnd();
}
// ellipse(): spherical shading (light from upper-left)
inline void ellipse(float x, float y, float rx, float ry, int seg = 28)
{
    glBegin(GL_TRIANGLE_FAN);
    if (rx > 3)
    {
        shade(1.13f);
        glVertex2f(x - 0.25f * rx, y + 0.25f * ry);
        shade(0.86f);
    }
    else glVertex2f(x, y);
    for (int i = 0; i <= seg; i++)
    {
        float a = 2 * PI * i / seg;
        glVertex2f(x + rx * cosf(a), y + ry * sinf(a));
    }
    glEnd();
    glColor4f(gC[0], gC[1], gC[2], gC[3]);
}
inline void discFlat(float x, float y, float r, int seg = 20)       // un-shaded disc
{
    glBegin(GL_TRIANGLE_FAN);
    glVertex2f(x, y);
    for (int i = 0; i <= seg; i++)
    {
        float a = 2 * PI * i / seg;
        glVertex2f(x + r * cosf(a), y + r * sinf(a));
    }
    glEnd();
}
inline void circle(float x, float y, float r, int seg = 28)
{
    ellipse(x, y, r, r, seg);
}
inline void ring(float x, float y, float r, float w = 1.5f)
{
    glLineWidth(w);
    glBegin(GL_LINE_LOOP);
    for (int i = 0; i < 32; i++)
    {
        float a = 2 * PI * i / 32;
        glVertex2f(x + r * cosf(a), y + r * sinf(a));
    }
    glEnd();
}
inline void tri(float x1, float y1, float x2, float y2, float x3, float y3)
{
    glBegin(GL_TRIANGLES);
    glVertex2f(x1, y1);
    glVertex2f(x2, y2);
    glVertex2f(x3, y3);
    glEnd();
}
inline void quad(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4)
{
    glBegin(GL_QUADS);
    glVertex2f(x1, y1);
    glVertex2f(x2, y2);
    glVertex2f(x3, y3);
    glVertex2f(x4, y4);
    glEnd();
}
inline void line(float x1, float y1, float x2, float y2, float w = 2)
{
    glLineWidth(w);
    glBegin(GL_LINES);
    glVertex2f(x1, y1);
    glVertex2f(x2, y2);
    glEnd();
}
inline void frame(float x, float y, float w, float h, float lw = 2)
{
    glLineWidth(lw);
    glBegin(GL_LINE_LOOP);
    glVertex2f(x, y);
    glVertex2f(x + w, y);
    glVertex2f(x + w, y + h);
    glVertex2f(x, y + h);
    glEnd();
}
// rounded rectangle (centre-less, bottom-left based)
inline void rrect(float x, float y, float w, float h, float r)     // single polygon, shaded top->bottom
{
    glBegin(GL_POLYGON);
    for (int c = 0; c < 4; c++)
    {
        float cx = (c == 0 || c == 3) ? x + w - r : x + r, cy = (c < 2) ? y + h - r : y + r;
        for (int i = 0; i <= 5; i++)
        {
            float a = rad(c * 90.0f + i * 18.0f);
            float vy = cy + r * sinf(a);
            shade(0.88f + 0.19f * clampf((vy - y) / h, 0, 1));
            glVertex2f(cx + r * cosf(a), vy);
        }
    }
    glEnd();
    glColor4f(gC[0], gC[1], gC[2], gC[3]);
}
// soft contact shadow (radial gradient, black -> transparent)
inline void shadow(float x, float y, float rx, float ry, float a = 0.3f)
{
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBegin(GL_TRIANGLE_FAN);
    glColor4f(0, 0, 0, a);
    glVertex2f(x, y);
    glColor4f(0, 0, 0, 0);
    for (int i = 0; i <= 24; i++)
    {
        float an = 2 * PI * i / 24;
        glVertex2f(x + rx * cosf(an), y + ry * sinf(an));
    }
    glEnd();
    glColor4f(gC[0], gC[1], gC[2], gC[3]);
}
// cinematic film grain: seeded from the current frame, so the same frame always looks the same
inline void grain(float amount)
{
    unsigned s = (unsigned)(gClock * FPS) * 2654435761u + 12345u;
    auto rnd = [&]()
    {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return (s & 0xFFFF) / 65535.0f;
    };
    glEnable(GL_BLEND);
    glPointSize(1.6f);
    glBegin(GL_POINTS);
    for (int i = 0; i < 900; i++)
    {
        float v = rnd();
        glColor4f(v, v, v, amount);
        glVertex2f(rnd() * 1000.0f, rnd() * 600.0f);
    }
    glEnd();
    glColor4f(gC[0], gC[1], gC[2], gC[3]);
}
// a limb-like bar: from pivot (0,0) pointing DOWN with length len, thickness w
inline void limb(float len, float w)
{
    rect(-w / 2, -len, w, len);
    circle(0, 0, w / 2, 12);
}

// ---------- text (GLUT bitmap fonts) ----------
inline void text(float x, float y, const char* s, void* font = GLUT_BITMAP_HELVETICA_18)
{
    glRasterPos2f(x, y);
    for (; *s; s++) glutBitmapCharacter(font, *s);
}
inline float textW(const char* s, void* font = GLUT_BITMAP_HELVETICA_18)
{
    float w = 0;
    for (; *s; s++) w += glutBitmapWidth(font, *s);
    return w;
}
inline void textC(float cx, float y, const char* s, void* font = GLUT_BITMAP_HELVETICA_18)
{
    text(cx - textW(s, font) / 2, y, s, font);
}
// typewriter text: shows the first n characters (n can be fractional)
inline void textType(float x, float y, const char* s, float n, void* font = GLUT_BITMAP_TIMES_ROMAN_24)
{
    char buf[256];
    int len = (int)strlen(s);
    int k = (int)clampf(n, 0, (float)len);
    strncpy(buf, s, k);
    buf[k] = 0;
    text(x, y, buf, font);
}

// ---------- full-screen overlays ----------
inline void overlay(float r, float g, float b, float a)
{
    if (a <= 0) return;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    col(r, g, b, a);
    rect(0, 0, W, H);
}
// soft vignette (darker corners) for mood
inline void vignette(float strength)
{
    glBegin(GL_QUAD_STRIP);
    for (int i = 0; i <= 24; i++)
    {
        float a = 2 * PI * i / 24;
        col(0, 0, 0, 0);
        glVertex2f(500 + 380 * cosf(a), 300 + 240 * sinf(a));
        col(0, 0, 0, strength);
        glVertex2f(500 + 760 * cosf(a), 300 + 480 * sinf(a));
    }
    glEnd();
}

// ---------- reusable props ----------
// red-brick wall with mortar lines (used for Varendra University buildings)
inline void brickRect(float x, float y, float w, float h, float tint = 1.0f)
{
    col(0.64f * tint, 0.28f * tint, 0.22f * tint);
    rect(x, y, w, h);
    glEnable(GL_BLEND);
    col(0.9f, 0.82f, 0.7f, 0.35f);
    for (float yy = y + 5; yy < y + h; yy += 6) line(x, yy, x + w, yy, 1);
    int r = 0;
    for (float yy = y; yy < y + h; yy += 6, r++) for (float xx = x + (r % 2) * 7.0f; xx < x + w; xx += 14) line(xx, yy, xx, yy + 5, 1);
}
// Bangladesh flag (green field, red disc) waving on a pole
inline void drawFlag(float x, float y, float s, float t)
{
    col(0.75f, 0.75f, 0.78f);
    rect(x - 2, y, 4, 130 * s);
    col(0.9f, 0.8f, 0.3f);
    circle(x, y + 132 * s, 4);
    glBegin(GL_QUAD_STRIP);
    for (int i = 0; i <= 10; i++)
    {
        float u = i / 10.0f, w = 3.5f * s * u * sinf(t * 3 - u * 4);
        col(0.0f, 0.42f, 0.28f);
        glVertex2f(x + 2 + 62 * s * u, y + 126 * s + w);
        glVertex2f(x + 2 + 62 * s * u, y + 126 * s - 40 * s + w);
    }
    glEnd();
    col(0.85f, 0.1f, 0.18f);
    circle(x + 2 + 28 * s, y + 106 * s + 3.5f * s * 0.45f * sinf(t * 3 - 1.8f), 12 * s);
}
inline void drawMosque(float x, float y, float s, float tint)
{
    col(0.86f * tint, 0.84f * tint, 0.78f * tint);
    rect(x, y, 90 * s, 62 * s);
    ellipse(x + 45 * s, y + 62 * s, 32 * s, 30 * s);
    rect(x + 98 * s, y, 11 * s, 126 * s);
    col(0.2f * tint, 0.55f * tint, 0.5f * tint);
    ellipse(x + 103.5f * s, y + 130 * s, 9 * s, 12 * s);
    ellipse(x + 45 * s, y + 70 * s, 22 * s, 20 * s);
    col(0.9f, 0.8f, 0.3f);
    rect(x + 44 * s, y + 90 * s, 2, 12 * s);
    circle(x + 103.5f * s, y + 146 * s, 3 * s);
    col(0.3f * tint, 0.4f * tint, 0.5f * tint);
    for (int i = 0; i < 3; i++) ellipse(x + (18 + i * 26) * s, y + 24 * s, 7 * s, 11 * s);
}
// analog clock: hour (0-24 float), face radius r
inline void drawClock(float x, float y, float r, float hours)
{
    float h = fmodf(hours, 12.0f), m = (hours - floorf(hours)) * 60.0f;
    col(0.35f, 0.22f, 0.12f);
    circle(x, y, r + 5);
    col(0.98f, 0.97f, 0.92f);
    circle(x, y, r);
    col(0.15f, 0.15f, 0.15f);
    for (int i = 0; i < 12; i++)
    {
        float a = rad(i * 30.0f);
        line(x + (r - 6) * sinf(a), y + (r - 6) * cosf(a), x + (r - 1) * sinf(a), y + (r - 1) * cosf(a), 2);
    }
    float ha = rad(h * 30.0f + m * 0.5f), ma = rad(m * 6.0f);
    col(0.1f, 0.1f, 0.1f);
    line(x, y, x + r * 0.5f * sinf(ha), y + r * 0.5f * cosf(ha), 4);
    line(x, y, x + r * 0.78f * sinf(ma), y + r * 0.78f * cosf(ma), 2.5f);
    col(0.8f, 0.1f, 0.1f);
    circle(x, y, 3);
}
// "7:00 AM" text from float hours (0-24)
inline void timeStr(char* out, float hours)
{
    int hh = (int)hours, mm = (int)((hours - hh) * 60.0f + 0.001f);
    int h12 = hh % 12;
    if (h12 == 0) h12 = 12;
    sprintf(out, "%d:%02d %s", h12, mm, (hh % 24) < 12 ? "AM" : "PM");
}
// small time badge in top-right corner
inline void timeBadge(float hours)
{
    char b[32];
    timeStr(b, hours);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    col(0, 0, 0, 0.55f);
    rrect(W - 150, H - 78, 132, 34, 8);
    col(1, 0.95f, 0.6f);
    textC(W - 84, H - 68, b, GLUT_BITMAP_HELVETICA_18);
}
inline void drawCloud(float x, float y, float s, float a = 0.9f)
{
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    col(1, 1, 1, a);
    circle(x, y, 22 * s);
    circle(x + 26 * s, y + 8 * s, 28 * s);
    circle(x + 55 * s, y, 22 * s);
    ellipse(x + 27 * s, y - 8 * s, 48 * s, 14 * s);
    col(0.62f, 0.7f, 0.85f, a * 0.35f);
    ellipse(x + 27 * s, y - 15 * s, 44 * s, 6 * s, 20);                      // shaded underside
}
inline void drawTree(float x, float y, float s, float sway = 0, float g = 0.55f)
{
    shadow(x + 14 * s, y + 1, 52 * s, 8 * s, 0.30f);
    col(0.4f, 0.26f, 0.13f);
    rect(x - 7 * s, y, 14 * s, 55 * s);
    col(0.25f, 0.15f, 0.08f, 0.5f);
    rect(x + 1 * s, y, 6 * s, 55 * s);
    glPushMatrix();
    glTranslatef(x, y + 55 * s, 0);
    glRotatef(sway, 0, 0, 1);
    col(0.1f, g - 0.1f, 0.12f);
    circle(-22 * s, 12 * s, 28 * s);
    circle(24 * s, 10 * s, 28 * s);
    col(0.15f, g, 0.15f);
    circle(0, 35 * s, 36 * s);
    circle(-14 * s, 8 * s, 26 * s);
    col(0.2f, g + 0.12f, 0.2f);
    circle(10 * s, 44 * s, 20 * s);
    glPopMatrix();
}
inline void drawBird(float x, float y, float s, float flap)
{
    col(0.1f, 0.1f, 0.12f);
    float w = sinf(flap) * 7 * s;
    glLineWidth(2.2f);
    glBegin(GL_LINE_STRIP);
    glVertex2f(x - 14 * s, y + w);
    glVertex2f(x - 6 * s, y + 4 * s + w * 0.3f);
    glVertex2f(x, y);
    glVertex2f(x + 6 * s, y + 4 * s + w * 0.3f);
    glVertex2f(x + 14 * s, y + w);
    glEnd();
}
// thought bubble: ellipse with small circles leading to (tx,ty)
inline void drawThoughtBubble(float cx, float cy, float rx, float ry, float tx, float ty, float a = 1)
{
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    col(1, 1, 1, a);
    ellipse(cx, cy, rx, ry, 36);
    for (int i = 0; i < 6; i++)     // bumpy cloud edge
    {
        float an = 2 * PI * i / 6;
        circle(cx + rx * 0.85f * cosf(an), cy + ry * 0.85f * sinf(an), ry * 0.38f, 16);
    }
    for (int i = 1; i <= 3; i++)    // trail of little bubbles
    {
        float k = i / 4.0f;
        circle(lerpf(tx, cx, k * 0.9f), lerpf(ty, cy - ry, k * 0.85f), 4 + i * 3.0f, 14);
    }
}
// speech bubble (rounded rect + tail)
inline void drawSpeech(float x, float y, float w, float h, float tx, float ty, float a = 1)
{
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    col(1, 1, 1, a);
    rrect(x, y, w, h, 12);
    tri(x + w * 0.4f, y + 2, x + w * 0.55f, y + 2, tx, ty);
}


// ============================================================
//  character.h - reusable jointed character (student / teacher)
//  Angles: 0 = limb hangs down, +90 = points forward (+x), 180 = up.
//  Every body part is drawn in its own glPushMatrix()/glPopMatrix().
// ============================================================
struct Look                       // colours that define one person
{
    float shirt[3], pants[3], hair[3], skin[3], shoe[3];
    bool glasses, tie, longHair, stache, jacket, watch, spiky, rectGlasses;
    bool female, hijab, cap, beard, curly, hood, formalShoe, lungi, gamchha, plaid, longSleeve;   // cast design options
    float topLen;                              // length of a long top (kameez / panjabi) below the hip
    float acc[3];                              // accent colour: dupatta, hijab, gamchha
    float jac[3], trim[3];                     // hooded-jacket colour and its cream trim
};
struct Pose
{
    float thighL, thighR, kneeL, kneeR;    // legs (knee = bend backwards)
    float armL, armR, foreL, foreR;        // arms (shoulder angle, elbow bend)
    float lean, headTilt, bob;             // torso lean (fwd +), head nod, vertical bob
    float eyes, mouth, brow;               // eyes 0 closed..1 open | mouth 0 smile,1 open,2 frown,3 flat | brow -1 worried..1 angry
    bool sit, pack, front, sandalOn[2];    // sitting | backpack | front-facing head | sandals (L,R)
    bool barefoot;
    int propR;                             // item in near hand: 0 none,1 toothbrush,2 pen,3 spoon,4 glass,5 phone
};
inline Pose newPose()
{
    Pose p;
    memset(&p, 0, sizeof(p));
    p.eyes = 1;
    p.mouth = 0;
    p.sandalOn[0] = p.sandalOn[1] = false;
    return p;
}
// ---------- looks ----------
inline Look mainLook()                        // hero (reference 3): messy dark hair, no glasses, cream pullover hoodie, blue-grey jeans, white sneakers
{
    Look l;
    memset(&l, 0, sizeof(l));
    const float sh[3] = {0.83f,0.77f,0.67f}, pa[3] = {0.36f,0.48f,0.60f}, ha[3] = {0.13f,0.10f,0.09f}, sk[3] = {0.96f,0.78f,0.62f}, so[3] = {0.95f,0.95f,0.95f}, ja[3] = {0.85f,0.79f,0.69f}, tr[3] = {0.78f,0.70f,0.58f};
    for (int i = 0; i < 3; i++)
    {
        l.shirt[i] = sh[i];
        l.pants[i] = pa[i];
        l.hair[i] = ha[i];
        l.skin[i] = sk[i];
        l.shoe[i] = so[i];
        l.jac[i] = ja[i];
        l.trim[i] = tr[i];
    }
    l.jacket = l.spiky = l.hood = true;
    return l;
}
inline void setC(float* d, float r, float g, float b)
{
    d[0] = r;
    d[1] = g;
    d[2] = b;
}
inline Look teacherLook()                      // professor: grey hair, glasses, moustache, charcoal blazer over a pale-blue shirt and red tie
{
    Look l;
    memset(&l, 0, sizeof(l));
    setC(l.shirt, 0.82f, 0.9f, 0.97f);
    setC(l.pants, 0.16f, 0.16f, 0.2f);
    setC(l.hair, 0.52f, 0.52f, 0.55f);
    setC(l.skin, 0.84f, 0.64f, 0.5f);
    setC(l.shoe, 0.05f, 0.05f, 0.05f);
    setC(l.jac, 0.22f, 0.23f, 0.28f);
    setC(l.trim, 0.82f, 0.9f, 0.97f);
    l.glasses = l.tie = l.stache = l.jacket = l.formalShoe = l.watch = true;
    return l;
}
// the students: every index gets its own design (indices wrap around after 6)
inline Look npcLook(int i)
{
    Look l;
    memset(&l, 0, sizeof(l));
    i = abs(i) % 7;
    static const float sk[3][3] = {{0.93f,0.74f,0.58f},{0.80f,0.58f,0.42f},{0.70f,0.50f,0.35f}};
    static const float hr[3][3] = {{0.05f,0.04f,0.04f},{0.16f,0.10f,0.06f},{0.09f,0.09f,0.11f}};
    for (int k = 0; k < 3; k++)
    {
        l.skin[k] = sk[(i + 1) % 3][k];
        l.hair[k] = hr[i % 3][k];
        l.shoe[k] = 0.15f;
    }
    switch (i)
    {
    case 0:
        setC(l.shirt, 0.93f, 0.93f, 0.95f);
        setC(l.pants, 0.12f, 0.12f, 0.15f);
        setC(l.jac, 0.45f, 0.47f, 0.5f);
        setC(l.trim, 0.9f, 0.9f, 0.92f);
        l.jacket = l.hood = l.watch = true;
        break;       // grey zip-hoodie, black jeans
    case 1:
        setC(l.shirt, 0.1f, 0.55f, 0.55f);
        setC(l.pants, 0.93f, 0.9f, 0.82f);
        setC(l.acc, 0.95f, 0.85f, 0.6f);
        l.female = l.longHair = true;
        l.topLen = 34;
        break;                                   // teal kameez + dupatta, long hair
    case 2:
        setC(l.shirt, 0.55f, 0.12f, 0.18f);
        setC(l.pants, 0.93f, 0.93f, 0.9f);
        l.cap = l.beard = l.longSleeve = true;
        l.topLen = 38;
        setC(l.shoe, 0.35f, 0.25f, 0.15f);
        break;                 // maroon panjabi, white cap, beard
    case 3:
        setC(l.shirt, 0.88f, 0.68f, 0.2f);
        setC(l.pants, 0.25f, 0.28f, 0.45f);
        setC(l.acc, 0.78f, 0.45f, 0.5f);
        l.female = l.hijab = true;
        l.topLen = 30;
        break;                                   // mustard kameez + rose hijab
    case 4:
        setC(l.shirt, 0.25f, 0.5f, 0.3f);
        setC(l.pants, 0.22f, 0.3f, 0.45f);
        l.plaid = l.curly = l.glasses = true;
        break;                                                                         // green plaid shirt, curly hair, glasses
    case 5:
        setC(l.shirt, 0.95f, 0.95f, 0.95f);
        setC(l.pants, 0.2f, 0.3f, 0.5f);
        setC(l.jac, 0.42f, 0.55f, 0.72f);
        setC(l.trim, 0.9f, 0.9f, 0.9f);
        l.female = l.longHair = l.jacket = l.watch = true;
        break;   // denim jacket, long hair
    default:
        setC(l.shirt, 0.85f, 0.45f, 0.15f);
        setC(l.pants, 0.18f, 0.18f, 0.22f);
        l.spiky = l.watch = true;
        break;                                                                                   // orange tee
    }
    return l;
}
inline Look driverLook()                        // rickshaw driver: checked shirt, lungi, red-white gamchha
{
    Look l;
    memset(&l, 0, sizeof(l));
    setC(l.shirt, 0.88f, 0.8f, 0.3f);
    setC(l.pants, 0.2f, 0.5f, 0.3f);
    setC(l.hair, 0.1f, 0.08f, 0.07f);
    setC(l.skin, 0.62f, 0.44f, 0.3f);
    setC(l.shoe, 0.2f, 0.15f, 0.1f);
    setC(l.acc, 0.85f, 0.2f, 0.2f);
    l.lungi = l.gamchha = l.plaid = l.stache = true;
    return l;
}

// ---------- walking pose generator: phase in radians ----------
inline Pose walkPose(float phase, float amp = 1.0f)
{
    Pose p = newPose();
    float s = sinf(phase), c = cosf(phase);
    p.thighL = 32 * s * amp;
    p.thighR = -32 * s * amp;
    p.kneeL = fmaxf(0, -c) * 30 * amp;
    p.kneeR = fmaxf(0, c) * 30 * amp;
    p.armL = -28 * s * amp;
    p.armR = 28 * s * amp;
    p.foreL = 12;
    p.foreR = 12;
    p.bob = fabsf(s) * 3 * amp;
    p.lean = 3 * amp;
    return p;
}
// ---------- shading helpers ----------
inline void colK(const float* c, float k, float a = 1)
{
    col(fminf(1, c[0] * k), fminf(1, c[1] * k), fminf(1, c[2] * k), a);
}
// tapered limb segment hanging DOWN from the origin: width w0 at top, w1 at bottom; cylinder-style shading
inline void taper(float len, float w0, float w1, const float* c)
{
    glBegin(GL_QUADS);
    colK(c, 0.80f);
    glVertex2f(-w0 / 2, 0);
    glVertex2f(-w1 / 2, -len);
    colK(c, 1.06f);
    glVertex2f(-w1 * 0.1f, -len);
    glVertex2f(-w0 * 0.1f, 0);
    glVertex2f(-w0 * 0.1f, 0);
    glVertex2f(-w1 * 0.1f, -len);
    colK(c, 0.90f);
    glVertex2f(w1 / 2, -len);
    glVertex2f(w0 / 2, 0);
    glEnd();
}
inline void joint(float x, float y, float r, const float* c)
{
    colK(c, 1.0f);
    discFlat(x, y, r);
}
inline const float* sleeveCol(const Look& L)
{
    return L.jacket ? L.jac : L.shirt;
}
// rounded-rectangle outline (glasses frames)
inline void frameRR(float cx, float cy, float w, float h, float r)
{
    col(0.75f, 0.88f, 1, 0.16f);
    rrect(cx - w / 2, cy - h / 2, w, h, r);
    col(0.07f, 0.07f, 0.09f);
    glLineWidth(2.4f);
    glBegin(GL_LINE_LOOP);
    for (int k = 0; k < 4; k++)
    {
        float ox = (k == 0 || k == 3) ? w / 2 - r : -w / 2 + r, oy = (k < 2) ? h / 2 - r : -h / 2 + r;
        for (int i = 0; i <= 4; i++)
        {
            float a = rad(k * 90.0f + i * 22.5f);
            glVertex2f(cx + ox + r * cosf(a), cy + oy + r * sinf(a));
        }
    }
    glEnd();
}
// spiky tousled hair tufts: triangles (base a, base b, tip)
inline void tufts(const Look& L, const float T[][6], int n)
{
    for (int i = 0; i < n; i++)
    {
        colK(L.hair, (i % 2) ? 0.82f : 1.08f);
        tri(T[i][0], T[i][1], T[i][2], T[i][3], T[i][4], T[i][5]);
    }
}
// ---------- head (side view or front view) ----------
// Head is about 31 px tall; facing +x in side view.  Features come from the pose (eyes/mouth/brow).
inline void drawEye(float x, float y, float s, float open, float brow, const Look& L, bool front, int side)
{
    if (open > 0.15f)
    {
        col(0.97f, 0.96f, 0.95f);
        ellipse(x, y, 3.4f * s, 2.3f * open * s, 16);
        col(0.28f, 0.17f, 0.09f);
        discFlat(x + (front ? 0 : 0.9f), y, 1.9f * s * (0.6f + 0.4f * open), 14);
        col(0.02f, 0.02f, 0.03f);
        discFlat(x + (front ? 0 : 0.9f), y, 0.9f * s, 10);
        col(1, 1, 1);
        discFlat(x + 0.6f * s, y + 0.7f * s, 0.55f * s, 8);                         // eye highlight
        col(0.25f, 0.12f, 0.08f, 0.5f);
        line(x - 3.4f * s, y + 0.5f, x + 3.4f * s, y + 0.5f + (1 - open) * 1.2f, 1.2f);
        col(0.06f, 0.04f, 0.04f);
        line(x - 3.6f * s, y + 2.3f * open * s * 0.9f, x + 3.6f * s, y + 2.4f * open * s, 1.8f);   // upper lid / lashes
        if (L.female) for (int k = 0; k < 4; k++) line(x + (k - 1.5f) * 2.0f * s, y + 2.3f * open * s, x + (k - 1.5f) * 2.5f * s + 0.8f * s, y + 2.3f * open * s + 1.8f, 1.1f);
    }
    else
    {
        col(0.12f, 0.07f, 0.06f);
        line(x - 3.4f * s, y, x + 3.4f * s, y - 0.8f, 1.9f);
        line(x - 3.4f * s, y - 0.3f, x - 4.2f * s, y - 1.2f, 1.2f);
    }
    // eyebrow: tapered polygon, thicker toward the nose, tilt shows worry/anger
    float tl = brow * 2.6f * (front ? (side == 0 ? 1 : -1) : 1);
    colK(L.hair, 0.8f);
    float bx0 = x - 4.2f * s, bx1 = x + 4.4f * s, by = y + 5.3f;
    glBegin(GL_QUADS);
    glVertex2f(bx0, by - tl - 0.6f);
    glVertex2f(bx1, by + tl - 0.6f);
    glVertex2f(bx1, by + tl + 1.1f);
    glVertex2f(bx0, by - tl + 1.9f);
    glEnd();
    if (L.glasses)
    {
        if (L.rectGlasses) frameRR(x, y + 0.3f, (front ? 10.4f : 8.2f) * s, 7.4f * s, 1.9f * s);
        else
        {
            col(0.1f, 0.1f, 0.12f);
            ring(x, y, 5.6f * s, 1.5f);
            col(0.7f, 0.85f, 1, 0.18f);
            discFlat(x, y, 5.5f * s);
        }
    }
}
inline void drawMouth(float mx, float my, float w, int st, bool front, const Look& L)
{
    glEnable(GL_BLEND);
    if (st == 1)                                                                    // open mouth (talking / yawn)
    {
        col(0.30f, 0.05f, 0.06f);
        ellipse(mx, my - 1.5f, w * 0.55f, w * 0.7f, 16);
        col(0.85f, 0.35f, 0.35f);
        ellipse(mx, my - 3.2f, w * 0.35f, w * 0.25f, 10);
        col(0.96f, 0.95f, 0.92f);
        rect(mx - w * 0.4f, my + 1.3f, w * 0.8f, 1.4f);
        colK(L.skin, 0.62f);
        line(mx - w * 0.6f, my + 2.5f, mx + w * 0.6f, my + 2.5f, 1.4f);
    }
    else if (st == 2)                                                               // frown
    {
        glLineWidth(2.0f);
        colK(L.skin, 0.52f);
        glBegin(GL_LINE_STRIP);
        for (int i = 0; i <= 8; i++)
        {
            float k = i / 8.0f;
            glVertex2f(mx - w / 2 + w * k, my - 1.2f + sinf(k * PI) * 2.4f);
        }
        glEnd();
        col(0.62f, 0.33f, 0.32f);
        rect(mx - w * 0.35f, my - 2.6f, w * 0.7f, 1.6f);
    }
    else if (st == 3)
    {
        col(0.64f, 0.34f, 0.33f);
        rrect(mx - w / 2, my - 1.5f, w, 2.8f, 1.2f);
        colK(L.skin, 0.55f);
        line(mx - w / 2, my - 0.2f, mx + w / 2, my - 0.2f, 1.2f);
    }
    else                                                                            // gentle smile
    {
        if (L.female) col(0.82f, 0.30f, 0.40f);
        else col(0.68f, 0.34f, 0.34f);
        glBegin(GL_POLYGON);
        for (int i = 0; i <= 8; i++)
        {
            float k = i / 8.0f;
            glVertex2f(mx - w / 2 + w * k, my + 0.8f - sinf(k * PI) * 1.8f);
        }
        for (int i = 8; i >= 0; i--)
        {
            float k = i / 8.0f;
            glVertex2f(mx - w / 2 + w * k, my - 0.6f - sinf(k * PI) * 2.8f);
        }
        glEnd();
        colK(L.skin, 0.5f);
        glLineWidth(1.3f);
        glBegin(GL_LINE_STRIP);
        for (int i = 0; i <= 8; i++)
        {
            float k = i / 8.0f;
            glVertex2f(mx - w / 2 + w * k, my + 0.8f - sinf(k * PI) * 1.8f);
        }
        glEnd();
    }
    (void)front;
}
inline void drawHeadSide(const Look& L, const Pose& p)
{
    static const float P[][2] = {{0,16},{7,15},{11,9},{12,5},{11.5,3},{13.5,0},{16.5,-2.5},{12.5,-4.5},{12,-6.5},{12.5,-8},{11.5,-9.5},{10,-14},{6,-15.5},{-1,-12.5},{-6,-8},{-10,-2},{-12,6},{-8,14}};
    const int N = sizeof(P) / sizeof(P[0]);
    glBegin(GL_TRIANGLE_FAN);
    colK(L.skin, 1.06f);
    glVertex2f(2, 2);
    for (int i = 0; i <= N; i++)
    {
        const float* q = P[i % N];
        colK(L.skin, (q[0] < -5 || q[1] < -11) ? 0.82f : 0.97f);
        glVertex2f(q[0], q[1]);
    }
    glEnd();
    col(0.9f, 0.45f, 0.4f, 0.16f);
    glEnable(GL_BLEND);
    ellipse(4.5f, -4, 4, 2.6f, 12);                                    // cheek blush
    colK(L.skin, 0.8f);
    tri(12.5f, -4.4f, 16.2f, -2.6f, 13, -1.0f);
    col(0.35f, 0.18f, 0.15f, 0.55f);
    discFlat(13.2f, -3.9f, 0.7f, 6);       // nose shading + nostril
    colK(L.skin, 0.88f);
    ellipse(-3.5f, -1, 3, 4.6f, 12);
    colK(L.skin, 0.62f);
    line(-4.2f, 1.5f, -3, -3.5f, 1.2f);          // ear
    // hair: layered mass + strands + highlight
    if (L.hijab)                                                                        // hijab: cloth over hair, neck and shoulder
    {
        colK(L.acc, 1.0f);
        glBegin(GL_POLYGON);
        static const float HJ[][2] = {{3,18.5f},{9,17},{12.8f,12},{11.2f,7.5f},{6,8},{2,3},{0.5f,-6},{-1,-13.5f},{-6,-21},{-15,-25},{-18,-8},{-15.5f,8},{-11,16},{-3,19.5f}};
        for (auto& q : HJ)
        {
            glVertex2f(q[0], q[1]);
        }
        glEnd();
        colK(L.acc, 0.7f);
        line(11.2f, 7.5f, 6, 8, 2.6f);
        line(-4, 12, -9, -14, 1.2f);
        line(-9, 14, -13, -10, 1.0f);
    }
    if (!L.hijab)
    {
        colK(L.hair, 1.0f);
        glBegin(GL_POLYGON);
        float H[][2] = {{3,18.5},{9,17},{12.8,12},{11.2,8.6},{6,10},{1,8.5},{-3.5,4},{-5.5,-3},{-10.5,-5.5},{-13.5,0},{-13.5,8},{-10,15.5},{-3,19}};
        for (auto& q : H) glVertex2f(q[0], q[1]);
        glEnd();
        if (L.spiky)
        {
            static const float T[][6] = {{-10,15,-6,18.5f,-12,20.5f},{-6,18.5f,-1,19.5f,-5,22.5f},{-1,19.5f,4,19,3,23},{4,19,9,17,11,21},{9,17,12.8f,12.5f,16,15.5f},{-13.5f,9,-11,15.5f,-17,13.5f}};
            tufts(L, T, 6);
        }
        if (L.longHair)
        {
            colK(L.hair, 0.95f);
            rrect(-14.5f, -16, 9, 24, 4);
        }
        colK(L.hair, 0.55f);
        for (int i = 0; i < 6; i++) line(-9 + i * 3.2f, 17 - (i % 2), -11 + i * 3.4f, 7 + i, 1.1f);
        colK(L.hair, 1.8f, 0.55f);
        glBegin(GL_QUADS);
        glVertex2f(-2, 17.8f);
        glVertex2f(7, 16.5f);
        glVertex2f(6, 15);
        glVertex2f(-3, 15.8f);
        glEnd();
    }
    if (L.curly) for (int i = 0; i < 9; i++)
        {
            float a = rad(15 + i * 21.0f);
            colK(L.hair, (i % 2) ? 0.85f : 1.1f);
            discFlat(-1 + 12.5f * cosf(a), 6.5f + 12.5f * sinf(a), 4.6f, 12);
        }
    if (L.cap)
    {
        col(0.96f, 0.96f, 0.93f);
        glBegin(GL_POLYGON);
        glVertex2f(-10.5f, 9.5f);
        glVertex2f(-9, 14.5f);
        glVertex2f(-4, 18.5f);
        glVertex2f(3, 19.5f);
        glVertex2f(9, 17.5f);
        glVertex2f(12, 12);
        glVertex2f(11.5f, 9.5f);
        glEnd();
        col(0.75f, 0.75f, 0.72f);
        for (int i = 0; i < 5; i++) line(-8 + i * 4.2f, 10.5f, -6.5f + i * 4.0f, 16.5f + (i == 0 || i == 4 ? -2 : 0), 1.0f);
    }
    if (L.beard)
    {
        colK(L.hair, 0.9f, 0.85f);
        glBegin(GL_POLYGON);
        glVertex2f(11.5f, -8.5f);
        glVertex2f(10.8f, -14);
        glVertex2f(6, -16.2f);
        glVertex2f(-1, -13);
        glVertex2f(-5.5f, -8);
        glVertex2f(-3, -4.5f);
        glVertex2f(2.5f, -8);
        glVertex2f(8, -9.2f);
        glEnd();
    }
    // face features
    drawEye(7.6f, 3.4f, 1.0f, p.eyes, p.brow, L, false, 0);
    drawMouth(9.2f, -9.8f, 5.5f, (int)p.mouth, false, L);
    if (L.stache)
    {
        colK(L.hair, 0.7f);
        glBegin(GL_QUADS);
        glVertex2f(8.2f, -7.1f);
        glVertex2f(12.4f, -6.9f);
        glVertex2f(12.2f, -8.3f);
        glVertex2f(8.5f, -8.0f);
        glEnd();
    }
    if (L.glasses)
    {
        col(0.07f, 0.07f, 0.09f);
        line(3.6f, 3.6f, -4.2f, 2.6f, 2.0f);
    }
}
inline void drawHeadFront(const Look& L, const Pose& p)
{
    if (L.hijab)
    {
        colK(L.acc, 0.95f);
        ellipse(0, 1.5f, 15.2f, 19.5f, 28);
        glBegin(GL_POLYGON);
        glVertex2f(-14, -6);
        glVertex2f(14, -6);
        glVertex2f(23, -34);
        glVertex2f(-23, -34);
        glEnd();
        colK(L.acc, 0.7f);
        line(-6, -10, -10, -34, 1.2f);
        line(6, -10, 10, -34, 1.2f);
    }
    glBegin(GL_TRIANGLE_FAN);
    colK(L.skin, 1.07f);
    glVertex2f(-1.5f, 3);
    for (int i = 0; i <= 28; i++)
    {
        float a = 2 * PI * i / 28, sn = sinf(a);
        float x = 10.9f * cosf(a) * (1 - 0.36f * powf(fmaxf(0, -sn), 1.5f)), y = 15.0f * sn;
        colK(L.skin, 0.84f + 0.1f * clampf((y + 15) / 30, 0, 1));
        glVertex2f(x, y);
    }
    glEnd();
    colK(L.skin, 0.9f);
    ellipse(-11.8f, -0.5f, 2.8f, 4.2f, 12);
    ellipse(11.8f, -0.5f, 2.8f, 4.2f, 12);                       // ears
    col(0.9f, 0.45f, 0.4f, 0.14f);
    glEnable(GL_BLEND);
    ellipse(-6.5f, -4.5f, 3.6f, 2.4f, 12);
    ellipse(6.5f, -4.5f, 3.6f, 2.4f, 12);   // cheeks
    // hair (top mass + side-swept fringe)
    if (L.hijab)
    {
        colK(L.acc, 0.78f);
        glLineWidth(6);
        glBegin(GL_LINE_STRIP);
        for (int i = 0; i <= 20; i++)
        {
            float a = rad(-5 + 190.0f * i / 20);
            glVertex2f(11.6f * cosf(a), 2.5f + 14.6f * sinf(a));
        }
        glEnd();
    }
    if (!L.hijab)
    {
        colK(L.hair, 1.0f);
        glBegin(GL_POLYGON);
        for (int i = 0; i <= 12; i++)
        {
            float a = rad(8 + 164.0f * i / 12);
            glVertex2f(12.6f * cosf(a), 3.5f + 15.8f * sinf(a));
        }
        glVertex2f(-10.2f, 6.5f);
        glVertex2f(-6, 11);
        glVertex2f(0, 8.4f);
        glVertex2f(6, 11.2f);
        glVertex2f(10.4f, 7);
        glEnd();
        if (L.spiky) for (int i = 0; i < 7; i++)
            {
                float a = 16 + i * 25.0f;
                float a0 = rad(a - 11), a1 = rad(a + 11), at = rad(a + ((i % 2) ? 7 : -7));
                float h = 3.2f + 1.8f * (i % 3);
                colK(L.hair, (i % 2) ? 0.82f : 1.08f);
                tri(12.6f * cosf(a0), 3.5f + 15.8f * sinf(a0), 12.6f * cosf(a1), 3.5f + 15.8f * sinf(a1), (12.6f + h * 0.8f) * cosf(at), 3.5f + (15.8f + h) * sinf(at));
            }
        if (L.longHair)
        {
            colK(L.hair, 0.95f);
            rrect(-14, -14, 5.5f, 22, 2.5f);
            rrect(8.5f, -14, 5.5f, 22, 2.5f);
        }
        colK(L.hair, 0.55f);
        for (int i = 0; i < 7; i++) line(-9 + i * 3.0f, 17, -8 + i * 2.6f, 10.5f, 1.0f);
        colK(L.hair, 1.8f, 0.5f);
        glBegin(GL_QUADS);
        glVertex2f(-6, 17.5f);
        glVertex2f(5, 17.5f);
        glVertex2f(4, 15.2f);
        glVertex2f(-5, 15.2f);
        glEnd();
    }
    if (L.curly) for (int i = 0; i < 10; i++)
        {
            float a = rad(8 + i * 18.5f);
            colK(L.hair, (i % 2) ? 0.85f : 1.1f);
            discFlat(12 * cosf(a), 4 + 14 * sinf(a), 4.6f, 12);
        }
    if (L.cap)
    {
        col(0.96f, 0.96f, 0.93f);
        glBegin(GL_POLYGON);
        for (int i = 0; i <= 12; i++)
        {
            float a = rad(6 + 168.0f * i / 12);
            glVertex2f(12.6f * cosf(a), 3.5f + 15.4f * sinf(a));
        }
        glVertex2f(-11, 8.5f);
        glVertex2f(11, 8.5f);
        glEnd();
        col(0.75f, 0.75f, 0.72f);
        for (int i = 0; i < 6; i++) line(-9 + i * 3.6f, 9.5f, -8 + i * 3.2f, 17.5f - fabsf(i - 2.5f), 1.0f);
    }
    if (L.beard)
    {
        colK(L.hair, 0.9f, 0.85f);
        glBegin(GL_POLYGON);
        glVertex2f(-10.5f, -3);
        glVertex2f(-9.5f, -12);
        glVertex2f(-4, -16.8f);
        glVertex2f(4, -16.8f);
        glVertex2f(9.5f, -12);
        glVertex2f(10.5f, -3);
        glVertex2f(7, -7.5f);
        glVertex2f(0, -6.2f);
        glVertex2f(-7, -7.5f);
        glEnd();
    }
    drawEye(-5.2f, 2.4f, 0.95f, p.eyes, p.brow, L, true, 0);
    drawEye(5.2f, 2.4f, 0.95f, p.eyes, p.brow, L, true, 1);
    colK(L.skin, 0.78f);
    line(-0.6f, 1.5f, -1.4f, -4.6f, 1.2f);
    line(2, -4.6f, 0.2f, -5, 1.2f);
    col(0.3f, 0.15f, 0.12f, 0.6f);
    discFlat(-1.6f, -5, 0.7f, 6);
    discFlat(1.6f, -5, 0.7f, 6);   // nose
    drawMouth(0, -9.6f, 6.2f, (int)p.mouth, true, L);
    if (L.stache)
    {
        colK(L.hair, 0.7f);
        glBegin(GL_QUADS);
        glVertex2f(-5, -7);
        glVertex2f(5, -7);
        glVertex2f(3.5f, -8.8f);
        glVertex2f(-3.5f, -8.8f);
        glEnd();
    }
    if (L.glasses)
    {
        col(0.07f, 0.07f, 0.09f);
        line(-0.4f, 3.3f, 0.4f, 3.3f, 2.2f);
        line(-10.2f, 3.4f, -12.2f, 2.6f, 1.8f);
        line(10.2f, 3.4f, 12.2f, 2.6f, 1.8f);
    }
}
inline void drawHead(const Look& L, const Pose& p, bool front)
{
    glEnable(GL_BLEND);
    if (front) drawHeadFront(L, p);
    else drawHeadSide(L, p);
}
// ---------- hands ----------
inline void drawHand(const Look& L)        // relaxed hand, hanging down from the wrist (origin)
{
    colK(L.skin, 0.95f);
    glBegin(GL_POLYGON);
    glVertex2f(-3.6f, 0);
    glVertex2f(3.8f, 0);
    glVertex2f(4.4f, -6);
    glVertex2f(-3.8f, -6.4f);
    glEnd();
    static const float fl[4] = {6.2f, 7.2f, 6.8f, 5.4f};
    for (int i = 0; i < 4; i++)
    {
        colK(L.skin, 0.98f - 0.03f * i);
        glBegin(GL_QUADS);
        float fx = -3.6f + i * 2.3f;
        glVertex2f(fx, -5.5f);
        glVertex2f(fx + 2.1f, -5.5f);
        glVertex2f(fx + 1.8f + 0.5f, -5.5f - fl[i]);
        glVertex2f(fx + 0.2f + 0.3f, -5.5f - fl[i]);
        glEnd();
    }
    glPushMatrix();
    glTranslatef(3.4f, -1.5f, 0);
    glRotatef(35, 0, 0, 1);
    colK(L.skin, 0.9f);
    glBegin(GL_QUADS);
    glVertex2f(-1.3f, 0);
    glVertex2f(1.5f, 0);
    glVertex2f(1.2f, -6);
    glVertex2f(-0.9f, -6);
    glEnd();
    glPopMatrix();
}
// ---------- limbs ----------
inline void drawLeg(const Look& L, float thigh, float knee, bool sandal, bool barefoot)
{
    glPushMatrix();
    glRotatef(thigh, 0, 0, 1);
    taper(40, 16, 13.2f, L.pants);
    joint(0, 0, 8.0f, L.pants);
    colK(L.pants, 0.7f);
    line(1, -2, 1.5f, -38, 1.0f);                                    // seam
    glTranslatef(0, -40, 0);
    glRotatef(-knee, 0, 0, 1);
    joint(0, 0, 6.8f, L.pants);
    colK(L.pants, 0.72f, 0.7f);
    line(-4, 1, 4, -1, 1.2f);       // knee crease
    if (L.lungi) taper(34, 10.2f, 8.2f, L.skin);                                          // bare shin under the lungi
    else
    {
        taper(34, 12.8f, 11.6f, L.pants);    // jeans bunching at ankle
        colK(L.pants, 0.72f);
        line(-5.8f, -29, 5.8f, -30, 1.1f);
        line(-5.6f, -32, 5.6f, -33, 1.0f);
    }
    glTranslatef(0, -34, 0);
    colK(L.skin, 0.92f);
    taper(5, 7, 6.5f, L.skin);                                       // ankle
    glTranslatef(0, -4, 0);
    if (sandal || barefoot)
    {
        colK(L.skin, 0.96f);
        glBegin(GL_POLYGON);
        glVertex2f(-5, 2);
        glVertex2f(-5.5f, -2.5f);
        glVertex2f(14, -2.8f);
        glVertex2f(15, -1);
        glVertex2f(8, 1.2f);
        glVertex2f(4, 2.5f);
        glEnd();
        colK(L.skin, 0.75f);
        for (int i = 0; i < 4; i++) line(9.5f + i * 1.4f, -2.4f, 10.6f + i * 1.4f, -1, 0.9f);
        if (sandal)
        {
            col(0.38f, 0.2f, 0.09f);
            rrect(-6.5f, -5.6f, 24, 3.4f, 1.6f);
            col(0.6f, 0.34f, 0.15f);
            glBegin(GL_QUADS);
            glVertex2f(-1, -2.4f);
            glVertex2f(3, -2.4f);
            glVertex2f(5, 1.6f);
            glVertex2f(1.5f, 1.8f);
            glEnd();
            glBegin(GL_QUADS);
            glVertex2f(7, -2.4f);
            glVertex2f(11, -2.4f);
            glVertex2f(11, 0.8f);
            glVertex2f(7.4f, 0.8f);
            glEnd();
        }
    }
    else if (L.formalShoe)
    {
        col(0.04f, 0.04f, 0.05f);
        glBegin(GL_POLYGON);
        glVertex2f(-6, 3);
        glVertex2f(-6.6f, -3.6f);
        glVertex2f(16, -3.8f);
        glVertex2f(18, -1.6f);
        glVertex2f(12, 1.4f);
        glVertex2f(5, 2.6f);
        glVertex2f(4, 4);
        glVertex2f(-3, 4);
        glEnd();
        col(0.18f, 0.12f, 0.1f);
        rect(-7, -5.6f, 25, 2.2f);
        col(1, 1, 1, 0.3f);
        glEnable(GL_BLEND);
        line(2, 1.8f, 13, -0.2f, 1.2f);
    }
    else
    {
        col(L.shoe[0] * 1.4f + 0.06f, L.shoe[1] * 1.4f + 0.06f, L.shoe[2] * 1.4f + 0.07f);
        glBegin(GL_POLYGON);
        glVertex2f(-6, 3);
        glVertex2f(-6.6f, -3);
        glVertex2f(15, -3.2f);
        glVertex2f(17.5f, -1.6f);
        glVertex2f(12, 1.6f);
        glVertex2f(5, 2.6f);
        glVertex2f(4, 4);
        glVertex2f(-3, 4);
        glEnd();
        col(0.92f, 0.92f, 0.9f);
        rrect(-7, -6.2f, 25, 3.6f, 1.6f);
        col(0.85f, 0.85f, 0.85f);
        for (int i = 0; i < 3; i++) line(4 + i * 3.2f, 2.6f - i * 0.5f, 6.4f + i * 3.2f, 0.4f - i * 0.5f, 1.0f);
    }
    glPopMatrix();
}
inline void drawProp(int prop)             // drawn in WORLD orientation (pointing +x)
{
    switch (prop)
    {
    case 1:
        col(0.2f,0.6f,0.95f);
        rect(-26,-2,26,4);
        col(1,1,1);
        rect(-36,-3,10,6);
        col(0.2f,0.75f,0.4f);
        rect(-35,-3,3,6);
        break;         // toothbrush
    case 2:
        col(0.1f,0.1f,0.6f);
        rect(-2,-1.5f,22,3);
        col(0.9f,0.9f,0.9f);
        rect(18,-1.5f,3,3);
        col(0.05f,0.05f,0.05f);
        tri(21,-1.5f,24,0,21,1.5f);
        break; // pen / marker
    case 3:
        col(0.8f,0.8f,0.85f);
        rect(-22,-1.5f,22,3);
        ellipse(-24,0,6,4);
        break;                                                                    // spoon
    case 4:
        col(0.7f,0.85f,1,0.8f);
        rrect(-3,-2,13,24,2);
        col(0.4f,0.65f,1,0.9f);
        rect(-1,-1,10,12);
        break;                                         // glass
    case 5:
        col(0.1f,0.1f,0.12f);
        rrect(-2,-8,9,18,2);
        col(0.3f,0.6f,1);
        rect(-1,-6,7,14);
        break;                                                   // phone
    }
}
inline void drawArm(const Look& L, float up, float fore, int prop = 0, float worldFix = 0)
{
    (void)worldFix;
    const float* SC = sleeveCol(L);
    bool longS = L.jacket || L.longSleeve, fullS = (L.jacket && !L.hood) || L.longSleeve;
    glPushMatrix();
    glRotatef(up, 0, 0, 1);
    taper(28, 12.5f, 9.8f, L.skin);                                                      // bare upper arm
    if (longS) taper(30, 15, 13.4f, SC);                                                 // long sleeve
    else
    {
        taper(19, 14.2f, 12.4f, L.shirt);    // short sleeve + hem
        colK(L.shirt, 0.65f);
        rect(-6.4f, -19.5f, 12.8f, 1.6f);
    }
    glTranslatef(0, -28, 0);
    glRotatef(fore, 0, 0, 1);
    if (!longS) joint(0, 0, 4.9f, L.skin);
    taper(23, 9.6f, 6.6f, L.skin);
    if (longS && !fullS)
    {
        taper(9, 13.8f, 13.0f, SC);    // rolled cuff (hoodie)
        colK(L.trim, 0.98f);
        rect(-6.6f, -10.6f, 13.2f, 2.8f);
    }
    if (fullS)
    {
        taper(22, 13.2f, 10.6f, SC);    // full sleeve to the wrist
        colK(L.jacket ? L.trim : L.shirt, 1.1f);
        rect(-5.4f, -23.4f, 10.8f, 2.6f);
    }
    if (L.watch && !fullS)
    {
        col(0.55f, 0.1f, 0.12f);
        rect(-4.6f, -21.5f, 9.2f, 3.6f);
        col(0.8f, 0.8f, 0.85f);
        discFlat(0.6f, -19.7f, 2.5f);
        col(0.1f, 0.1f, 0.12f);
        discFlat(0.6f, -19.7f, 1.6f);
    }
    glTranslatef(0, -23, 0);
    if (prop)
    {
        glPushMatrix();
        glTranslatef(0, -2, 0);
        glRotatef(-(up + fore), 0, 0, 1);
        drawProp(prop);
        glPopMatrix();
    }
    drawHand(L);
    glPopMatrix();
}
// ---------- whole person: origin = centre between feet on the floor ----------
inline void drawPerson(float x, float y, float s, int facing, const Pose& p, const Look& L)
{
    shadow(x + 6 * s * facing, y + 2 * s, 34 * s, 6 * s, 0.32f);                         // contact shadow
    glPushMatrix();
    glTranslatef(x, y + (p.sit ? -40 : 0) * s + p.bob * s, 0);
    glScalef(s * facing, s, 1);
    if (p.pack)
    {
        col(0.42f, 0.4f, 0.43f);
        rrect(-31 - p.lean * 0.3f, 80, 21, 56, 7);
        col(0.3f, 0.29f, 0.32f);
        rrect(-30 - p.lean * 0.3f, 86, 15, 14, 3);
        col(0.95f, 0.8f, 0.2f);
        rect(-24 - p.lean * 0.3f, 94, 4, 3);
    }
    glPushMatrix();
    glTranslatef(0, 85, 0);
    drawLeg(L, p.thighL, p.kneeL, p.sandalOn[0], p.barefoot);   // far leg
    glPopMatrix();
    glPushMatrix();
    glTranslatef(0, 85, 0);
    drawLeg(L, p.thighR, p.kneeR, p.sandalOn[1], p.barefoot);
    glPopMatrix();  // near leg
    glPushMatrix();
    glTranslatef(0, 85, 0);
    glRotatef(-p.lean, 0, 0, 1);   // everything above the hip leans
    glPushMatrix();
    glTranslatef(-1, 45, 0);
    drawArm(L, p.armL + p.lean, p.foreL);
    glPopMatrix();   // far arm
    // torso: back curve, chest, shirt shaded left->right, collar, hem
    glBegin(GL_POLYGON);
    colK(L.shirt, 0.78f);
    glVertex2f(-10.5f, -6);
    glVertex2f(-9.5f, 18);
    glVertex2f(-12, 42);
    glVertex2f(-8, 50);
    colK(L.shirt, 1.05f);
    glVertex2f(-3, 53);
    glVertex2f(4, 53);
    glVertex2f(11, 46);
    colK(L.shirt, 0.95f);
    glVertex2f(13, 34);
    glVertex2f(11.5f, 14);
    glVertex2f(11.5f, -6);
    glEnd();
    colK(L.shirt, 0.62f);
    rect(-10.5f, -6, 22, 2.4f);                                    // hem
    colK(L.shirt, 0.7f);
    line(-3, 8, 4, 12, 1.2f);
    line(-5, 20, 3, 18, 1.0f);
    line(2, 30, 9, 33, 1.0f);   // fabric folds
    if (L.plaid)
    {
        col(0, 0, 0, 0.20f);
        glEnable(GL_BLEND);
        for (int i = 0; i < 8; i++) line(-11, 3 + i * 6.5f, 12, 3 + i * 6.5f, 1.4f);
        for (int i = 0; i < 6; i++) line(-9 + i * 4.4f, -4, -9 + i * 4.4f, 52, 1.4f);
        col(1, 1, 1, 0.12f);
        for (int i = 0; i < 4; i++) line(-11, 6 + i * 13, 12, 6 + i * 13, 1.2f);
    }
    colK(L.skin, 0.9f);
    tri(-3.2f, 53, 4.4f, 53, 0.6f, 45);
    colK(L.shirt, 1.12f);
    tri(-4, 53.5f, 0.6f, 44, -1, 53.5f);
    tri(5, 53.5f, 0.6f, 44, 2.5f, 53.5f);   // V-collar
    if (L.topLen <= 0 && !L.lungi)
    {
        col(0.12f, 0.12f, 0.14f);    // belt + buckle
        rect(-10.5f, -8.6f, 22, 2.6f);
        col(0.85f, 0.75f, 0.35f);
        rect(0, -8.6f, 3.6f, 2.6f);
    }
    if (L.jacket)                                                                        // open hooded jacket over the tee
    {
        glBegin(GL_POLYGON);
        colK(L.jac, 0.8f);
        glVertex2f(-11.4f, -7);
        glVertex2f(-10.2f, 18);
        glVertex2f(-13, 42);
        glVertex2f(-9, 51);
        colK(L.jac, 1.05f);
        glVertex2f(-3, 54.5f);
        glVertex2f(4, 54.5f);
        colK(L.jac, 0.95f);
        glVertex2f(7, 38);
        glVertex2f(6.4f, 14);
        glVertex2f(6.6f, -7);
        glEnd();
        colK(L.trim, 1.0f);
        glBegin(GL_QUADS);
        glVertex2f(5.0f, 54);
        glVertex2f(7.6f, 53);
        glVertex2f(7.4f, -7);
        glVertex2f(5.0f, -7);
        glEnd();           // front trim
        if (L.hood)
        {
            colK(L.trim, 0.95f);    // cream hem band
            rect(-11.4f, -8.6f, 18.4f, 3.4f);
        }
        else
        {
            colK(L.jac, 0.7f);    // blazer lapel + shirt collar
            quad(4, 54, 9, 50, 6.4f, 34, 3.4f, 40);
            colK(L.trim, 1.1f);
            tri(1.5f, 54, 7, 52, 4.2f, 47);
        }
        colK(L.jac, 0.6f);
        line(-4, 12, 0, 2, 1.3f);
        line(0, 2, 4.5f, 3, 1.3f);                                                                   // pocket
        if (L.hood)
        {
            col(0.92f, 0.92f, 0.9f);
            line(3.6f, 50, 4.4f, 33, 1.3f);
            line(5.4f, 49, 6.2f, 36, 1.3f);                                      // drawstrings
            colK(L.trim, 0.85f);
            ellipse(-8.5f, 53, 7, 6, 14);
        }                                                                                       // hood bundle behind the neck
    }
    if (L.tie)
    {
        col(0.72f, 0.1f, 0.16f);    // tie
        glBegin(GL_POLYGON);
        glVertex2f(5.6f, 50);
        glVertex2f(9.6f, 48.5f);
        glVertex2f(10, 27);
        glVertex2f(7.6f, 21);
        glVertex2f(5.8f, 27);
        glEnd();
        col(0.5f, 0.05f, 0.1f);
        tri(5.6f, 50, 9.6f, 48.5f, 7.6f, 45);
    }
    if (L.gamchha)
    {
        col(0.85f, 0.2f, 0.2f);
        glBegin(GL_POLYGON);
        glVertex2f(-6, 56);
        glVertex2f(7, 55);
        glVertex2f(9, 44);
        glVertex2f(7, 26);
        glVertex2f(1.5f, 30);
        glVertex2f(-4, 46);
        glEnd();
        col(1, 1, 1, 0.85f);
        glEnable(GL_BLEND);
        for (int i = 0; i < 5; i++) line(-5 + i * 2.8f, 55, 0 + i * 2.2f, 30, 1.0f);
        for (int i = 0; i < 5; i++) line(-5, 53 - i * 5.5f, 9, 52 - i * 5.5f, 1.0f);
    }   // checked gamchha scarf
    if (L.female && L.topLen > 0 && !L.hijab)
    {
        colK(L.acc, 1.0f);
        glBegin(GL_POLYGON);
        glVertex2f(-3, 55);
        glVertex2f(5, 53);
        glVertex2f(10, 36);
        glVertex2f(3, 16);
        glVertex2f(-4, 34);
        glEnd();      // dupatta over the shoulder
        colK(L.acc, 0.75f);
        line(-1, 52, 6, 22, 1.2f);
        colK(L.acc, 0.9f);
        glBegin(GL_POLYGON);
        glVertex2f(-8, 52);
        glVertex2f(-2, 55);
        glVertex2f(-5, -14);
        glVertex2f(-14, -12);
        glVertex2f(-13, 30);
        glEnd();
    }
    if (p.pack)
    {
        col(0.12f, 0.1f, 0.1f);    // backpack strap
        glBegin(GL_QUADS);
        glVertex2f(-3, 54);
        glVertex2f(2, 54);
        glVertex2f(8, 24);
        glVertex2f(3, 22);
        glEnd();
    }
    glPushMatrix();
    glTranslatef(0, 62, 0);
    taper(17, 8.8f, 8.4f, L.skin);
    glPopMatrix();      // neck
    glPushMatrix();
    glTranslatef(0, 69.5f, 0);
    glRotatef(-p.headTilt, 0, 0, 1);
    glScalef(0.88f, 0.88f, 1);
    drawHead(L, p, p.front);
    glPopMatrix();
    glPushMatrix();
    glTranslatef(1, 45, 0);
    drawArm(L, p.armR + p.lean, p.foreR, p.propR);
    glPopMatrix();   // near arm
    glPopMatrix();
    if (L.topLen > 0 || L.lungi)                                                         // long top (kameez/panjabi) or lungi hangs over the legs
    {
        float len = L.lungi ? 52.0f : L.topLen;
        const float* sc = L.lungi ? L.pants : L.shirt;
        glPushMatrix();
        glTranslatef(0, 85, 0);
        glBegin(GL_POLYGON);
        colK(sc, 0.82f);
        glVertex2f(-11.5f, -3);
        glVertex2f(-13 - len * 0.08f, -3 - len);
        colK(sc, 0.95f);
        glVertex2f(13 + len * 0.1f, -3 - len);
        glVertex2f(12, -3);
        glEnd();
        colK(sc, 0.6f);
        rect(-13 - len * 0.08f, -3 - len, 26 + len * 0.18f, 2.2f);
        colK(sc, 0.72f);
        line(-2, -4, -3, -len, 1.1f);
        line(5, -4, 7, -len, 1.0f);
        if (L.lungi)
        {
            col(1, 1, 1, 0.35f);
            glEnable(GL_BLEND);
            for (int i = 0; i < 5; i++) line(-12, -8 - i * 10.0f, 13, -8 - i * 10.0f, 1.2f);
            for (int i = 0; i < 5; i++) line(-9 + i * 5.5f, -3, -10 + i * 6.0f, -3 - len, 1.2f);
        }
        glPopMatrix();
    }
    glPopMatrix();
}
// close-up head for dramatic shots (front view), s = scale
inline void drawBigHead(float x, float y, float s, const Pose& p, const Look& L)
{
    glPushMatrix();
    glTranslatef(x, y, 0);
    glScalef(s, s, 1);
    const float* sc2 = sleeveCol(L);
    glPushMatrix();
    glTranslatef(0, 8, 0);                                // shoulders sit closer to the chin
    glBegin(GL_POLYGON);                                              // shoulders (jacket or shirt)
    colK(sc2, 0.8f);
    glVertex2f(-55, -110);
    glVertex2f(-50, -52);
    glVertex2f(-30, -38);
    colK(sc2, 1.08f);
    glVertex2f(-9, -30);
    glVertex2f(9, -30);
    colK(sc2, 0.92f);
    glVertex2f(30, -38);
    glVertex2f(50, -52);
    glVertex2f(55, -110);
    glEnd();
    if (L.jacket)                                                     // teal tee in the open jacket, cream hood + trim + drawstrings
    {
        colK(L.shirt, 1.0f);
        glBegin(GL_POLYGON);
        glVertex2f(-9, -30);
        glVertex2f(9, -30);
        glVertex2f(13, -110);
        glVertex2f(-13, -110);
        glEnd();
        colK(L.trim, 1.0f);
        rect(-15, -110, 3, 80);
        rect(12, -110, 3, 80);
        if (L.hood)
        {
            ellipse(-17, -33, 14, 8, 16);
            ellipse(17, -33, 14, 8, 16);
            col(0.92f, 0.92f, 0.9f);
            line(-13, -38, -14, -62, 2.2f);
            line(13, -38, 14, -62, 2.2f);
        }
        else
        {
            colK(L.trim, 1.1f);
            tri(-9, -30, -1, -31, -10, -46);
            tri(9, -30, 1, -31, 10, -46);
        }
    }
    colK(L.skin, 0.9f);
    rect(-5.6f, -34, 11.2f, 22);
    colK(L.skin, 0.88f);
    tri(-8, -30, 8, -30, 0, -43);
    glPopMatrix();
    drawHead(L, p, true);
    glPopMatrix();
}

// ============================================================
//  room.h - sky colours by time of day + bedroom furniture
// ============================================================
inline void drawRug();
inline void drawBookshelf();

inline void mix3(const float* a, const float* b, float t, float* o)
{
    for (int i = 0; i < 3; i++) o[i] = lerpf(a[i], b[i], t);
}
// sky colour for a clock time (hours 0-24): fills top[] and bot[]
inline void skyAt(float h, float* top, float* bot)
{
    static const float K[7][7] =    // hour, top rgb, bottom rgb
    {
        {5.0f,  0.02f,0.03f,0.12f,  0.06f,0.08f,0.22f},
        {6.2f,  0.25f,0.25f,0.55f,  1.00f,0.55f,0.25f},
        {7.5f,  0.35f,0.65f,0.95f,  0.80f,0.92f,1.00f},
        {13.f,  0.25f,0.58f,0.95f,  0.70f,0.88f,1.00f},
        {15.5f, 0.40f,0.60f,0.90f,  1.00f,0.85f,0.55f},
        {17.5f, 0.35f,0.30f,0.60f,  1.00f,0.50f,0.25f},
        {19.5f, 0.02f,0.04f,0.16f,  0.08f,0.10f,0.28f}
    };
    if (h <= K[0][0])
    {
        for (int i = 0; i < 3; i++)
        {
            top[i] = K[0][1 + i];
            bot[i] = K[0][4 + i];
        }
        return;
    }
    for (int k = 0; k < 6; k++) if (h <= K[k + 1][0])
        {
            float t = (h - K[k][0]) / (K[k + 1][0] - K[k][0]);
            mix3(&K[k][1], &K[k + 1][1], t, top);
            mix3(&K[k][4], &K[k + 1][4], t, bot);
            return;
        }
    for (int i = 0; i < 3; i++)
    {
        top[i] = K[6][1 + i];
        bot[i] = K[6][4 + i];
    }
}
inline void drawPhone(float x, float y, float scale, float glow, const char* l1, const char* l2)
{
    glPushMatrix();
    glTranslatef(x, y, 0);
    glScalef(scale, scale, 1);
    col(0.08f, 0.08f, 0.1f);
    rrect(-14, 0, 28, 54, 5);
    if (glow > 0)
    {
        col(0.1f + 0.2f * glow, 0.2f + 0.3f * glow, 0.5f + 0.4f * glow);
        rrect(-12, 3, 24, 48, 3);
        char tb[16];
        strncpy(tb, l1, 15);
        tb[15] = 0;
        char* sp = strchr(tb, ' ');
        if (sp) *sp = 0;     // compact phone: time only
        col(1, 1, 1);
        textC(0, 30, tb, GLUT_BITMAP_HELVETICA_10);
        col(1, 0.9f, 0.4f);
        circle(0, 18, 2.5f, 8);
        (void)l2;
    }
    else
    {
        col(0.04f, 0.04f, 0.05f);
        rrect(-12, 3, 24, 48, 3);
    }
    col(0.2f, 0.2f, 0.22f);
    circle(0, 48, 1.5f);
    glPopMatrix();
}
inline void drawBed(float blanketUp)
{
    shadow(205, 134, 200, 12, 0.38);      // blanketUp 0..1 : how much blanket is on the bed
    col(0.45f, 0.28f, 0.15f);
    rect(40, 130, 330, 40);
    rect(40, 130, 16, 190);
    rect(354, 130, 16, 60);   // frame + headboard
    col(0.92f, 0.92f, 0.95f);
    rrect(56, 170, 300, 26, 6);                                              // mattress
    col(1, 1, 1);
    rrect(66, 196, 85, 26, 10);                                                           // pillow
}
inline void drawBlanket(float x0, float x1, float rise)     // blanket mound
{
    col(0.3f, 0.45f, 0.75f);
    glBegin(GL_POLYGON);
    glVertex2f(x0, 196);
    for (int i = 0; i <= 16; i++)
    {
        float k = i / 16.0f;
        glVertex2f(lerpf(x0, x1, k), 196 + (30 + rise) * sinf(k * PI) * (1 - 0.3f * k));
    }
    glVertex2f(x1, 196);
    glEnd();
    col(0.22f, 0.35f, 0.62f);
    line(x0 + 40, 205, x0 + 60, 212 + rise, 3);
    line(x0 + 100, 205, x0 + 120, 216 + rise, 3);
}
inline void drawBedroomWall(float hours, float sunAmt)
{
    float top[3], bot[3];
    skyAt(hours, top, bot);
    col(0.93f, 0.88f, 0.78f);
    rect(0, 140, W, 460);                       // wall
    col(0.80f, 0.74f, 0.64f);
    rect(0, 140, W, 10);                         // skirting
    rectGrad(0, 0, W, 140, 0.55f, 0.38f, 0.22f, 0.68f, 0.48f, 0.3f);       // floor
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int i = 0; i < 8; i++)                                             // wooden planks: tone variation + staggered joints
    {
        col(0.3f, 0.18f, 0.08f, 0.10f + 0.06f * (i % 3));
        rect(0, i * 17.0f, W, 17);
        col(0.3f, 0.18f, 0.08f, 0.45f);
        line(0, i * 17.0f, W, i * 17.0f, 1);
        for (int j = 0; j < 7; j++) line(j * 150.0f + (i * 53) % 150, i * 17.0f, j * 150.0f + (i * 53) % 150, i * 17.0f + 17, 1);
    }
    for (int i = 0; i < 160; i++)
    {
        col(0.25f, 0.14f, 0.06f, 0.18f);    // wood grain
        float gx = fmodf(i * 97.3f, W), gy = fmodf(i * 31.7f, 138.0f);
        line(gx, gy, gx + 14, gy + 0.6f, 1);
    }
    for (int i = 0; i < 17; i++)
    {
        col(0.6f, 0.52f, 0.4f, 0.05f);    // wallpaper stripes
        rect(i * 60.0f, 150, 30, 450);
    }
    glBegin(GL_QUADS);
    col(0, 0, 0, 0.0f);
    glVertex2f(0, 400);
    glVertex2f(W, 400);
    col(0, 0, 0, 0.22f);
    glVertex2f(W, H);
    glVertex2f(0, H);
    glEnd();   // ceiling falloff
    glBegin(GL_QUADS);
    col(0, 0, 0, 0.18f);
    glVertex2f(0, 150);
    glVertex2f(0, 140);
    col(0, 0, 0, 0.0f);
    glVertex2f(0, 140);
    glVertex2f(0, 150);
    glEnd();
    drawRug();
    drawBookshelf();
    col(0.25f, 0.2f, 0.15f);
    rect(398, 336, 72, 54);
    col(0.55f, 0.75f, 0.9f);
    rect(403, 341, 62, 44);
    col(0.35f, 0.6f, 0.3f);
    tri(403, 341, 445, 341, 424, 370);
    col(0.95f, 0.8f, 0.3f);
    circle(452, 372, 5);   // framed picture
    // window with sky
    col(0.9f, 0.9f, 0.9f);
    rect(194, 284, 172, 182);
    rectGrad(202, 292, 156, 166, bot[0], bot[1], bot[2], top[0], top[1], top[2]);
    if (hours > 6 && hours < 17)
    {
        col(1, 0.95f, 0.5f);    // sun in window
        circle(320, 420, 14);
    }
    col(0.9f, 0.9f, 0.9f);
    rect(277, 292, 6, 166);
    rect(202, 372, 156, 6);                           // frame cross
    col(0.85f, 0.35f, 0.35f, 0.9f);
    rect(180, 270, 18, 210);
    rect(362, 270, 18, 210);                // curtains
    if (hours > 6 && hours < 17.5f)
    {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        glBegin(GL_TRIANGLE_FAN);
        col(1, 0.9f, 0.6f, 0.22f * sunAmt);
        glVertex2f(280, 375);
        col(1, 0.8f, 0.4f, 0);
        for (int i = 0; i <= 24; i++)
        {
            float a = 2 * PI * i / 24;
            glVertex2f(280 + 230 * cosf(a), 375 + 190 * sinf(a));
        }
        glEnd();
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
    // sunlight beam
    if (sunAmt > 0)
    {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        float tint = (hours > 15) ? 0.55f : 0.95f;
        glBegin(GL_QUADS);
        col(1, 0.95f, tint, 0.35f * sunAmt);
        glVertex2f(202, 292);
        glVertex2f(358, 292);
        col(1, 0.95f, tint, 0.05f * sunAmt);
        glVertex2f(520, 20);
        glVertex2f(330, 5);
        glEnd();
    }
}
inline void drawBookshelf()
{
    col(0.45f, 0.3f, 0.17f);
    rect(545, 340, 170, 6);
    rect(545, 400, 170, 6);
    static const float bc[8][3] = {{0.8f,0.2f,0.2f},{0.2f,0.5f,0.8f},{0.9f,0.7f,0.2f},{0.3f,0.65f,0.4f},{0.55f,0.3f,0.7f},{0.9f,0.5f,0.2f},{0.2f,0.6f,0.65f},{0.7f,0.25f,0.45f}};
    for (int i = 0; i < 10; i++)
    {
        const float* b = bc[i % 8];
        col(b[0], b[1], b[2]);
        rect(552 + i * 9.5f, 346, 8, 40 + (i * 7) % 12);
    }
    for (int i = 0; i < 8; i++)
    {
        const float* b = bc[(i + 3) % 8];
        col(b[0], b[1], b[2]);
        rect(600 + i * 10.0f + 20, 406, 9, 30 + (i * 5) % 14);
    }
    col(0.55f, 0.35f, 0.2f);
    rect(670, 406, 22, 16);
    col(0.2f, 0.6f, 0.25f);
    circle(681, 432, 11);
    circle(672, 428, 8);
    circle(690, 428, 8);
}
inline void drawRug()
{
    glEnable(GL_BLEND);
    col(0.55f, 0.15f, 0.2f);
    ellipse(480, 46, 200, 24, 36);
    col(0.9f, 0.8f, 0.55f);
    ellipse(480, 46, 168, 17, 36);
    col(0.55f, 0.15f, 0.2f);
    ellipse(480, 46, 120, 11, 36);
    col(0.9f, 0.8f, 0.55f);
    ellipse(480, 46, 70, 6, 24);
}
inline void drawWardrobe()
{
    shadow(825, 138, 90, 9, 0.35);
    col(0.5f, 0.32f, 0.18f);
    rect(760, 140, 130, 300);
    col(0.42f, 0.26f, 0.14f);
    rect(764, 144, 61, 292);
    rect(827, 144, 59, 292);
    col(0.9f, 0.8f, 0.3f);
    rect(818, 280, 4, 24);
    rect(830, 280, 4, 24);
}
inline void drawDoor()
{
    col(0.35f, 0.2f, 0.1f);
    rect(900, 140, 94, 300);
    col(0.5f, 0.3f, 0.15f);
    rect(908, 148, 78, 284);
    col(0.9f, 0.8f, 0.3f);
    circle(918, 290, 5);
}
inline void drawStudyTable(bool monOn, float glowT)
{
    (void)glowT;
    shadow(630, 138, 120, 8, 0.33);
    col(0.4f, 0.26f, 0.14f);
    rect(520, 240, 220, 12);
    rect(528, 140, 12, 100);
    rect(720, 140, 12, 100);  // desk
    col(0.1f, 0.1f, 0.12f);
    rect(610, 252, 14, 20);
    rect(580, 270, 74, 6);          // monitor stand
    col(0.08f, 0.08f, 0.1f);
    rrect(560, 272, 116, 76, 4);
    if (monOn)
    {
        col(0.1f, 0.15f, 0.3f);
        rect(566, 278, 104, 64);
        col(0.5f, 0.9f, 0.6f);
        text(572, 328, "#include<GL/glut.h>", GLUT_BITMAP_HELVETICA_10);
        col(0.9f, 0.8f, 0.4f);
        text(572, 314, "glRotatef(a,0,0,1);", GLUT_BITMAP_HELVETICA_10);
        col(0.6f, 0.8f, 1);
        text(572, 300, "glutMainLoop();", GLUT_BITMAP_HELVETICA_10);
    }
    else
    {
        col(0.12f, 0.14f, 0.18f);
        rect(566, 278, 104, 64);
    }
    col(0.2f, 0.2f, 0.25f);
    rrect(570, 254, 70, 10, 3);
    col(0.7f, 0.7f, 0.75f);
    rrect(650, 254, 14, 9, 4);   // keyboard, mouse
    col(0.8f, 0.2f, 0.2f);
    rect(690, 252, 36, 8);
    col(0.2f, 0.5f, 0.8f);
    rect(692, 260, 32, 8);
    col(0.3f, 0.7f, 0.4f);
    rect(694, 268, 30, 8); // books
}
inline void drawBedsideTable()
{
    shadow(424, 138, 60, 8, 0.35);
    col(0.5f, 0.32f, 0.18f);
    rect(376, 140, 96, 96);
    col(0.4f, 0.25f, 0.14f);
    rect(382, 190, 84, 3);
    rect(382, 150, 84, 36);
    col(0.85f, 0.7f, 0.3f);
    circle(420, 168, 3);
}
inline void drawDigitalClock(float x, float y, const char* t, bool lit)
{
    col(0.1f, 0.1f, 0.12f);
    rrect(x, y, 40, 20, 4);
    if (lit) col(1, 0.2f, 0.15f);
    else col(0.4f, 0.1f, 0.1f);
    textC(x + 20, y + 5, t, GLUT_BITMAP_HELVETICA_12);
}


// ============================================================
//  scenes_a.h - Scene 1 Morning, Scene 2 Bedroom alarm, Scene 3 Sandals
// ============================================================
const float PS = 1.3f;     // person scale used for indoor scenes
const float FY = 95.0f;    // floor y (feet) for indoor scenes

// ---------------- SCENE 1 : sunrise ----------------
inline void drawSunrise(float k)                         // k: 0 night .. 1 day
{
    float hour = lerpf(4.6f, 7.0f, k), top[3], bot[3];
    skyAt(hour, top, bot);
    rectGrad(0, 0, W, H, bot[0], bot[1], bot[2], top[0], top[1], top[2]);
    float star = clampf(1 - k * 2.2f, 0, 1);               // stars fade as the sun rises
    if (star > 0)
    {
        glEnable(GL_BLEND);
        glPointSize(2.5f);
        glBegin(GL_POINTS);
        for (int i = 0; i < 70; i++)
        {
            float tw = 0.6f + 0.4f * sinf(gClock * 3 + i);
            col(1, 1, 0.9f, star * tw);
            glVertex2f(fmodf(i * 137.5f, W), 250 + fmodf(i * 71.3f, 350));
        }
        glEnd();
    }
    float sy = lerpf(110, 330, prog(k, 0.15f, 1.0f)), sx = 300 + 40 * k;   // the rising sun
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int i = 4; i >= 1; i--)
    {
        col(1, 0.8f, 0.4f, 0.08f);
        circle(sx, sy, 50 + i * 26.0f, 40);
    }
    col(1, 0.93f, 0.55f);
    circle(sx, sy, 48, 40);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);                                                    // soft god-rays
    for (int i = 0; i < 9; i++)
    {
        float a = rad(-5 + i * 22.0f + 4 * sinf(gClock * 0.3f + i));
        glBegin(GL_TRIANGLES);
        col(1, 0.85f, 0.5f, 0.12f * k);
        glVertex2f(sx, sy);
        col(1, 0.85f, 0.5f, 0);
        glVertex2f(sx + 900 * cosf(a - 0.05f), sy + 900 * sinf(a - 0.05f));
        glVertex2f(sx + 900 * cosf(a + 0.05f), sy + 900 * sinf(a + 0.05f));
        glEnd();
    }
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}
inline void drawCityLayer(float tint, float scroll)
{
    (void)scroll;
    // far skyline (hazy), middle houses, near trees - 3 depth layers
    for (int i = 0; i < 14; i++)
    {
        float h = 90 + fmodf(i * 53.0f, 110), x = i * 80.0f - 10;
        col(0.45f * tint + 0.1f, 0.5f * tint + 0.1f, 0.62f * tint + 0.1f);
        rect(x, 120, 70, h);
        col(1, 0.9f, 0.5f, 0.5f * tint);
        for (int w = 0; w < 3; w++) rect(x + 10 + w * 20, 150 + (i % 3) * 25.0f, 8, 10);
    }
    drawMosque(470, 118, 0.9f, tint);
    for (int i = 0; i < 5; i++)
    {
        float x = 20 + i * 190.0f;
        if (i == 3) continue;   // small houses (house 3 = student's)
        col(0.75f * tint, 0.45f * tint, 0.35f * tint);
        rect(x, 100, 120, 70);
        col(0.5f * tint, 0.2f * tint, 0.2f * tint);
        tri(x - 8, 170, x + 128, 170, x + 60, 215);
        col(1, 0.9f, 0.5f, 0.6f);
        rect(x + 20, 125, 22, 24);
        rect(x + 70, 125, 22, 24);
    }
}
inline void sceneMorning()
{
    float k = lin(gT, 0, 9.5f);
    float zoom = 1 + 8.0f * prog(gT, gDur - 3.6f, gDur - 0.2f);
    glPushMatrix();
    glTranslatef(735, 335, 0);
    glScalef(zoom, zoom, 1);
    glTranslatef(-735, -335, 0);
    drawSunrise(prog(k, 0, 1));
    float tint = lerpf(0.4f, 1.0f, prog(k, 0.1f, 0.9f));
    for (int i = 0; i < 4; i++) drawCloud(fmodf(gClock * (8 + i * 3) + i * 280, 1200) - 120, 430 + i * 38 - (i % 2) * 60, 1.0f + 0.3f * (i % 2), 0.6f + 0.3f * k);
    for (int i = 0; i < 4; i++)
    {
        float bx = fmodf(gClock * 55 + i * 150, 1200) - 100;
        drawBird(bx, 470 + i * 22 + 8 * sinf(gClock * 2 + i), 1 + 0.2f * i, gClock * 9 + i * 2);
    }
    drawCityLayer(tint, 0);
    // student's house with the bedroom window
    col(0.85f * tint, 0.75f * tint, 0.55f * tint);
    rect(630, 100, 220, 190);
    col(0.55f * tint, 0.25f * tint, 0.2f * tint);
    tri(615, 290, 865, 290, 740, 360);
    col(0.4f * tint, 0.25f * tint, 0.15f * tint);
    rect(740, 100, 50, 85);
    col(1, 0.85f, 0.4f);
    rect(700, 300, 60, 50);
    col(0.4f, 0.25f, 0.1f);
    rect(727, 300, 6, 50);
    rect(700, 322, 60, 4);
    col(1, 0.9f, 0.5f);
    rect(650, 130, 45, 50);
    rectGrad(0, 0, W, 100, 0.25f * tint, 0.45f * tint, 0.2f * tint, 0.3f * tint, 0.6f * tint, 0.25f * tint);   // grass
    glEnable(GL_BLEND);
    for (int i = 0; i < 90; i++)
    {
        col(0.1f, 0.35f, 0.1f, 0.35f);
        float gx = fmodf(i * 53.7f, W), gy = 40 + fmodf(i * 31.3f, 58);
        line(gx, gy, gx + 2 * sinf(gClock + i), gy + 7, 1.2f);
    }
    col(0.35f * tint, 0.35f * tint, 0.38f * tint);
    rect(0, 0, W, 38);                                               // road
    col(1, 1, 1, 0.7f);
    for (int i = 0; i < 10; i++) rect(i * 110.0f + 10, 17, 55, 4);
    drawTree(80, 90, 1.1f, 2 * sinf(gClock), 0.55f * tint + 0.1f);
    drawTree(560, 90, 0.9f, 2 * sinf(gClock + 1), 0.55f * tint + 0.1f);
    drawTree(940, 90, 1.2f, 2 * sinf(gClock + 2), 0.55f * tint + 0.1f);
    glPopMatrix();
    // title + time
    float ta = prog(gT, 2.5f, 4.0f) * (1 - prog(gT, gDur - 3.8f, gDur - 2.6f));
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    col(0, 0, 0, 0.35f * ta);
    rrect(180, 505, 640, 62, 14);
    col(1, 1, 1, ta);
    textC(500, 528, "A Day in the Life of a CSE Student", GLUT_BITMAP_TIMES_ROMAN_24);
    if (gT > 4.5f)
    {
        col(1, 0.95f, 0.7f, ta);
        textC(500, 488, "7:00 AM", GLUT_BITMAP_TIMES_ROMAN_24);
    }
}

// ---------------- SCENE 2 : bedroom alarm ----------------
inline void ringWaves(float x, float y, float t)
{
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int i = 0; i < 3; i++)
    {
        float ph = fmodf(t * 1.6f + i / 3.0f, 1.0f);
        col(1, 0.85f, 0.2f, (1 - ph) * 0.8f);
        ring(x, y, 12 + ph * 55, 3);
    }
}
inline void sceneBedroom()
{
    bool ringing = gT > 2 && gT < 12;
    drawBedroomWall(7.0f, prog(gT, 0, 3));
    drawBed(1);
    drawBedsideTable();
    drawWardrobe();
    drawDoor();
    drawStudyTable(false, 0);
    drawClock(500, 480, 34, 7.0f);
    float shake = ringing ? sinf(gClock * 70) * 1.8f : 0;
    drawDigitalClock(428 + shake * 0.5f, 236, "7:00", !ringing || fmodf(gClock, 0.5f) < 0.3f);
    if (gT > 2)
    {
        float g = prog(gT, 2, 2.6f);
        drawPhone(402 + shake, 236, 0.85f, g, "7:00 AM", "Wake Up!");
    }
    else drawPhone(402, 236, 0.85f, 0, "", "");
    if (ringing)
    {
        ringWaves(402, 270, gT);
        text(430, 320, "RING!", GLUT_BITMAP_HELVETICA_18);
    }
    Look L = mainLook();
    Pose p = newPose();
    p.barefoot = true;
    if (gT < 10.5f)                                      // ---- lying in bed under the blanket ----
    {
        float breath = sinf(gClock * 1.6f) * 2;
        float eyes = prog(gT, 6.2f, 8.2f) * 0.55f;
        p.eyes = eyes;
        p.mouth = (gT > 6.2f) ? 3 : 0;
        p.front = true;
        p.brow = (gT > 6) ? -0.4f : 0;
        glPushMatrix();
        glTranslatef(108, 236, 0);
        glRotatef(sinf(prog(gT, 8, 10) * PI * 2) * 12 * prog(gT, 8, 8.2f), 0, 0, 1);
        drawHead(L, p, true);
        glPopMatrix();
        drawBlanket(86, 350, 4 + breath);
        if (gT > 8)
        {
            float m = sinf(prog(gT, 8, 10.4f) * PI);
            col(L.skin[0], L.skin[1], L.skin[2]);   // hand comes out
            circle(150 + 40 * m, 236 + 6 * m, 9);
            col(L.shirt[0], L.shirt[1], L.shirt[2]);
            ellipse(125 + 20 * m, 226, 24, 10);
        }
        if (gT < 2.2f)
        {
            col(0.2f, 0.2f, 0.6f);
            float zz = fmodf(gClock, 2) / 2;
            text(160 + 30 * zz, 280 + 50 * zz, "Z", GLUT_BITMAP_TIMES_ROMAN_24);
            text(190 + 30 * zz, 310 + 40 * zz, "z", GLUT_BITMAP_HELVETICA_18);
        }
    }
    else                                                 // ---- sits up, stretches, stands, walks off ----
    {
        drawBlanket(86, 290, 8);
        float sitUp = prog(gT, 10.5f, 11.5f), slide = prog(gT, 11.5f, 12.5f), stretch = prog(gT, 12.6f, 13.6f) * (1 - prog(gT, 14.6f, 15.3f));
        float stand = prog(gT, 15.2f, 16.0f), walk = prog(gT, 16.0f, 19.8f);
        float x = lerpf(170, 290, slide);
        x = lerpf(x, 290 + 270 * walk, 1);
        p.front = false;
        p.eyes = (gT < 12.6f) ? 0.5f : (gT < 15 ? 0.15f : 0.55f);
        p.mouth = (gT > 13.2f && gT < 15) ? 1 : 3;
        p.brow = -0.3f;
        p.lean = lerpf(35, 4, sitUp) * (1 - stand) - 5 * stretch;
        p.thighL = p.thighR = lerpf(85, 40, slide) * (1 - stand);
        p.kneeL = p.kneeR = lerpf(0, 8, slide) * (1 - stand);
        p.armL = p.armR = lerpf(10, 5, sitUp) + 165 * stretch;
        p.foreL = p.foreR = 8 * (1 - stretch);
        p.headTilt = -12 * stretch;
        if (walk > 0 && walk < 1)
        {
            Pose w = walkPose(x * 0.07f, 0.9f);
            w.barefoot = true;
            w.eyes = 0.6f;
            w.mouth = 3;
            p = w;
        }
        drawPerson(x, FY, PS, 1, p, L);
        if (gT > 13.2f && gT < 14.8f)
        {
            col(0.2f, 0.2f, 0.2f);
            textC(x + 40, 400, "Yaaawn...", GLUT_BITMAP_HELVETICA_18);
        }
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    float dk = 0.35f * (1 - prog(gT, 6, 12));
    overlay(0.05f, 0.05f, 0.2f, dk);     // room looks sleepy-dim at first
}

// ---------------- SCENE 3 : wearing sandals ----------------
inline void drawSandalOnFloor(float x, float y)
{
    col(0.55f, 0.3f, 0.12f);
    rrect(x, y, 48, 10, 4);
    col(0.35f, 0.18f, 0.08f);
    rect(x + 14, y + 10, 16, 4);
}
inline void sceneSandals()
{
    drawBedroomWall(7.2f, 1);
    drawBed(1);
    drawBlanket(86, 290, 8);
    drawBedsideTable();
    drawWardrobe();
    drawDoor();
    drawStudyTable(false, 0);
    drawClock(500, 480, 34, 7.2f);
    drawPhone(402, 236, 0.85f, 0, "", "");
    drawDigitalClock(410, 236, "7:12", true);
    if (gT < 5.4f) drawSandalOnFloor(640, FY - 28);
    if (gT < 7.4f) drawSandalOnFloor(600, FY - 12);
    Look L = mainLook();
    float walkIn = prog(gT, 0, 3.0f), bend = prog(gT, 3.0f, 4.2f) * (1 - prog(gT, 8.0f, 9.0f)), walkOut = prog(gT, 9.0f, 10.0f);
    float x = lerpf(420, 560, walkIn);
    x = lerpf(x, 560 + 120 * walkOut, 1);
    Pose p = newPose();
    p.barefoot = true;
    p.eyes = 0.8f;
    if (walkIn < 1 || walkOut > 0) p = walkPose(x * 0.07f, 0.9f);
    p.barefoot = true;
    if (bend > 0 && walkOut == 0)
    {
        p = newPose();
        p.barefoot = true;
        p.lean = 50 * bend;
        p.armL = p.armR = 25 * bend;
        p.thighL = p.thighR = 8 * bend;
        p.headTilt = 10;
        if (gT > 4.6f && gT < 6.2f)
        {
            float u = sinf(prog(gT, 4.6f, 6.2f) * PI);    // lifts right foot
            p.thighR = 8 + 35 * u;
            p.kneeR = 70 * u;
            p.armR = 40 * u;
        }
        if (gT > 6.4f && gT < 8.0f)
        {
            float u = sinf(prog(gT, 6.4f, 8.0f) * PI);    // lifts left foot
            p.thighL = 8 + 35 * u;
            p.kneeL = 70 * u;
            p.armL = 40 * u;
        }
    }
    p.sandalOn[1] = gT > 5.4f;
    p.sandalOn[0] = gT > 7.4f;
    if (p.sandalOn[0] && p.sandalOn[1]) p.barefoot = false;
    drawPerson(x, FY, PS, 1, p, L);
    if (gT > 5.3f && gT < 5.9f)
    {
        col(0.3f, 0.3f, 0.3f);
        text(x + 60, 330, "slip!", GLUT_BITMAP_HELVETICA_12);
    }
}


// ============================================================
//  scenes_b.h - Scene 4 Washroom (brushing teeth), Scene 5 Packing the bag
// ============================================================
// forward kinematics helper: where is the hand? (shoulder at sx,sy, scale s)
inline void handPos(float sx, float sy, float s, float a, float f, float* hx, float* hy)
{
    float ex = sx + s * 28 * sinf(rad(a)), ey = sy - s * 28 * cosf(rad(a));
    *hx = ex + s * 29 * sinf(rad(a + f));
    *hy = ey - s * 29 * cosf(rad(a + f));
}
inline void drawFoam(float x, float y, float amount, float s)
{
    col(1, 1, 1);
    for (int i = 0; i < (int)(amount * 9); i++) circle(x + (i % 4) * 4.0f * s - 3 * s, y - (i / 4) * 3.5f * s + 2 * s, (2.5f + (i % 3)) * s, 10);
}
inline void drawToothpaste(float x, float y, float rot)
{
    glPushMatrix();
    glTranslatef(x, y, 0);
    glRotatef(rot, 0, 0, 1);
    col(0.1f, 0.55f, 0.9f);
    quad(-20, -6, 14, -4, 14, 4, -20, 6);
    col(1, 1, 1);
    rect(14, -3, 8, 6);
    col(0.9f, 0.2f, 0.2f);
    rect(-20, -6, 5, 12);
    glPopMatrix();
}
inline void drawWashroomBg(float waterOn)
{
    col(0.8f, 0.92f, 0.95f);
    rect(0, 120, W, 480);
    col(0.65f, 0.8f, 0.85f);
    for (int i = 0; i < 25; i++) line(i * 42.0f, 120, i * 42.0f, H, 1);
    for (int j = 0; j < 12; j++) line(0, 120 + j * 42.0f, W, 120 + j * 42.0f, 1);
    rectGrad(0, 0, W, 120, 0.55f, 0.58f, 0.62f, 0.7f, 0.72f, 0.75f);
    col(0.4f, 0.4f, 0.45f);
    for (int i = 0; i < 25; i++) line(i * 42.0f, 0, i * 42.0f + 20, 120, 1);
    // door (left)
    col(0.4f, 0.25f, 0.12f);
    rect(20, 120, 100, 330);
    col(0.55f, 0.35f, 0.18f);
    rect(28, 128, 84, 314);
    col(0.9f, 0.8f, 0.3f);
    circle(100, 290, 5);
    col(0.7f, 0.7f, 0.74f);
    rect(730, 420, 70, 4);
    col(0.9f, 0.3f, 0.3f);
    rect(738, 340, 54, 84);
    col(0.8f, 0.2f, 0.2f);
    rect(738, 340, 54, 8);              // towel on a rail
    col(0.5f, 0.35f, 0.2f);
    rect(830, 380, 120, 6);
    col(0.3f, 0.6f, 0.9f);
    rrect(840, 386, 16, 34, 4);
    col(0.9f, 0.7f, 0.2f);
    rrect(864, 386, 14, 26, 4);
    col(0.4f, 0.8f, 0.5f);
    rrect(886, 386, 18, 30, 4);   // shelf + bottles
    // mirror
    col(0.55f, 0.55f, 0.6f);
    rrect(488, 338, 184, 190, 8);
    rectGrad(496, 346, 168, 174, 0.75f, 0.88f, 0.95f, 0.85f, 0.95f, 1.0f);
    // basin + pedestal
    col(0.95f, 0.95f, 0.97f);
    rect(540, 120, 50, 120);
    rrect(450, 215, 250, 40, 14);
    col(0.75f, 0.8f, 0.85f);
    ellipse(575, 250, 95, 10);
    // tap
    col(0.7f, 0.72f, 0.78f);
    rect(570, 255, 10, 40);
    rect(570, 285, 40, 10);
    rect(600, 270, 10, 20);
    if (waterOn > 0)
    {
        glEnable(GL_BLEND);
        col(0.4f, 0.7f, 1, 0.8f);
        for (int i = 0; i < 6; i++)
        {
            float yy = 270 - fmodf(gClock * 220 + i * 16, 36.0f);
            rect(603, yy, 4, 12);
        }
    }
    col(0.8f, 0.82f, 0.9f);
    rect(450 + 250 - 12, 255, 12, 4);
}
inline void sceneWashroom()
{
    drawWashroomBg((gT > 11.2f && gT < 13.0f) ? 1 : 0);
    Look L = mainLook();
    const float S = 1.4f, FYW = 85;
    float walkIn = prog(gT, 0.3f, 2.6f), walkOut = prog(gT, 13.4f, 14.0f);
    float x = lerpf(130, 495, walkIn) - 360 * walkOut;
    int face = walkOut > 0 ? -1 : 1;
    Pose p = newPose();
    p.sandalOn[0] = p.sandalOn[1] = true;
    float sx = x + 2 * S, sy = FYW + S * 130;
    bool brushInCup = gT < 3.3f || gT > 13.5f;
    // toothbrush cup on basin edge + toothpaste tube on counter
    col(0.9f, 0.9f, 0.5f);
    rect(640, 255, 18, 22);
    col(0.2f, 0.6f, 0.95f);
    if (brushInCup)
    {
        rect(646, 277, 3, 24);
        col(1, 1, 1);
        rect(645, 297, 5, 8);
    }
    bool tubeUp = gT > 4.0f && gT < 5.8f;
    if (!tubeUp) drawToothpaste(676, 262, 0);
    float hx, hy;
    if (walkIn < 1 || walkOut > 0)
    {
        p = walkPose(x * 0.08f, 0.9f);
        p.sandalOn[0] = p.sandalOn[1] = true;
        p.eyes = 0.6f;
    }
    else if (gT < 3.3f)
    {
        float r = prog(gT, 2.6f, 3.2f);
        p.armR = lerpf(5, 85, r);
        p.foreR = 5;
        p.eyes = 0.6f;
        p.mouth = 3;
    }
    else if (gT < 4.1f)
    {
        float r = prog(gT, 3.3f, 4.0f);
        p.armR = lerpf(85, 70, r);
        p.foreR = lerpf(5, 100, r);
        p.propR = 1;
        p.eyes = 0.7f;
    }
    else if (gT < 5.9f)
    {
        p.armR = 70;    // paste on brush
        p.foreR = 100;
        p.propR = 1;
        p.armL = 40 * sinf(prog(gT, 4.0f, 4.6f) * PI);
        p.foreL = 60;
    }
    else if (gT < 10.3f)                                  // brushing: hand moves left-right
    {
        float wob = sinf(gClock * 16);
        p.armR = 70 + 5 * wob;
        p.foreR = 100 + 7 * wob;
        p.propR = 1;
        p.mouth = 3;
        p.eyes = 0.8f;
        p.headTilt = 3 * wob;
    }
    else if (gT < 11.3f)
    {
        p.armR = 68;    // looks at himself, smiles
        p.foreR = 100;
        p.propR = 1;
        p.mouth = 0;
        p.eyes = 1;
    }
    else if (gT < 13.0f)
    {
        float r = prog(gT, 11.3f, 11.8f) * (1 - prog(gT, 12.6f, 13.0f));
        p.lean = 38 * r;
        p.armR = lerpf(0, 75, r);
        p.foreR = 25;
        p.armL = 75 * r;
        p.foreL = 25;
        p.eyes = 0.4f;
        p.headTilt = 10 * r;
        p.mouth = 1;
    }
    else
    {
        float r = prog(gT, 13.0f, 13.4f);
        p.armR = lerpf(0, 85, sinf(r * PI) );
        p.foreR = 5;
        p.propR = (gT < 13.5f) ? 1 : 0;
        p.mouth = 0;
    }
    p.sandalOn[0] = p.sandalOn[1] = true;
    drawPerson(x, FYW, S, face, p, L);
    // paste tube + blob on the brush
    if (tubeUp)
    {
        float u = prog(gT, 4.0f, 4.6f) * (1 - prog(gT, 5.2f, 5.8f));
        handPos(sx, sy, S, 70, 100, &hx, &hy);
        float tx = lerpf(676, hx - 52, u), ty = lerpf(262, hy + 12, u);
        drawToothpaste(tx, ty, 20 * u);
        col(1, 1, 1);
        circle(hx - 36 * S + 4, hy + 4, 4 * prog(gT, 4.6f, 5.0f) * S, 10);
    }
    if (gT > 5.9f && gT < 12.5f)
    {
        float amt = prog(gT, 6, 10) * (1 - prog(gT, 11.6f, 12.4f));
        drawFoam(x + 12 * S, FYW + S * 157 - 11 * S, amt, S * 0.9f);
    }
    // ---- mirror reflection (front view of the student) ----
    // (scissor is in window pixels, so map the 1000x600 canvas rect onto the real viewport)
    {
        float kx = (float)gVW / W, ky = (float)gVH / H;
        glEnable(GL_SCISSOR_TEST);
        glScissor(gVX + (int)(496 * kx), gVY + (int)(346 * ky), (int)(168 * kx) + 1, (int)(174 * ky) + 1);
    }
    Pose m = newPose();
    m.front = true;
    m.eyes = p.eyes;
    m.mouth = (gT > 5.9f && gT < 10.3f) ? 3 : 0;
    m.brow = 0;
    if (gT > 2.6f && gT < 13.4f)
    {
        glPushMatrix();
        float mood = (gT > 11.3f && gT < 13) ? 0 : 1;
        glTranslatef(sinf(gClock * 16) * ((gT > 5.9f && gT < 10.3f) ? 3 : 0), 0, 0);
        drawBigHead(580, 420, 1.5f, m, L);
        if (gT > 5.9f && gT < 10.3f)
        {
            col(1, 1, 1);
            drawFoam(582, 398, prog(gT, 6, 10), 1.5f);
            col(0.2f, 0.6f, 0.95f);
            rect(590, 398, 40, 6);
        }
        glPopMatrix();
        (void)mood;
    }
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    col(1, 1, 1, 0.18f);
    quad(520, 346, 550, 346, 600, 520, 570, 520);   // mirror shine
    glEnable(GL_BLEND);
    col(0.3f, 0.3f, 0.35f);
    text(540, 540, "MIRROR", GLUT_BITMAP_HELVETICA_10);
}

// ---------------- SCENE 5 : packing the bag ----------------
inline void drawBackpack(float x, float y, float s, float flap)     // flap 0 closed .. 1 open
{
    glPushMatrix();
    glTranslatef(x, y, 0);
    glScalef(s, s, 1);
    col(0.42f, 0.4f, 0.43f);
    rrect(-32, 0, 64, 78, 12);
    col(0.3f, 0.29f, 0.32f);
    rrect(-24, 8, 48, 26, 6);
    rect(-4, 20, 8, 4);
    col(0.15f, 0.1f, 0.1f);
    rect(-30, 30, 6, 40);
    col(0.34f, 0.33f, 0.36f);
    glPushMatrix();
    glTranslatef(-32, 78, 0);
    glRotatef(-flap * 85, 0, 0, 1);
    rrect(0, -2, 64, 10, 4);
    glPopMatrix();
    if (flap > 0.3f)
    {
        col(0.1f, 0.05f, 0.05f);
        ellipse(0, 78, 30, 5 * flap);
    }
    glPopMatrix();
}
inline void sceneP5Item(int i, float x, float y, float s)
{
    glPushMatrix();
    glTranslatef(x, y, 0);
    glScalef(s, s, 1);
    switch (i)
    {
    case 0:
        col(0.2f, 0.5f, 0.8f);
        rect(-14, 0, 28, 6);
        break;                  // book 1
    case 1:
        col(0.85f, 0.7f, 0.2f);
        rect(-14, 0, 26, 6);
        break;                 // book 2
    case 2:
        col(0.3f, 0.7f, 0.4f);
        rect(-12, 0, 24, 5);
        col(1, 1, 1);
        rect(-10, 1, 18, 3);
        break;   // notebook
    case 3:
        col(0.6f, 0.6f, 0.65f);
        rect(-20, 0, 40, 4);
        col(0.25f, 0.25f, 0.3f);
        quad(-18, 4, 18, 4, 14, 26, -14, 26);
        break;  // laptop
    case 4:
        col(0.1f, 0.1f, 0.6f);
        rect(-12, 0, 24, 3);
        break;                  // pen
    case 5:
        col(0.5f, 0.8f, 1, 0.9f);
        rrect(-6, 0, 12, 30, 3);
        col(0.1f, 0.4f, 0.8f);
        rect(-4, 30, 8, 4);
        break;          // water bottle
    }
    glPopMatrix();
}
inline void scenePacking()
{
    float hrs = lerpf(7.9f, 8.05f, lin(gT, 0, gDur));
    drawBedroomWall(hrs, 1);
    drawBed(1);
    drawBlanket(86, 290, 8);
    drawBedsideTable();
    drawWardrobe();
    drawDoor();
    drawStudyTable(false, 0);
    drawClock(500, 480, 34, hrs);
    glEnable(GL_BLEND);
    col(0, 0, 0, 0.5f);
    rrect(445, 515, 110, 28, 8);
    col(1, 0.95f, 0.6f);
    textC(500, 523, "8:00 AM", GLUT_BITMAP_HELVETICA_18);
    bool phoneOnTable = gT < 8.0f;
    if (phoneOnTable) drawPhone(402, 236, 0.85f, 0, "", "");
    drawDigitalClock(428, 236, "8:00", true);
    // items on desk start positions
    static const float ix[6] = {600, 628, 655, 690, 715, 540}, iy[6] = {252, 252, 252, 252, 252, 252};
    const float t0[6] = {2.4f, 3.1f, 3.8f, 4.5f, 5.2f, 5.7f};
    const float BX = 560, BY = FY - 10;
    Look L = mainLook();
    Pose p = newPose();
    p.sandalOn[0] = p.sandalOn[1] = true;
    float flap = prog(gT, 1.4f, 2.2f) * (1 - prog(gT, 6.4f, 7.0f));
    bool bagOnFloor = gT < 10.0f;
    if (bagOnFloor) drawBackpack(BX, BY, 1.1f, flap);
    float enter = prog(gT, 0, 1.6f);
    float x = lerpf(930, 480, enter);
    int face = (gT < 1.7f) ? -1 : 1;
    float swing = 0;
    if (gT >= 7.2f && gT < 9.8f)                           // goes to bedside table for the phone and back
    {
        float r = (gT < 8.4f) ? prog(gT, 7.2f, 8.2f) : 1 - prog(gT, 8.6f, 9.8f);
        x = lerpf(480, 345, r);
        face = (gT < 8.5f) ? -1 : 1;
        if (gT >= 8.5f) face = 1;
        if (gT < 8.5f) face = -1;
        if (gT > 8.4f && gT < 8.6f) face = 1;
    }
    if (gT >= 10.0f)
    {
        x = lerpf(480, 940, prog(gT, 11.0f, 12.0f));
        face = 1;
    }
    bool moving = (gT < 1.6f) || (gT >= 7.2f && gT < 8.3f) || (gT >= 8.7f && gT < 9.8f) || (gT >= 11.0f);
    if (moving)
    {
        p = walkPose(x * 0.075f, 0.9f);
    }
    p.sandalOn[0] = p.sandalOn[1] = true;
    if (gT >= 10.0f) p.pack = true;
    // arm work while packing items
    for (int i = 0; i < 6; i++) if (gT >= t0[i] && gT < t0[i] + 0.8f)
        {
            float u = lin(gT, t0[i], t0[i] + 0.8f);
            float a = 70 + 20 * sinf(u * PI);
            p.armR = a;
            p.foreR = 10 + 40 * sinf(u * PI * 2);
            p.lean = 8;
            p.eyes = 0.9f;
            float px = lerpf(ix[i], BX, prog(u, 0.2f, 1.0f)), py = lerpf(iy[i], BY + 90, prog(u, 0.2f, 1.0f)) + 60 * sinf(u * PI);
            sceneP5Item(i, px, py, 1.3f);
        }
    for (int i = 0; i < 6; i++) if (gT < t0[i]) sceneP5Item(i, ix[i], iy[i], 1.3f);
    if (gT >= 8.4f && gT < 10.0f) p.propR = 5;                                    // holding the phone
    if (gT >= 10.0f && gT < 10.9f)
    {
        p.armR = 150 * sinf(prog(gT, 10.0f, 10.9f) * PI) + 10;    // swings bag on
        p.foreR = 20;
        p.lean = 5;
    }
    if (gT >= 10.2f && gT < 11.0f) p.pack = true;
    if (gT >= 10.4f && gT < 11.0f)
    {
        p.armR = 60;    // checks appearance / adjusts collar
        p.foreR = 120;
        p.eyes = 1;
        p.mouth = 0;
        p.lean = 0;
    }
    drawPerson(x, FY, PS, face, p, L);
    (void)swing;
    if (gT > 10.4f && gT < 11.0f)
    {
        col(1, 1, 1);
        text(x - 10, 400, "Looking good!", GLUT_BITMAP_HELVETICA_12);
    }
}


// ============================================================
//  rickshaw.h - Bangladeshi rickshaw, street background, vehicles
// ============================================================
inline void drawWheel(float x, float y, float r, float ang, float cr, float cg, float cb)
{
    glPushMatrix();
    glTranslatef(x, y, 0);
    glRotatef(ang, 0, 0, 1);
    col(0.08f, 0.08f, 0.08f);
    ring(0, 0, r, 6);
    col(0.75f, 0.75f, 0.8f);
    ring(0, 0, r - 4, 1.5f);
    for (int i = 0; i < 16; i++)
    {
        float a = rad(i * 22.5f);
        col(i % 2 ? 0.8f : cr, i % 2 ? 0.8f : cg, i % 2 ? 0.85f : cb);
        line(0, 0, (r - 4) * cosf(a), (r - 4) * sinf(a), 1.2f);
    }
    col(0.9f, 0.7f, 0.1f);
    circle(0, 0, 4, 12);
    glPopMatrix();
}
// passenger: 0 none, 1 main student (with backpack) | driverOn: driver pedals
inline void drawRickshaw(float x, float y, float wheelAng, float pedal, int passenger, bool driverOn, float s = 1.0f, int look = 0)
{
    (void)look;
    shadow(x + 80 * s, y + 1, 125 * s, 9 * s, 0.38f);
    glPushMatrix();
    glTranslatef(x, y, 0);
    glScalef(s, s, 1);
    // chassis + frame
    col(0.15f, 0.15f, 0.2f);
    line(0, 32, 70, 42, 4);
    line(70, 42, 150, 26, 4);
    line(70, 42, 100, 74, 3);
    line(150, 26, 150, 96, 4);
    line(150, 96, 136, 100, 4);
    line(100, 40, 70, 42, 3);
    // rear mudguard + side apron (painted)
    col(0.9f, 0.2f, 0.2f);
    glBegin(GL_QUAD_STRIP);
    for (int i = 0; i <= 12; i++)
    {
        float a = rad(20 + 140.0f * i / 12);
        glVertex2f(40 * cosf(a), 32 + 40 * sinf(a));
        glVertex2f(36 * cosf(a), 32 + 36 * sinf(a));
    }
    glEnd();
    col(0.95f, 0.75f, 0.1f);
    rect(-30, 44, 90, 22);
    col(0.15f, 0.55f, 0.85f);
    rect(-30, 44, 90, 5);
    rect(-30, 61, 90, 5);
    col(1, 0.3f, 0.4f);
    for (int i = 0; i < 4; i++)
    {
        circle(-14 + i * 24.0f, 55, 6, 10);
        col(0.2f, 0.7f, 0.3f);
        circle(-14 + i * 24.0f, 55, 2.5f, 8);
        col(1, 0.3f, 0.4f);
    }
    col(0.6f, 0.15f, 0.4f);
    rect(-32, 66, 86, 8);                                    // seat
    col(0.9f, 0.4f, 0.1f);
    rect(-34, 66, 7, 48);                                     // back panel
    col(1, 0.9f, 0.3f);
    circle(-30, 90, 3, 8);
    circle(-30, 104, 3, 8);
    // hood (folding canopy) striped fan
    const float hc[4][3] = {{0.9f,0.15f,0.15f},{1,0.85f,0.15f},{0.15f,0.65f,0.3f},{0.15f,0.45f,0.9f}};
    for (int i = 0; i < 8; i++)
    {
        float a0 = rad(i * 22.5f), a1 = rad((i + 1) * 22.5f);
        const float* c = hc[i % 4];
        col(c[0], c[1], c[2]);
        glBegin(GL_TRIANGLES);
        glVertex2f(-6, 106);
        glVertex2f(-6 + 78 * cosf(a0), 106 + 70 * sinf(a0));
        glVertex2f(-6 + 78 * cosf(a1), 106 + 70 * sinf(a1));
        glEnd();
    }
    col(0.2f, 0.1f, 0.1f);
    line(-6, 106, 72, 106, 3);
    line(-6 + 78 * cosf(rad(0)), 106, -6 + 78 * cosf(rad(0)), 70, 2);
    for (int i = 0; i < 8; i++)
    {
        col(i % 2 ? 1 : 0.9f, i % 2 ? 0.5f : 0.9f, 0.2f);    // tassels
        float tx = -4 + i * 9.5f;
        tri(tx, 106, tx + 6, 106, tx + 3, 97);
    }
    // wheels
    drawWheel(0, 32, 32, wheelAng, 0.9f, 0.2f, 0.2f);
    drawWheel(150, 26, 26, wheelAng * 1.25f, 0.2f, 0.5f, 0.9f);
    // saddle + pedals
    col(0.1f, 0.1f, 0.1f);
    rrect(96, 80, 28, 7, 3);
    // driver and passenger
    if (driverOn)
    {
        Look D = driverLook();
        Pose p = newPose();
        p.sit = true;
        p.armR = p.armL = 48;
        p.foreR = p.foreL = 30;
        p.lean = 8;
        p.mouth = 3;
        const float DS = 0.9f, HX = 108, HY = 96, L1 = 40 * DS, L2 = 38 * DS;      // hip joint (rickshaw coords) and leg lengths
        for (int leg = 0; leg < 2; leg++)                                         // two-bone IK: each foot follows its pedal exactly
        {
            float a = rad(pedal + (leg ? 180.0f : 0.0f));
            float tx = 100 + 16 * sinf(a), ty = 40 - 16 * cosf(a) + 5, dx = tx - HX, dy = ty - HY, d = sqrtf(dx * dx + dy * dy);
            d = fminf(fmaxf(d, 20.0f), L1 + L2 - 0.5f);
            float phi = atan2f(dx, -dy) * 57.2958f, al = acosf(clampf((L1 * L1 + d * d - L2 * L2) / (2 * L1 * d), -1, 1)) * 57.2958f, be = acosf(clampf((L2 * L2 + d * d - L1 * L1) / (2 * L2 * d), -1, 1)) * 57.2958f;
            if (leg == 0)
            {
                p.thighR = phi + al;
                p.kneeR = al + be;
            }
            else
            {
                p.thighL = phi + al;
                p.kneeL = al + be;
            }
        }
        drawPerson(HX, HY - 85 * DS + 40 * DS, DS, 1, p, D);
        glPushMatrix();
        glTranslatef(100, 40, 0);
        glRotatef(pedal, 0, 0, 1);
        col(0.2f, 0.2f, 0.2f);
        line(0, 0, 0, -16, 3);
        line(0, 0, 0, 16, 3);
        col(0.5f, 0.5f, 0.55f);
        circle(0, 0, 4, 10);
        for (int k = 0; k < 2; k++)
        {
            glPushMatrix();
            glTranslatef(0, k ? 16.0f : -16.0f, 0);
            glRotatef(-pedal, 0, 0, 1);
            col(0.2f, 0.2f, 0.2f);
            rect(-7, -2, 14, 3.5f);
            glPopMatrix();
        }
        glPopMatrix();
    }
    if (passenger)
    {
        Pose p = newPose();
        p.sit = true;
        p.pack = false;
        p.thighL = p.thighR = 88;
        p.kneeL = p.kneeR = 85;
        p.armL = p.armR = 30;
        p.foreL = p.foreR = 10;
        p.mouth = 0;
        p.sandalOn[0] = p.sandalOn[1] = true;
        drawPerson(20, 74 - 34 * 0.8f, 0.8f, 1, p, mainLook());
        col(0.42f, 0.4f, 0.43f);
        rrect(-10, 80, 12, 34, 4);
    }
    glPopMatrix();
}
inline void drawCNG(float x, float y, float s, bool flip)
{
    shadow(x + 60 * s * (flip ? -1 : 1), y + 4, 80 * s, 8 * s, 0.38f);
    glPushMatrix();
    glTranslatef(x, y, 0);
    glScalef(s * (flip ? -1 : 1), s, 1);
    col(0.1f, 0.6f, 0.3f);
    rrect(0, 20, 120, 48, 10);
    col(0.15f, 0.15f, 0.15f);
    rrect(8, 62, 84, 22, 8);
    col(0.7f, 0.9f, 1);
    rect(74, 44, 34, 18);
    rect(14, 44, 50, 18);
    col(0.9f, 0.9f, 0.1f);
    circle(116, 35, 4);
    col(0.05f, 0.05f, 0.05f);
    circle(24, 18, 15);
    circle(98, 18, 15);
    col(0.7f, 0.7f, 0.7f);
    circle(24, 18, 7);
    circle(98, 18, 7);
    glPopMatrix();
}
inline void drawBus(float x, float y, float s, bool flip)
{
    shadow(x + 110 * s * (flip ? -1 : 1), y + 3, 150 * s, 9 * s, 0.38f);
    glPushMatrix();
    glTranslatef(x, y, 0);
    glScalef(s * (flip ? -1 : 1), s, 1);
    col(0.85f, 0.15f, 0.15f);
    rrect(0, 18, 230, 78, 10);
    col(0.98f, 0.85f, 0.2f);
    rect(0, 40, 230, 12);
    col(0.15f, 0.15f, 0.18f);
    rect(0, 18, 230, 6);
    col(0.7f, 0.88f, 1);
    for (int i = 0; i < 6; i++) rrect(14 + i * 33.0f, 58, 26, 26, 3);
    col(0.7f, 0.88f, 1);
    rrect(205, 56, 22, 32, 3);
    col(1, 1, 1);
    text(70, 28, "DHAKA-RAJSHAHI EXPRESS", GLUT_BITMAP_HELVETICA_10);
    col(1, 0.95f, 0.4f);
    circle(228, 34, 4);
    col(0.05f, 0.05f, 0.05f);
    circle(50, 18, 17);
    circle(180, 18, 17);
    col(0.7f, 0.7f, 0.72f);
    circle(50, 18, 8);
    circle(180, 18, 8);
    glPopMatrix();
}
// ---------- street ----------
inline void drawShop(float x, int i, float tint)
{
    static const char* nm[6] = {"TEA STALL", "BOOKS", "PHARMACY", "GROCERY", "BAKERY", "MOBILE"};
    static const float ac[6][3] = {{0.9f,0.2f,0.2f},{0.2f,0.5f,0.9f},{0.2f,0.7f,0.4f},{0.95f,0.7f,0.1f},{0.8f,0.3f,0.7f},{0.1f,0.7f,0.8f}};
    int k = ((i % 6) + 6) % 6;
    col(0.85f * tint, 0.82f * tint, 0.7f * tint);
    rect(x, 125, 150, 150);
    col(0.3f * tint, 0.25f * tint, 0.2f * tint);
    rect(x + 15, 125, 120, 85);
    col(1, 0.95f, 0.7f);
    rect(x + 20, 130, 110, 70);
    col(ac[k][0], ac[k][1], ac[k][2]);
    quad(x - 4, 215, x + 154, 215, x + 148, 190, x + 2, 190);
    for (int s = 0; s < 6; s++)
    {
        col(1, 1, 1, 0.8f);
        rect(x + 6 + s * 25.0f, 190, 12, 25);
    }
    col(1, 1, 1);
    rect(x + 15, 225, 120, 24);
    col(0.15f, 0.1f, 0.1f);
    textC(x + 75, 232, nm[k], GLUT_BITMAP_HELVETICA_12);
    col(0.6f * tint, 0.7f * tint, 0.8f * tint);
    for (int w = 0; w < 3; w++) rect(x + 15 + w * 42.0f, 252, 30, 18);
}
inline void drawHome(float x, float tint)            // student's home on the street
{
    col(0.95f * tint, 0.8f * tint, 0.5f * tint);
    rect(x, 125, 240, 190);
    col(0.6f * tint, 0.25f * tint, 0.2f * tint);
    tri(x - 12, 315, x + 252, 315, x + 120, 385);
    col(0.4f * tint, 0.25f * tint, 0.12f * tint);
    rect(x + 100, 125, 56, 95);
    col(0.9f, 0.8f, 0.3f);
    circle(x + 148, 170, 4);
    col(0.7f, 0.9f, 1);
    rect(x + 20, 190, 50, 50);
    rect(x + 180, 190, 40, 50);
    rect(x + 80, 255, 60, 40);
    col(0.4f, 0.25f, 0.12f);
    rect(x + 44, 190, 4, 50);
    rect(x + 197, 190, 4, 50);
    text(x + 82, 300, "HOME", GLUT_BITMAP_HELVETICA_12);
}
inline void drawGate(float x, float tint)            // university entrance gate (centre x)
{
    (void)tint;
    shadow(x, 118, 190, 9, 0.3f);
    brickRect(x - 150, 120, 46, 240);
    brickRect(x + 104, 120, 46, 240);
    col(0.9f, 0.86f, 0.76f);
    rect(x - 158, 340, 62, 14);
    rect(x + 96, 340, 62, 14);
    rect(x - 156, 120, 50, 10);
    rect(x + 102, 120, 50, 10);
    col(0.08f, 0.35f, 0.25f);
    rect(x - 150, 330, 300, 70);
    col(0.9f, 0.8f, 0.3f);
    rect(x - 150, 330, 300, 4);
    rect(x - 150, 396, 300, 4);
    col(1, 1, 1);
    textC(x, 372, "VARENDRA UNIVERSITY", GLUT_BITMAP_HELVETICA_18);
    col(0.9f, 0.8f, 0.3f);
    textC(x, 345, "Rajshahi, Bangladesh", GLUT_BITMAP_HELVETICA_12);
    col(0.15f, 0.15f, 0.15f);
    for (int i = 0; i < 8; i++)
    {
        rect(x - 100 + i * 4.0f, 120, 1.5f, 40);
    }
}
inline void drawStreet(float cam, float hours, float gateX, float homeX)
{
    float top[3], bot[3];
    skyAt(hours, top, bot);
    rectGrad(0, 120, W, H - 120, bot[0], bot[1], bot[2], top[0], top[1], top[2]);
    float tint = (hours > 15.5f) ? 0.9f : 1.0f;
    if (hours > 16.5f) tint = 0.8f;
    // far skyline (parallax 0.1) and mid buildings (0.4)
    float c1 = cam * 0.1f;
    for (int i = -1; i < 16; i++)
    {
        float x = i * 90.0f - fmodf(c1, 90.0f);
        float h = 110 + fmodf((i + (int)(c1 / 90)) * 67.0f + 500, 120.0f);
        col(0.55f * tint, 0.62f * tint, 0.75f * tint);
        rect(x, 200, 80, h);
    }
    float c2 = cam * 0.4f;
    for (int i = -1; i < 8; i++)
    {
        int id = i + (int)floorf(c2 / 150);
        float x = i * 150.0f - fmodf(c2, 150.0f);
        float h = 140 + (abs(id) * 53 % 100);
        col(0.7f * tint, 0.55f * tint, 0.5f * tint);
        if (id % 2) col(0.6f * tint, 0.65f * tint, 0.55f * tint);
        rect(x, 125, 140, h + 100);
        col(0.4f, 0.55f, 0.7f);
        for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) rect(x + 15 + a * 40.0f, 260 + b * 38.0f, 22, 24);
    }
    glEnable(GL_BLEND);
    glBegin(GL_QUADS);
    col(1, 0.97f, 0.9f, 0.0f);
    glVertex2f(0, 330);
    glVertex2f(W, 330);
    col(1, 0.97f, 0.9f, 0.34f);
    glVertex2f(W, 125);
    glVertex2f(0, 125);
    glEnd();   // atmospheric haze
    // ground: footpath + road
    col(0.7f * tint, 0.7f * tint, 0.68f * tint);
    rect(0, 95, W, 30);
    col(0.3f * tint, 0.3f * tint, 0.33f * tint);
    rect(0, 0, W, 95);
    for (int i = 0; i < 260; i++)
    {
        float v = 0.18f + 0.25f * ((i * 37) % 10) / 10.0f;    // asphalt speckle
        col(v, v, v + 0.02f, 0.5f);
        glPointSize(1.5f);
        glBegin(GL_POINTS);
        glVertex2f(fmodf(i * 53.7f - cam, W + 0.0f) < 0 ? 0 : fmodf(i * 53.7f - cam + 4000, W), 4 + fmodf(i * 29.3f, 88));
        glEnd();
    }
    glBegin(GL_QUADS);
    col(0, 0, 0, 0.0f);
    glVertex2f(0, 60);
    glVertex2f(W, 60);
    col(0, 0, 0, 0.18f);
    glVertex2f(W, 0);
    glVertex2f(0, 0);
    glEnd();
    col(0.9f, 0.9f, 0.9f);
    for (int i = -1; i < 12; i++) rect(i * 130.0f - fmodf(cam, 130.0f), 46, 60, 4);
    // near layer (parallax 1.0): shops, trees, poles
    for (int i = 0; i < 30; i++)
    {
        float wx = 330 + i * 160.0f, sx = wx - cam;
        if (sx < -170 || sx > W + 10) continue;
        if (fabsf(wx - gateX) < 230 || fabsf(wx - homeX) < 170) continue;
        drawShop(sx, i, tint);
    }
    for (int i = 0; i < 20; i++)
    {
        float sx = 280 + i * 330.0f - cam;
        if (sx < -50 || sx > W + 50) continue;
        drawTree(sx, 100, 0.85f, 2 * sinf(gClock + i));
    }
    for (int i = 0; i < 20; i++)
    {
        float sx = 480 + i * 400.0f - cam;
        if (sx < -20 || sx > W + 20) continue;
        col(0.3f, 0.25f, 0.2f);
        rect(sx, 100, 6, 220);
        rect(sx - 20, 300, 46, 5);
        line(sx - 400, 292, sx, 300, 1);
    }
    if (homeX > -300 && homeX - cam > -300 && homeX - cam < W + 50) drawHome(homeX - cam, tint);
    if (gateX - cam > -300 && gateX - cam < W + 300) drawGate(gateX - cam, tint);
}
inline void drawPedestrian(float x, float y, float s, int id, float spd)
{
    Pose p = walkPose(gClock * 5 + id, 0.8f);
    Look L = npcLook(id + 1);
    p.sandalOn[0] = p.sandalOn[1] = (id % 2);
    p.barefoot = false;
    drawPerson(x, y, s, spd >= 0 ? 1 : -1, p, L);
}


// street traffic drawn in front of the scrolling street
inline void drawTraffic(float rick)
{
    float ox = 1300 - fmodf(gClock * 150, 1700.0f);                     // oncoming rickshaw (mirrored)
    glPushMatrix();
    glTranslatef(ox, 0, 0);
    glScalef(-1, 1, 1);
    drawRickshaw(0, 52, -gClock * 400, gClock * 300, 1, true, 0.6f, 3);
    glPopMatrix();
    drawCNG(fmodf(gClock * -200 + 2300, 1900.0f) - 300, 40, 0.8f, true);
    drawBus(fmodf(gClock * -130 + 3300, 2600.0f) - 300, 58, 0.78f, true);
    (void)rick;
}

// ============================================================
//  scenes_c.h - Scene 6 Rickshaw ride, Scene 7 University campus
// ============================================================
// ---------------- SCENE 6 : walk to rickshaw and ride to the university ----------------
inline void sceneRickshaw()
{
    float hrs = lerpf(8.1f, 8.5f, lin(gT, 0, gDur));
    float ride = prog(gT, 4.6f, 16.0f), wx = 380 + 1000 * ride;
    float sxr = 380 + 180 * prog(gT, 4.6f, 10.0f), cam = wx - sxr;
    drawStreet(cam, hrs, 1750, 40);
    // pedestrians on the footpath (world coordinates)
    for (int i = 0; i < 5; i++)
    {
        float wxp = 560 + i * 230 + gClock * 22 * (i % 2 ? 1 : -1);
        drawPedestrian(wxp - cam, 100, 0.62f, i, i % 2 ? 1 : -1);
    }
    float whAng = -(wx - 380) / 32.0f * 57.3f, pedal = (wx - 380) * 2.4f;
    bool boarded = gT >= 3.4f;
    drawRickshaw(wx - cam, 15, whAng, pedal, boarded ? 1 : 0, true, 1.0f, 0);
    if (!boarded)                                           // student walks out of the house and steps up
    {
        float w = prog(gT, 0.4f, 3.0f), up = prog(gT, 3.0f, 3.4f);
        float x = lerpf(168, 392, w) - cam, y = lerpf(105, 62, prog(gT, 0.4f, 1.6f)) + 24 * up;
        Pose p = walkPose(gClock * 7, 0.9f);
        p.pack = true;
        p.sandalOn[0] = p.sandalOn[1] = true;
        if (gT < 0.4f || gT > 3.0f)
        {
            p = newPose();
            p.pack = true;
            p.sandalOn[0] = p.sandalOn[1] = true;
        }
        drawPerson(x, y, 0.85f, 1, p, mainLook());
    }
    if (gT > 3.6f && gT < 4.6f)
    {
        col(0.2f, 0.2f, 0.2f);    // "let's go"
        text(wx - cam + 100, 270, "Chalo, mama!", GLUT_BITMAP_HELVETICA_12);
    }
    drawTraffic(wx);
    timeBadge(hrs);
    if (gT > 14.5f)
    {
        glEnable(GL_BLEND);
        col(0, 0, 0, 0.5f);
        rrect(330, 520, 340, 34, 8);
        col(1, 1, 1);
        textC(500, 530, "Varendra University", GLUT_BITMAP_HELVETICA_18);
    }
}

// ---------------- reusable 10-floor building ----------------
// highlight = floor number (1..10) to glow, 0 = none
inline void drawBuilding10(float x, float y, float w, float fh, int highlight, float tint)
{
    brickRect(x, y, w, fh * 10 + 14, tint);
    col(0.55f * tint, 0.25f * tint, 0.22f * tint);
    rect(x - 6, y + fh * 10 + 14, w + 12, 12);
    for (int f = 0; f < 10; f++)
    {
        float fy = y + 10 + f * fh;
        bool hl = (highlight == f + 1);
        if (hl)
        {
            glEnable(GL_BLEND);
            col(1, 0.9f, 0.2f, 0.45f + 0.25f * sinf(gClock * 5));
            rect(x - 4, fy - 3, w + 8, fh - 2);
        }
        for (int k = 0; k < 6; k++)
        {
            float wx0 = x + 8 + k * (w - 16) / 6.0f;
            if (hl) col(1, 0.95f, 0.5f);
            else if ((f * 7 + k * 3) % 5 == 0) col(1, 0.9f, 0.55f);
            else col(0.55f * tint, 0.75f * tint, 0.95f * tint);
            rect(wx0, fy + 4, (w - 16) / 6.0f - 5, fh - 11);
        }
        col(0.9f * tint, 0.85f * tint, 0.75f * tint);
        rect(x - 2, fy - 2, w + 4, 4);
    }
    col(0.3f, 0.2f, 0.12f);
    rect(x + w / 2 - 17, y, 34, fh * 0.9f);
    col(0.7f, 0.85f, 1);
    rect(x + w / 2 - 14, y + 2, 28, fh * 0.9f - 6);
}
// ---------------- SCENE 7 : the campus ----------------
inline void sceneCampus()
{
    float hrs = 8.62f;
    float top[3], bot[3];
    skyAt(hrs, top, bot);
    float zoom = 1 + 0.55f * prog(gT, 8.4f, 12.0f);
    glPushMatrix();
    glTranslatef(800, 250, 0);
    glScalef(zoom, zoom, 1);
    glTranslatef(-800, -250, 0);
    rectGrad(0, 100, W, 500, bot[0], bot[1], bot[2], top[0], top[1], top[2]);
    for (int i = 0; i < 3; i++) drawCloud(fmodf(gClock * (6 + i * 2) + i * 400, 1200) - 100, 500 - i * 30, 1.0f, 0.8f);
    // background campus buildings
    col(0.75f, 0.6f, 0.5f);
    rect(560, 130, 120, 120);
    rect(910, 130, 100, 160);
    col(0.5f, 0.2f, 0.2f);
    rect(556, 250, 128, 10);
    rect(906, 290, 108, 10);
    col(0.5f, 0.7f, 0.9f);
    for (int a = 0; a < 3; a++)
    {
        rect(575 + a * 35.0f, 170, 20, 30);
        rect(575 + a * 35.0f, 210, 20, 25);
    }
    for (int a = 0; a < 3; a++)
    {
        rect(922 + a * 30.0f, 170, 18, 30);
        rect(922 + a * 30.0f, 220, 18, 30);
        rect(922 + a * 30.0f, 260, 18, 24);
    }
    drawBuilding10(725, 130, 170, 34, 0, 1.0f);
    // lawn, path, road
    rectGrad(0, 100, W, 40, 0.2f, 0.55f, 0.2f, 0.25f, 0.6f, 0.25f);
    col(0.3f, 0.65f, 0.28f);
    rect(0, 100, W, 36);
    col(0.85f, 0.8f, 0.7f);
    quad(430, 100, 640, 100, 820, 136, 760, 136);
    col(0.3f, 0.3f, 0.33f);
    rect(0, 0, W, 78);
    col(0.72f, 0.72f, 0.7f);
    rect(0, 78, W, 26);
    col(0.9f, 0.9f, 0.9f);
    for (int i = 0; i < 9; i++) rect(i * 130.0f - fmodf(gClock * 20, 130.0f), 38, 60, 4);
    drawTree(110, 118, 1.0f, 2 * sinf(gClock));
    drawTree(660, 118, 0.8f, 2 * sinf(gClock + 1));
    drawTree(960, 110, 1.0f, 2 * sinf(gClock + 2));
    drawTree(930, 120, 0.7f, 2 * sinf(gClock + 3));
    // flowers
    for (int i = 0; i < 14; i++)
    {
        col(i % 2 ? 1 : 0.95f, i % 2 ? 0.4f : 0.8f, 0.4f);
        circle(40 + i * 55.0f + (i % 3) * 8, 108 + (i % 4) * 6.0f, 3, 8);
    }
    drawGate(480, 1.0f);
    drawFlag(690, 124, 1.0f, gClock);
    // other students walking around / entering
    for (int i = 0; i < 6; i++)
    {
        float dir = (i % 2) ? 1 : -1;
        float xx = fmodf(i * 170.0f + gClock * 24 * dir + 1600, 1100.0f) - 50;
        if (dir < 0) xx = 1050 - fmodf(i * 170.0f + gClock * 24 + 1600, 1100.0f);
        float yy = 100 + (i % 3) * 14;
        Pose p = walkPose(gClock * 4 + i * 2, 0.8f);
        p.pack = (i % 2) == 0;
        p.sandalOn[0] = p.sandalOn[1] = false;
        drawPerson(xx, yy, 0.6f - (i % 3) * 0.03f, (int)dir, p, npcLook(i));
    }
    // rickshaw + student
    bool seated = gT < 1.6f;
    float arrive = prog(gT, 0, 1.2f);
    float rx = lerpf(-200, 80, arrive);
    drawRickshaw(rx, 10, -rx * 3.0f, (gT < 1.2f) ? rx * 4.0f : 0, seated ? 1 : 0, true, 1.0f, 0);
    Look L = mainLook();
    if (!seated)
    {
        float off = prog(gT, 1.6f, 2.6f), walk = prog(gT, 4.8f, 11.0f);
        float x = lerpf(rx + 20, 230, off), y = lerpf(70, 52, off);
        int face = 1;
        Pose p = newPose();
        p.pack = true;
        p.sandalOn[0] = p.sandalOn[1] = true;
        p.eyes = 1;
        if (gT >= 2.6f && gT < 3.6f)
        {
            float u = prog(gT, 2.6f, 3.0f);    // hands money
            p.armR = 100 * u;
            p.foreR = 20;
            p.lean = 4;
        }
        else if (gT >= 3.6f && gT < 4.8f)
        {
            float u = sinf(prog(gT, 3.6f, 4.8f) * PI);    // adjusts straps
            p.armR = 140 * u;
            p.foreR = 110 * u;
            p.armL = 120 * u;
            p.foreL = 100 * u;
        }
        else if (gT >= 4.8f)
        {
            x = lerpf(230, 780, walk);
            y = lerpf(52, 128, prog(walk, 0.15f, 1.0f));
            p = walkPose(x * 0.07f, 0.9f);
            p.pack = true;
            p.sandalOn[0] = p.sandalOn[1] = true;
        }
        float sc = lerpf(0.85f, 0.62f, prog(walk, 0.2f, 1.0f));
        if (gT >= 2.6f && gT < 3.6f)
        {
            float u = prog(gT, 2.8f, 3.4f);    // 100 taka note
            col(0.3f, 0.7f, 0.35f);
            rect(lerpf(x + 40, rx + 125, u), 160 + 8 * u, 14, 7);
        }
        drawPerson(x, y, sc, face, p, L);
        if (gT > 3.0f && gT < 4.2f)
        {
            col(1, 1, 1);
            text(rx + 90, 270, "Thanks, vaiya!", GLUT_BITMAP_HELVETICA_12);
        }
    }
    glPopMatrix();
    timeBadge(8.62f);
}


// ============================================================
//  scenes_d.h - Scene 8 building exterior + stairs, Scene 9 corridor/classroom entry
//  Also holds the shared classroom set (drawClassroom) used by scenes 9-12.
// ============================================================
// ---------------- SCENE 8 : 10-floor building, then the stairs ----------------
inline void drawFloorPanel(int cur, float flash)
{
    col(0.1f, 0.1f, 0.12f);
    rrect(330, 500, 270, 80, 10);
    col(0.8f, 0.8f, 0.85f);
    text(346, 558, "FLOOR", GLUT_BITMAP_HELVETICA_12);
    for (int i = 1; i <= 5; i++)
    {
        bool on = (i == cur);
        if (on) col(1, 0.8f + 0.2f * flash, 0.2f);
        else col(0.35f, 0.35f, 0.4f);
        circle(360 + i * 40.0f, 520, 15, 16);
        col(0.05f, 0.05f, 0.05f);
        char b[4];
        sprintf(b, "%d", i);
        textC(360 + i * 40.0f, 515, b, GLUT_BITMAP_HELVETICA_18);
    }
}
inline void drawStairsFlight(int k)          // k = 0..3 ; floors are 100 px apart
{
    bool ltr = (k % 2 == 0);
    float yb = 70 + k * 100.0f;
    for (int i = 0; i < 12; i++)
    {
        float x = ltr ? 170 + i * 50.0f : 770 - (i + 1) * 50.0f, y = yb + i * 8.33f;
        col(0.62f, 0.62f, 0.66f);
        rect(x, y, 50, 14);
        col(0.8f, 0.8f, 0.84f);
        rect(x, y + 14, 50, 3);
        col(0.45f, 0.45f, 0.5f);
        rect(x, y - 6, 50, 6);
    }
    col(0.4f, 0.25f, 0.15f);
    line(ltr ? 170 : 770, yb + 60, ltr ? 770 : 170, yb + 160, 4);   // handrail
}
inline void sceneBuilding()
{
    float hrs = 8.75f;
    Look L = mainLook();
    if (gT < 7.2f)                                                     // ----- exterior -----
    {
        float top[3], bot[3];
        skyAt(hrs, top, bot);
        rectGrad(0, 0, W, H, bot[0], bot[1], bot[2], top[0], top[1], top[2]);
        float z = 1 + 0.12f * lin(gT, 0, 7);
        glPushMatrix();
        glTranslatef(500, 300, 0);
        glScalef(z, z, 1);
        glTranslatef(-500, -300, 0);
        for (int i = 0; i < 3; i++) drawCloud(fmodf(gClock * (7 + i * 3) + i * 380, 1200) - 100, 540 - i * 25, 0.9f, 0.7f);
        rectGrad(0, 0, W, 60, 0.25f, 0.55f, 0.25f, 0.3f, 0.6f, 0.28f);
        col(0.8f, 0.76f, 0.68f);
        rect(0, 30, W, 22);
        int hl = (gT < 1.0f) ? 0 : (gT < 4.5f ? 1 + (int)((gT - 1.0f) / 0.7f) : 5);
        if (hl > 5) hl = 5;
        drawBuilding10(400, 52, 220, 48, hl, 1.0f);
        for (int f = 1; f <= 10; f++)
        {
            char b[8];
            sprintf(b, "%d", f);
            col(f == hl ? 1 : 0.2f, f == hl ? 0.9f : 0.2f, f == hl ? 0.2f : 0.25f);
            text(365, 52 + 10 + (f - 1) * 48.0f + 22, b, GLUT_BITMAP_HELVETICA_18);
        }
        if (gT > 4.5f)
        {
            float a = prog(gT, 4.5f, 5.2f);
            col(0.9f, 0.1f, 0.15f, a);
            text(650, 52 + 10 + 4 * 48.0f + 22, "<-- 5th Floor : Classroom", GLUT_BITMAP_HELVETICA_18);
            col(0.1f, 0.1f, 0.2f, a);
            textC(510, 580, "10-Floor Academic Building", GLUT_BITMAP_HELVETICA_18);
        }
        drawTree(150, 55, 1.2f, 2 * sinf(gClock));
        drawTree(850, 55, 1.0f, 2 * sinf(gClock + 1));
        drawTree(950, 55, 0.8f, 2 * sinf(gClock + 2));
        float w = prog(gT, 0.3f, 6.2f);
        float x = lerpf(60, 510, w);
        if (gT < 6.6f)
        {
            Pose p = walkPose(x * 0.08f, 0.9f);
            p.pack = true;
            p.sandalOn[0] = p.sandalOn[1] = true;
            if (w >= 1) p = newPose();
            drawPerson(x, 36, 0.38f, 1, p, L);
        }
        glPopMatrix();
    }
    else                                                               // ----- inside the stairwell -----
    {
        float t = gT - 7.4f;
        rectGrad(0, 0, W, H, 0.86f, 0.84f, 0.78f, 0.9f, 0.88f, 0.82f);
        for (int f = 0; f < 5; f++)
        {
            float yb = 70 + f * 100.0f;
            col(0.45f, 0.45f, 0.5f);
            rect(0, yb - 22, W, 16);
            col(0.2f, 0.2f, 0.3f);
            rect(20, yb + 10, 36, 40);
            col(1, 1, 1);
            char b[4];
            sprintf(b, "%d", f + 1);
            textC(38, yb + 24, b, GLUT_BITMAP_HELVETICA_18);
        }
        for (int k = 0; k < 4; k++) drawStairsFlight(k);
        int cur = 1;
        float u = 0;
        int fl = 0;
        if (t > 0)
        {
            fl = (int)(t / 2.3f);
            if (fl > 3) fl = 4;
            u = (fl >= 4) ? 1.0f : lin(fmodf(t, 2.3f), 0, 2.3f);
            cur = fl + 1;
            if (u > 0.9f && fl < 4) cur = fl + 2;
        }
        if (fl >= 4) cur = 5;
        float flash = 0.5f + 0.5f * sinf(gClock * 8);
        drawFloorPanel(cur, (cur == 5) ? flash : 0);
        int fk = (fl > 3) ? 3 : fl;
        bool ltr = (fk % 2 == 0);
        float ux = ltr ? lerpf(170, 770, u) : lerpf(770, 170, u), uy = 70 + fk * 100.0f + 100 * u + 14;
        if (fl >= 4)
        {
            ux = 170;    // top landing (floor 5)
            uy = 470 + 14;
        }
        if (t < 0)
        {
            ux = 130;
            uy = 84;
        }
        Pose p = walkPose(gClock * 7, 0.9f);
        p.pack = true;
        p.sandalOn[0] = p.sandalOn[1] = true;
        p.lean = 6;
        if (fl >= 4 || t < 0) p = newPose(), p.pack = true, p.sandalOn[0] = p.sandalOn[1] = true;
        if (t < 0) p = walkPose(gClock * 7, 0.9f), p.pack = true, p.sandalOn[0] = p.sandalOn[1] = true;
        drawPerson(ux, uy - 14, 0.5f, ltr ? 1 : -1, p, L);
        if (fl >= 4)
        {
            col(0.9f, 0.1f, 0.15f);
            textC(500, 470, "5th Floor reached!", GLUT_BITMAP_TIMES_ROMAN_24);
        }
    }
    timeBadge(hrs + 0.1f * lin(gT, 0, gDur));
}


struct Seat
{
    float x, y, s;
    int look;
};
const Seat SEATS[7] = {{650,85,0.85f,-1},{770,85,0.85f,1},{890,85,0.85f,2},{620,140,0.7f,3},{740,140,0.7f,4},{860,140,0.7f,5},{970,140,0.7f,6}};

// ---------- classroom set (wall facing the camera) ----------
inline void drawClassroomBG(float dark)
{
    col(0.9f, 0.88f, 0.78f);
    rect(0, 120, W, 480);
    rectGrad(0, 0, W, 120, 0.5f, 0.5f, 0.55f, 0.65f, 0.65f, 0.7f);
    col(0.7f, 0.68f, 0.6f);
    rect(0, 120, W, 10);
    col(0.55f, 0.55f, 0.6f);
    rect(50, 220, 500, 222);
    col(0.98f, 0.98f, 0.98f);
    rect(58, 228, 484, 206);     // whiteboard
    col(0.4f, 0.4f, 0.45f);
    rect(58, 214, 484, 8);
    col(0.9f, 0.2f, 0.2f);
    rect(300, 222, 20, 5);
    glEnable(GL_BLEND);
    col(1, 1, 1, 0.10f);
    quad(120, 228, 220, 228, 330, 434, 230, 434);
    quad(300, 228, 340, 228, 450, 434, 410, 434);     // board sheen
    float top[3], bot[3];
    skyAt(9.0f, top, bot);                                                              // windows
    for (int i = 0; i < 2; i++)
    {
        float wx = 590 + i * 150.0f;
        col(0.8f, 0.8f, 0.8f);
        rect(wx - 4, 296, 138, 178);
        rectGrad(wx, 300, 130, 170, bot[0], bot[1], bot[2], top[0], top[1], top[2]);
        col(0.8f, 0.8f, 0.8f);
        rect(wx + 62, 300, 6, 170);
        rect(wx, 380, 130, 6);
    }
    col(0.05f, 0.3f, 0.22f);
    rrect(110, 452, 380, 34, 6);
    col(1, 1, 1);
    textC(300, 462, "Dept. of Computer Science & Engineering", GLUT_BITMAP_HELVETICA_18);
    drawFlag(885, 424, 0.55f, gClock);
    col(0.35f, 0.2f, 0.1f);
    rect(905, 120, 90, 290);
    col(0.5f, 0.3f, 0.15f);
    rect(913, 128, 74, 274);
    col(0.9f, 0.8f, 0.3f);
    circle(925, 260, 5);
    col(0.4f, 0.25f, 0.12f);
    rect(60, 120, 130, 70);
    rect(66, 110, 8, 20);
    rect(176, 110, 8, 20);
    col(0.2f, 0.5f, 0.8f);
    rect(90, 190, 30, 6);  // teacher's desk
    for (int i = 0; i < 3; i++)
    {
        float fx = 250 + i * 250.0f, a = gClock * 9 + i;
        col(0.25f, 0.25f, 0.3f);
        rect(fx - 2, 545, 4, 55);
        circle(fx, 545, 8);
        for (int b = 0; b < 3; b++)
        {
            float aa = a + b * 2.09f;
            col(0.4f, 0.4f, 0.45f);
            line(fx - 70 * cosf(aa), 543 + 5 * sinf(aa), fx + 70 * cosf(aa), 543 - 5 * sinf(aa), 5);
        }
    }
    (void)dark;
}
inline void drawBench(int i)
{
    const Seat& S = SEATS[i];
    shadow(S.x - 30 * S.s, S.y + 2, 70 * S.s, 6 * S.s, 0.3f);
    col(0.45f, 0.3f, 0.18f);
    rect(S.x - 14 * S.s, S.y + 38 * S.s, 44 * S.s, 7 * S.s);
    rect(S.x - 4 * S.s, S.y, 6 * S.s, 38 * S.s);
}
inline void drawDesk(int i)
{
    const Seat& S = SEATS[i];
    col(0.6f, 0.4f, 0.22f);
    rect(S.x - 84 * S.s, S.y + 72 * S.s, 70 * S.s, 8 * S.s);
    rect(S.x - 76 * S.s, S.y, 6 * S.s, 72 * S.s);
    rect(S.x - 26 * S.s, S.y, 6 * S.s, 72 * S.s);
}
inline Pose seatedPose()
{
    Pose p = newPose();
    p.sit = true;
    p.thighL = p.thighR = 90;
    p.kneeL = p.kneeR = 90;
    p.armL = p.armR = 60;
    p.foreL = p.foreR = 40;
    p.sandalOn[0] = p.sandalOn[1] = true;
    return p;
}
// calm class pose: chatting / preparing notebooks
inline Pose calmPose(int i, bool talk)
{
    Pose p = seatedPose();
    float w = sinf(gClock * 6 + i * 2);
    if (talk)
    {
        p.mouth = (w > 0) ? 1 : 3;
        p.headTilt = 4 * sinf(gClock * 2 + i);
    }
    if (i % 3 == 2)
    {
        p.propR = 2;
        p.armR = 55 + 4 * w;
        p.foreR = 50;
        p.lean = 8;
    }
    return p;
}
// stressed reaction r = 0..1 per student
inline Pose reactPose(int i, float r)
{
    Pose p = seatedPose();
    float w = sinf(gClock * 10 + i);
    switch (i)
    {
    case 0:
        p.lean = 10 * r;
        p.armL = p.armR = 60 + 100 * r;
        p.foreL = p.foreR = 40 + 80 * r;
        p.brow = -r;
        p.mouth = 2;
        p.eyes = 1 - 0.3f * r;
        p.headTilt = 8 * r * w;
        break;
    case 1:
        p.armL = p.armR = 60 + 100 * r;
        p.foreL = p.foreR = 40 + 85 * r;
        p.mouth = 2;
        p.brow = -r;
        p.headTilt = 6 * r;
        break;                  // holds his head
    case 2:
        p.propR = 2;
        p.armR = 65 + 6 * w * r;
        p.foreR = 55 + 10 * w;
        p.lean = 14 * r;
        p.mouth = 3;
        p.brow = 0.5f * r;
        break;               // scribbles notes fast
    case 3:
        p.mouth = 1;
        p.eyes = 1;
        p.brow = -r;
        p.headTilt = -10 * r;
        p.armR = 60;
        break;                                                    // shocked
    case 4:
        p.headTilt = 14 * r;
        p.mouth = 3;
        p.armR = 60 + 100 * r;
        p.foreR = 60 + 40 * r * w;
        p.brow = -0.6f * r;
        break;                     // confused, scratching head
    case 5:
        p.lean = 65 * r;
        p.headTilt = 20 * r;
        p.eyes = 1 - r;
        p.armL = p.armR = 70;
        p.foreL = p.foreR = 20;
        p.mouth = 2;
        break;           // head on desk
    default:
        p.mouth = 2;
        p.brow = -r;
        p.eyes = 1;
        p.headTilt = 5 * r * w;
        break;
    }
    return p;
}
inline void drawClassStudents(int mode, float t, bool mainSeated, float r)     // mode 0 calm, 1 quiet, 2 reacting
{
    int order[7] = {3, 4, 5, 6, 0, 1, 2};
    for (int k = 0; k < 7; k++)
    {
        int i = order[k];
        if (i == 0 && !mainSeated)
        {
            drawBench(0);
            drawDesk(0);
            continue;
        }
        drawBench(i);
        Pose p = (mode == 0) ? calmPose(i, true) : (mode == 1 ? calmPose(i, false) : reactPose(i, r));
        if (mode == 0 && i == 0) p = calmPose(0, false);
        if (i == 0 && mode != 2)
        {
            p = seatedPose();
            p.eyes = 1;
            p.mouth = 0;
        }
        Look L = (i == 0) ? mainLook() : npcLook(SEATS[i].look + 1);
        if (i == 0) p.pack = false;
        drawPerson(SEATS[i].x, SEATS[i].y, SEATS[i].s, (mode == 2 && i == 3) ? 1 : -1, p, L);
        drawDesk(i);
    }
    col(0.42f, 0.4f, 0.43f);
    if (mainSeated) rrect(700, 80, 34, 46, 8);      // his bag on the floor beside him
    (void)t;
}

// ---------------- SCENE 9 : corridor, classroom door, finding a seat ----------------
inline void sceneClassEnter()
{
    Look L = mainLook();
    if (gT < 5.0f)                                             // ----- fifth floor corridor -----
    {
        rectGrad(0, 0, W, 130, 0.6f, 0.6f, 0.65f, 0.75f, 0.75f, 0.8f);
        col(0.88f, 0.85f, 0.75f);
        rect(0, 130, W, 470);
        col(0.7f, 0.65f, 0.55f);
        rect(0, 130, W, 10);
        col(0.95f, 0.95f, 0.9f);
        rect(0, 560, W, 40);
        for (int d = 0; d < 3; d++)
        {
            float dx = 130 + d * 330.0f;
            bool cls = (d == 2);
            col(0.4f, 0.25f, 0.12f);
            rect(dx, 140, 90, 270);
            if (cls && gT > 3.8f)
            {
                float o = prog(gT, 3.8f, 4.8f);
                col(0.1f, 0.1f, 0.12f);
                rect(dx + 4, 144, 82, 262);
                col(0.4f, 0.25f, 0.12f);
                rect(dx + 4, 144, 82 * (1 - o * 0.85f), 262);
            }
            else
            {
                col(0.55f, 0.35f, 0.18f);
                rect(dx + 6, 146, 78, 258);
            }
            col(0.2f, 0.4f, 0.8f);
            rect(dx + 12, 420, 66, 24);
            col(1, 1, 1);
            char b[16];
            sprintf(b, "50%d", d + 1);
            textC(dx + 45, 427, b, GLUT_BITMAP_HELVETICA_12);
        }
        col(0.15f, 0.5f, 0.25f);
        rrect(20, 480, 150, 50, 8);
        col(1, 1, 1);
        text(34, 498, "FLOOR 5", GLUT_BITMAP_TIMES_ROMAN_24);
        col(0.85f, 0.2f, 0.2f);
        text(720, 470, "<- Classroom 503", GLUT_BITMAP_HELVETICA_12);
        for (int i = 0; i < 5; i++)
        {
            col(1, 1, 0.9f);
            rect(100 + i * 200.0f, 556, 80, 6);
        }
        float x = lerpf(60, 800, prog(gT, 0.2f, 4.0f));
        Pose p = walkPose(x * 0.07f, 0.9f);
        p.pack = true;
        p.sandalOn[0] = p.sandalOn[1] = true;
        if (gT > 4.0f) p = newPose(), p.pack = true;
        drawPerson(x, 75, 1.0f, 1, p, L);
    }
    else                                                       // ----- inside the classroom -----
    {
        drawClassroomBG(0);
        float en = prog(gT, 5.4f, 7.6f), look = sinf(prog(gT, 7.6f, 9.0f) * PI), go = prog(gT, 9.0f, 11.2f), sit = prog(gT, 11.4f, 12.2f);
        bool seated = gT > 12.0f;
        drawClassStudents(0, gT, seated, 0);
        if (!seated)
        {
            float x = lerpf(950, 880, en);
            x = lerpf(x, 700, go);
            float y = lerpf(55, 85, sit);
            Pose p = walkPose(x * 0.07f, 0.9f);
            p.pack = true;
            p.sandalOn[0] = p.sandalOn[1] = true;
            if (gT > 7.6f && gT < 9.0f)
            {
                p = newPose();    // looking for a seat
                p.pack = true;
                p.headTilt = 18 * look;
                p.eyes = 1;
                p.sandalOn[0] = p.sandalOn[1] = true;
                p.armR = 20;
            }
            if (gT > 10.9f)
            {
                p = newPose();    // sets bag down
                p.armR = 20;
                p.sandalOn[0] = p.sandalOn[1] = true;
                p.pack = (gT < 11.2f);
            }
            if (gT > 11.4f)
            {
                p = seatedPose();
                y = 85;
                x = 650;
            }
            drawPerson(x, y, 0.85f, -1, p, L);
            if (gT > 7.6f && gT < 9.0f)
            {
                col(1, 1, 1);
                drawSpeech(740, 330, 120, 30, x - 10, 250);
                col(0.1f, 0.1f, 0.1f);
                text(752, 340, "Any seat free?", GLUT_BITMAP_HELVETICA_12);
            }
        }
        else
        {
            drawPerson(650, 85, 0.85f, -1, seatedPose(), L);
            drawDesk(0);
        }
        if (gT > 6)
        {
            col(1, 1, 1);
            drawSpeech(760, 270 + 0, 80, 26, 790, 230);
            col(0.2f, 0.2f, 0.2f);
            text(772, 278, (fmodf(gClock, 1.4f) < 0.7f) ? "haha..." : "notes?", GLUT_BITMAP_HELVETICA_12);
        }
        drawClock(120, 520, 34, 9.0f);
        col(0, 0, 0, 0.5f);
        rrect(70, 462, 100, 28, 8);
        col(1, 0.95f, 0.6f);
        textC(120, 470, "9:00 AM", GLUT_BITMAP_HELVETICA_18);
    }
    float fl = prog(gT, 4.6f, 5.0f) * (1 - prog(gT, 5.0f, 5.4f));
    overlay(0, 0, 0, fl);          // door cut
}


// ============================================================
//  scenes_e.h / scenes_f.h - Scenes 9-12: classroom entry, lecture, announcements, stress
// ============================================================
bool gAltNames = false;      // finale uses the longer labels
const char* TITLE = "Active Computer Graphics";
inline void boardText(float typed, bool subtitle)
{
    col(0.1f, 0.15f, 0.5f);
    textType(100, 340, TITLE, typed, GLUT_BITMAP_TIMES_ROMAN_24);
    textType(101, 340, TITLE, typed, GLUT_BITMAP_TIMES_ROMAN_24);
    textType(100, 341, TITLE, typed, GLUT_BITMAP_TIMES_ROMAN_24);
    if (subtitle)
    {
        col(0.8f, 0.2f, 0.2f);
        text(100, 295, "Today's Lecture", GLUT_BITMAP_HELVETICA_18);
        line(100, 290, 100 + textW("Today's Lecture"), 290, 2);
    }
}
// ---------------- SCENE 10 : teacher enters and writes the title ----------------
inline void sceneTeacher()
{
    drawClassroomBG(0);
    drawClassStudents(gT < 2.2f ? 0 : 1, gT, true, 0);
    Look T = teacherLook();
    float n = (float)strlen(TITLE);
    float typed = n * lin(gT, 5.0f, 9.6f);
    char buf[64];
    strncpy(buf, TITLE, (int)typed);
    buf[(int)typed] = 0;
    boardText(typed, gT > 9.8f);
    float tx, ts = 1.3f;
    Pose p = newPose();
    p.sandalOn[0] = p.sandalOn[1] = false;
    int face = -1;
    if (gT < 4.0f)
    {
        tx = lerpf(940, 560, prog(gT, 0.3f, 3.6f));
        p = walkPose(tx * 0.06f, 0.9f);
    }
    else
    {
        float wx = 100 + textW(buf, GLUT_BITMAP_TIMES_ROMAN_24) + 50;
        tx = (gT < 5.0f) ? 560 : lerpf(560, wx, 0.99f);
        if (gT < 5.0f) tx = 560;
        else tx = fmaxf(wx, 190);
        if (gT < 5.0f)
        {
            p.armR = lerpf(10, 90, prog(gT, 4.0f, 4.6f));
            p.foreR = 20;
            p.propR = (gT > 4.4f) ? 2 : 0;
        }
        else
        {
            p.armR = 140 + 8 * sinf(gClock * 9);
            p.foreR = 10 + 6 * sinf(gClock * 9 + 1);
            p.propR = 2;
            p.armL = 5;
            p.mouth = 3;
            p.lean = -2;
        }
        if (gT > 9.6f)
        {
            p.armR = lerpf(140, 20, prog(gT, 9.6f, 10.4f));
            p.foreR = 10;
            p.propR = 2;
            p.lean = 0;
        }
    }
    drawPerson(tx, 78, ts, face, p, T);
    if (gT < 2.2f)
    {
        col(1, 1, 1);
        drawSpeech(480, 460, 180, 28, 560, 400);
        col(0.1f, 0.1f, 0.1f);
        text(492, 468, "Good morning, class!", GLUT_BITMAP_HELVETICA_12);
    }
    if (gT > 2.4f && gT < 4.2f)
    {
        col(0.2f, 0.2f, 0.2f);
        textC(750, 520, "(everyone becomes quiet)", GLUT_BITMAP_HELVETICA_12);
    }
    drawClock(120, 520, 34, 9.0f);
    col(0, 0, 0, 0.5f);
    rrect(70, 462, 100, 28, 8);
    col(1, 0.95f, 0.6f);
    textC(120, 470, "9:00 AM", GLUT_BITMAP_HELVETICA_18);
}

// ---------------- icon cards used by scenes 11, 12, 17 ----------------
inline void drawIconCard(int idx, float x, float y, float s, float shake, float alpha)
{
    static const char* nm1[7] = {"Assignment", "Class Test Preparation", "Project Submission", "Lab Report", "Lab Quiz", "Final Examination", "Graphics Practical"};
    static const char* nm2[7] = {"Assignment Submission", "Class Test", "Project Deadline", "Lab Report", "Lab Quiz", "Final Exam", "Computer Graphics Practical"};
    const char** nm = gAltNames ? nm2 : nm1;
    static const float cc[7][3] = {{0.95f,0.6f,0.2f},{0.3f,0.7f,0.9f},{0.5f,0.8f,0.4f},{0.75f,0.5f,0.9f},{0.95f,0.8f,0.2f},{0.9f,0.25f,0.25f},{0.2f,0.75f,0.7f}};
    const float CW = gAltNames ? 225.0f : 190.0f;                 // card width
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glPushMatrix();
    glTranslatef(x + shake * sinf(gClock * 40 + idx), y + shake * cosf(gClock * 33 + idx), 0);
    glScalef(s, s, 1);
    glRotatef(shake * 3 * sinf(gClock * 12 + idx * 2), 0, 0, 1);
    col(0, 0, 0, 0.25f * alpha);
    rrect(-62, -38, CW, 80, 10);
    col(cc[idx][0], cc[idx][1], cc[idx][2], alpha);
    rrect(-65, -35, CW, 80, 10);
    col(1, 1, 1, alpha);
    rrect(-56, -26, 42, 54, 4);                                          // icon plate
    col(0.2f, 0.2f, 0.3f, alpha);
    switch (idx)
    {
    case 0:
        for (int i = 0; i < 4; i++) line(-50, 16 - i * 10.0f, -22, 16 - i * 10.0f, 2);
        break;              // paper lines
    case 1:
        for (int i = 0; i < 3; i++)
        {
            rect(-50, 14 - i * 14.0f, 6, 6);
            line(-40, 17 - i * 14.0f, -22, 17 - i * 14.0f, 2);
        }
        break;
    case 2:
        col(0.9f, 0.7f, 0.2f, alpha);
        rect(-50, -12, 30, 22);
        rect(-50, 10, 14, 5);
        col(0.2f, 0.5f, 0.2f, alpha);
        tri(-45, -2, -25, -2, -35, 14);
        break;
    case 3:
        col(0.3f, 0.5f, 0.9f, alpha);
        tri(-35, 22, -52, -18, -18, -18);
        col(0.9f, 0.9f, 0.9f, alpha);
        rect(-41, 22, 12, 4);
        break;
    case 4:
        textC(-35, -8, "?", GLUT_BITMAP_TIMES_ROMAN_24);
        break;
    case 5:
        col(0.85f, 0.1f, 0.1f, alpha);
        textC(-35, 4, "A+", GLUT_BITMAP_HELVETICA_18);
        col(0.2f, 0.2f, 0.3f, alpha);
        line(-50, -14, -20, -14, 2);
        break;
    case 6:
        col(0.1f, 0.3f, 0.3f, alpha);
        tri(-50, -16, -20, -16, -35, 18);
        ring(-35, 0, 12, 2);
        break;
    }
    col(1, 1, 1, alpha);
    textC(30, 2, "", GLUT_BITMAP_HELVETICA_12);
    col(0.1f, 0.1f, 0.15f, alpha);
    text(-8, -3, nm[idx], GLUT_BITMAP_HELVETICA_12);
    glPopMatrix();
}

// ---------------- SCENE 11 : the announcement ----------------
inline void sceneAnnounce()
{
    drawClassroomBG(0);
    boardText((float)strlen(TITLE), true);
    float over = lin(gT, 1.5f, 14.0f);                                     // overwhelm builds up
    drawClassStudents(1, gT, true, 0);
    Look T = teacherLook();
    Pose p = newPose();
    float w = sinf(gClock * 5);
    float cnt = 0;
    for (int i = 0; i < 6; i++) if (gT > 1.8f + i * 2.2f) cnt++;
    p.armR = 80 + 30 * w * (1 + cnt * 0.15f);
    p.foreR = 30 + 20 * w;
    p.armL = 20 + 40 * sinf(gClock * 4 + 1);
    p.foreL = 30;
    p.mouth = 1;
    p.lean = 2;
    p.brow = 0.3f;
    drawPerson(580, 78, 1.3f, 1, p, T);
    static const char* say[6] = {"Assignment due next week!", "Class test is coming!", "Project submission soon!", "Lab report every week!", "Lab quiz on Sunday!", "And the Final Exam!"};
    static const float px[6] = {600, 740, 880, 650, 790, 910}, py[6] = {500, 470, 500, 395, 385, 400};
    for (int i = 0; i < 6; i++)
    {
        float t0 = 1.8f + i * 2.2f;
        if (gT < t0) continue;
        float k = prog(gT, t0, t0 + 0.4f);
        float over2 = 1.0f + 0.25f * sinf(prog(gT, t0, t0 + 0.4f) * PI) * 2;
        drawIconCard(i, px[i], py[i], k * over2 * (1 + 0.15f * over), 0.5f + 2.5f * over, 1);
    }
    int cur = (int)((gT - 1.8f) / 2.2f);
    if (cur > 5) cur = 5;
    if (gT > 1.8f)
    {
        float a = (gT < 13.5f) ? 1 : 0;
        if (a > 0)
        {
            drawSpeech(430, 470, 210, 30, 560, 395);
            col(0.1f, 0.1f, 0.1f);
            text(442, 479, say[cur < 0 ? 0 : cur], GLUT_BITMAP_HELVETICA_12);
        }
    }
    overlay(0.25f, 0.0f, 0.05f, 0.3f * over);
    drawClock(120, 520, 34, 9.0f + 0.4f * over);
}

// ---------------- SCENE 12 : everyone is stressed + close-up ----------------
// two-link arm from shoulder (sx,sy) to hand (hx,hy) with the elbow bending toward side bend (+1/-1); used for close-ups
inline void quadLimb(float x0, float y0, float x1, float y1, float w0, float w1, const float* c)
{
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy) + 0.001f, nx = -dy / l, ny = dx / l;
    glBegin(GL_QUADS);
    colK(c, 0.82f);
    glVertex2f(x0 + nx * w0 / 2, y0 + ny * w0 / 2);
    glVertex2f(x1 + nx * w1 / 2, y1 + ny * w1 / 2);
    colK(c, 1.05f);
    glVertex2f(x1, y1);
    glVertex2f(x0, y0);
    glVertex2f(x0, y0);
    glVertex2f(x1, y1);
    colK(c, 0.9f);
    glVertex2f(x1 - nx * w1 / 2, y1 - ny * w1 / 2);
    glVertex2f(x0 - nx * w0 / 2, y0 - ny * w0 / 2);
    glEnd();
}
inline void drawArmIK(float sx, float sy, float hx, float hy, float u, float f, int bend, float sc, const Look& L, float handRot)
{
    float dx = hx - sx, dy = hy - sy, d = sqrtf(dx * dx + dy * dy) + 0.001f;
    if (d > (u + f) * 0.995f) d = (u + f) * 0.995f;
    float ux = dx / (sqrtf(dx * dx + dy * dy) + 0.001f), uy = dy / (sqrtf(dx * dx + dy * dy) + 0.001f);
    float a = (u * u - f * f + d * d) / (2 * d), h = sqrtf(fmaxf(0, u * u - a * a));
    float ex = sx + ux * a - uy * h * bend, ey = sy + uy * a + ux * h * bend;
    quadLimb(sx, sy, ex, ey, 15 * sc, 12 * sc, sleeveCol(L));
    colK(sleeveCol(L), 1.0f);
    discFlat(sx, sy, 7.5f * sc);
    quadLimb(ex, ey, sx + ux * d, sy + uy * d, 11 * sc, 8 * sc, L.skin);
    colK(L.skin, 1.0f);
    discFlat(ex, ey, 5.5f * sc);
    glPushMatrix();
    glTranslatef(sx + ux * d, sy + uy * d, 0);
    glRotatef(handRot, 0, 0, 1);
    glScalef(sc * 1.15f, sc * 1.15f, 1);
    drawHand(L);
    glPopMatrix();
}
inline void stressLines(float cx, float cy, float r, float amt)
{
    col(0.9f, 0.1f, 0.1f);
    for (int i = 0; i < 12; i++)
    {
        float a = rad(i * 30.0f + 6 * sinf(gClock * 9 + i)), r0 = r + 10 * sinf(gClock * 12 + i) * amt;
        line(cx + r0 * cosf(a), cy + r0 * sinf(a), cx + (r0 + 30 * amt) * cosf(a), cy + (r0 + 30 * amt) * sinf(a), 3);
    }
}
inline void sceneStress()
{
    float r = prog(gT, 0.4f, 4.5f);
    if (gT < 6.0f)
    {
        drawClassroomBG(0);
        boardText((float)strlen(TITLE), true);
        drawClassStudents(2, gT, true, r);
        Look T = teacherLook();
        Pose p = newPose();
        p.mouth = 3;
        p.armR = 30 + 10 * sinf(gClock * 3);
        drawPerson(580, 78, 1.3f, 1, p, T);
        for (int i = 0; i < 6; i++)
        {
            float fx = 560 + i * 80.0f + 30 * sinf(gClock * 1.5f + i), fy = 440 + 40 * sinf(gClock * 2 + i * 1.7f);
            drawIconCard(i, fx, fy, 0.8f, 3.0f, 0.85f);
        }
        overlay(0.05f, 0, 0.1f, 0.45f * r);
        for (int i = 0; i < 4; i++)
        {
            stressLines(SEATS[i < 3 ? i : 0].x + 5, SEATS[i < 3 ? i : 0].y + 170 * SEATS[i < 3 ? i : 0].s, 26, r * 0.7f);
        }
        if (gT > 4.8f) overlay(0.9f, 0.05f, 0.05f, 0.5f * prog(gT, 4.8f, 6.0f));
    }
    else                                                              // ---- close-up of the main character ----
    {
        float k = prog(gT, 6.0f, 7.0f);
        rectGrad(0, 0, W, H, 0.12f, 0.05f, 0.12f, 0.04f, 0.02f, 0.08f);
        Look L = mainLook();
        Pose p = newPose();
        p.front = true;
        p.brow = -1;
        p.mouth = 2;
        p.eyes = 0.85f;
        p.headTilt = 4 * sinf(gClock * 6);
        float sc = lerpf(2.2f, 4.2f, k);
        drawBigHead(380, 250, sc, p, L);
        drawArmIK(380 - 50 * sc, 250 - 52 * sc, 380 - 22 * sc, 250 + 9 * sc, 36 * sc, 36 * sc, 1, sc * 0.55f, L, 180);     // both hands grip his head
        drawArmIK(380 + 50 * sc, 250 - 52 * sc, 380 + 22 * sc, 250 + 9 * sc, 36 * sc, 36 * sc, -1, sc * 0.55f, L, 180);
        stressLines(380, 250 + 6 * sc, 24 * sc, 1.0f * k);
        col(0.4f, 0.7f, 1);
        ellipse(380 + 22 * sc, 250 + 14 * sc - fmodf(gClock * 40, 20.0f), 3 * sc * 0.5f, 5 * sc * 0.5f);     // sweat drop
        float a = prog(gT, 7.0f, 8.0f);
        drawThoughtBubble(750, 400, 210, 140, 560, 330, a);
        static const int ic[5] = {0, 2, 3, 4, 5};
        for (int i = 0; i < 5; i++) drawIconCard(ic[i], 690 + (i % 3) * 78.0f + (i > 2 ? 40 : 0), 440 - (i / 3) * 90.0f, 0.55f * a, 1.5f, a);
        glEnable(GL_BLEND);
        col(0, 0, 0, 0.6f * prog(gT, 9.0f, 10.0f));
        rect(0, 0, W, 46);
        col(1, 1, 1, prog(gT, 9.0f, 10.0f));
        textC(500, 16, "How am I going to manage everything?", GLUT_BITMAP_TIMES_ROMAN_24);
        overlay(0, 0, 0, 0.0f);
        vignette(0.8f);
        overlay(1, 0.1f, 0.1f, 0.5f * (1 - prog(gT, 6.0f, 6.6f)));
    }
}


// ============================================================
//  scenes_g.h - Scene 13 return home, Scene 14 lunch, Scene 15 rest,
//               Scene 16 study session, Scene 17 final stress + end title
// ============================================================
inline float cutPulse(float t, float at)
{
    return prog(t, at - 0.25f, at) * (1 - prog(t, at, at + 0.25f));    // quick dip to black between shots
}

// ---------------- SCENE 13 : leaving the class and riding home ----------------
inline void sceneReturn()
{
    float hrs = 15.0f + 0.5f * lin(gT, 0, gDur);
    Look L = mainLook();
    if (gT < 3.0f)                                                     // --- leaves the classroom ---
    {
        drawClassroomBG(0);
        boardText((float)strlen(TITLE), true);
        float go = prog(gT, 0.8f, 3.0f), stand = prog(gT, 0.2f, 0.8f);
        drawClassStudents(0, gT, false, 0);
        Pose p = (gT < 0.8f) ? seatedPose() : walkPose(go * 18, 0.9f);
        p.pack = (gT > 0.5f);
        p.sandalOn[0] = p.sandalOn[1] = true;
        float x = lerpf(650, 960, go);
        float y = lerpf(85, 55, go);
        if (gT < 0.8f)
        {
            x = 650;
            y = 85;
        }
        if (gT > 0.2f) drawPerson(x, y, 0.85f, 1, p, L);
        else drawPerson(650, 85, 0.85f, -1, seatedPose(), L);
        (void)stand;
        overlay(1, 0.6f, 0.2f, 0.12f);
    }
    else if (gT < 7.5f)                                                // --- walks down from the 5th floor ---
    {
        float t = gT - 3.0f;
        rectGrad(0, 0, W, H, 0.86f, 0.84f, 0.78f, 0.9f, 0.88f, 0.82f);
        for (int f = 0; f < 5; f++)
        {
            float yb = 70 + f * 100.0f;
            col(0.45f, 0.45f, 0.5f);
            rect(0, yb - 22, W, 16);
            col(0.2f, 0.2f, 0.3f);
            rect(20, yb + 10, 36, 40);
            col(1, 1, 1);
            char b[4];
            sprintf(b, "%d", f + 1);
            textC(38, yb + 24, b, GLUT_BITMAP_HELVETICA_18);
        }
        for (int k = 0; k < 4; k++) drawStairsFlight(k);
        int fl = (int)(t / 1.1f);
        if (fl > 3) fl = 3;
        float u = lin(fmodf(t, 1.1f), 0, 1.1f);
        if (t >= 4.4f) u = 1;
        int fk = 3 - fl;
        bool ltr = (fk % 2 == 0);
        float s = 1 - u;
        float ux = ltr ? lerpf(170, 770, s) : lerpf(770, 170, s), uy = 70 + fk * 100.0f + 100 * s + 14;
        drawFloorPanel(5 - fl - (u > 0.9f ? 1 : 0) < 1 ? 1 : 5 - fl - (u > 0.9f ? 1 : 0), 0.5f);
        Pose p = walkPose(gClock * 9, 0.9f);
        p.pack = true;
        p.lean = -2;
        p.sandalOn[0] = p.sandalOn[1] = true;
        drawPerson(ux, uy - 14, 0.5f, ltr ? -1 : 1, p, L);
        overlay(1, 0.6f, 0.2f, 0.1f);
    }
    else if (gT < 10.5f)                                               // --- outside the building, finds a rickshaw ---
    {
        float t = gT - 7.5f;
        float top[3], bot[3];
        skyAt(15.4f, top, bot);
        rectGrad(0, 0, W, H, bot[0], bot[1], bot[2], top[0], top[1], top[2]);
        col(1, 0.85f, 0.4f, 0.5f);
        glEnable(GL_BLEND);
        circle(850, 450, 60);
        col(1, 0.95f, 0.7f);
        circle(850, 450, 36);
        rectGrad(0, 0, W, 90, 0.3f, 0.5f, 0.2f, 0.35f, 0.55f, 0.25f);
        col(0.8f, 0.76f, 0.68f);
        rect(0, 20, W, 24);
        col(0.3f, 0.3f, 0.33f);
        rect(0, 0, W, 20);
        drawBuilding10(120, 44, 220, 48, 0, 0.9f);
        drawTree(450, 50, 1.1f, 2 * sinf(gClock));
        float rx = 560;
        bool boarded = t > 2.4f;
        drawRickshaw(rx, 12, 0, 0, boarded ? 1 : 0, true, 1.0f, 1);
        float w = prog(t, 0.2f, 2.2f);
        float x = lerpf(230, rx + 30, w);
        if (!boarded)
        {
            Pose p = walkPose(x * 0.08f, 0.9f);
            p.pack = true;
            p.sandalOn[0] = p.sandalOn[1] = true;
            drawPerson(x, 50 + 20 * prog(t, 2.0f, 2.4f), 0.85f, 1, p, L);
        }
        overlay(1, 0.6f, 0.2f, 0.12f);
    }
    else                                                               // --- afternoon ride home ---
    {
        float t = gT - 10.5f, D = gDur - 10.5f;
        float ride = prog(t, 0.6f, D - 0.4f), wx = 300 + 950 * ride;
        float sxr = 300 + 220 * prog(t, 0.6f, 3.5f), cam = wx - sxr;
        drawStreet(cam, 15.5f, 80, 1390);
        for (int i = 0; i < 4; i++)
        {
            float wxp = 450 + i * 260 + gClock * 20 * (i % 2 ? 1 : -1);
            drawPedestrian(wxp - cam, 100, 0.62f, i + 2, i % 2 ? 1 : -1);
        }
        drawRickshaw(wx - cam, 15, -(wx - 300) / 32.0f * 57.3f, (wx - 300) * 2.4f, 1, true, 1.0f, 1);
        drawTraffic(wx);
        overlay(1, 0.55f, 0.15f, 0.18f);
        col(0, 0, 0, 0.55f);
        rrect(380, 520, 240, 40, 10);
        col(1, 0.9f, 0.5f);
        textC(500, 531, "Back home  -  3:30 PM", GLUT_BITMAP_HELVETICA_18);
    }
    timeBadge(hrs);
    overlay(0, 0, 0, cutPulse(gT, 3.0f));
    overlay(0, 0, 0, cutPulse(gT, 7.5f));
    overlay(0, 0, 0, cutPulse(gT, 10.5f));
}

// ---------------- SCENE 14 : lunch ----------------
inline void sceneLunch()
{
    Look L = mainLook();
    float top[3], bot[3];
    skyAt(15.6f, top, bot);
    col(0.95f, 0.9f, 0.8f);
    rect(0, 130, W, 470);
    rectGrad(0, 0, W, 130, 0.62f, 0.45f, 0.28f, 0.72f, 0.54f, 0.34f);
    col(0.82f, 0.76f, 0.66f);
    rect(0, 130, W, 10);
    col(0.9f, 0.9f, 0.9f);
    rect(100, 290, 220, 190);
    rectGrad(108, 298, 204, 174, bot[0], bot[1], bot[2], top[0], top[1], top[2]);
    col(0.9f, 0.9f, 0.9f);
    rect(207, 298, 6, 174);
    rect(108, 380, 204, 6);
    glEnable(GL_BLEND);
    glBegin(GL_QUADS);
    col(1, 0.85f, 0.5f, 0.3f);
    glVertex2f(108, 298);
    glVertex2f(312, 298);
    col(1, 0.85f, 0.5f, 0.0f);
    glVertex2f(520, 40);
    glVertex2f(330, 20);
    glEnd();
    drawClock(600, 480, 32, 15.65f);
    drawDoor();
    col(0.95f, 0.95f, 0.9f);
    rect(380, 400, 70, 90);
    col(0.8f, 0.2f, 0.2f);
    rect(380, 460, 70, 30);
    col(0.2f, 0.2f, 0.2f);
    text(392, 468, "NOV", GLUT_BITMAP_HELVETICA_12);
    for (int i = 0; i < 5; i++) for (int j = 0; j < 4; j++) rect(386 + i * 12.0f, 410 + j * 12.0f, 8, 8);                           // wall calendar
    col(0.25f, 0.2f, 0.15f);
    rect(700, 330, 90, 66);
    col(0.9f, 0.85f, 0.7f);
    rect(705, 335, 80, 56);
    col(0.3f, 0.55f, 0.35f);
    tri(705, 335, 745, 335, 725, 372);   // framed picture
    col(0.5f, 0.32f, 0.2f);
    rrect(880, 96, 30, 40, 4);
    col(0.2f, 0.6f, 0.25f);
    circle(895, 150, 20);
    circle(880, 142, 14);
    circle(910, 142, 14);                  // pot plant
    // dining table + chair
    shadow(765, 92, 190, 10, 0.35f);
    shadow(552, 96, 40, 6, 0.3f);
    col(0.45f, 0.3f, 0.18f);
    rect(600, 190, 330, 12);
    rect(620, 95, 12, 95);
    rect(900, 95, 12, 95);
    col(0.7f, 0.5f, 0.3f);
    rect(528, 148, 56, 8);
    rect(528, 100, 8, 48);
    rect(578, 100, 8, 48);
    rect(520, 156, 8, 80);                    // chair
    float bites = lin(gT, 4.6f, 10.2f);
    col(1, 1, 1);
    ellipse(680, 205, 52, 9);
    col(0.97f, 0.97f, 0.9f);
    ellipse(675, 210, 36, 6);
    if (bites < 1) for (int i = 0; i < (int)(14 * (1 - bites)); i++) circle(655 + (i % 7) * 7.0f, 211 + (i / 7) * 4.0f + ((i % 3) == 0 ? 3 : 0), 3.2f, 8);   // rice mound shrinks
    col(0.85f, 0.45f, 0.1f);
    ellipse(790, 207, 34, 8);
    col(0.95f, 0.6f, 0.15f);
    ellipse(790, 210, 28, 5);
    col(0.9f, 0.9f, 0.9f);
    rect(769, 200, 42, 2);                  // curry bowl
    glEnable(GL_BLEND);
    for (int i = 0; i < 6; i++)
    {
        float u = fmodf(gClock * 0.7f + i / 6.0f, 1.0f);    // curry steam
        col(1, 1, 1, 0.35f * (1 - u));
        circle(790 + 6 * sinf(gClock * 3 + i), 214 + u * 42, 4 + u * 5);
    }
    col(0.7f, 0.85f, 1, 0.8f);
    if (gT < 10.4f || gT > 11.8f)
    {
        rrect(860, 202, 18, 34, 3);    // water glass
        col(0.4f, 0.65f, 1, 0.9f);
        rect(862, 204, 14, 20);
    }
    float walk = prog(gT, 0.3f, 2.2f), setBag = sinf(prog(gT, 2.2f, 3.4f) * PI);
    Pose p = newPose();
    p.sandalOn[0] = p.sandalOn[1] = true;
    float x = lerpf(60, 300, walk), y = FY;
    p.pack = (gT < 2.7f);
    bool seated = gT >= 3.8f;
    if (gT < 2.2f) p = walkPose(x * 0.07f, 0.9f), p.pack = true;
    else if (gT < 3.6f)
    {
        x = 300;
        p.pack = (gT < 2.8f);
        p.lean = 30 * setBag;
        p.armR = p.armL = 20 * setBag;
        p.sandalOn[0] = p.sandalOn[1] = true;
    }
    else if (!seated)
    {
        x = lerpf(300, 548, prog(gT, 3.6f, 4.4f));
        p = walkPose(x * 0.07f, 0.8f);
    }
    if (gT > 2.7f)
    {
        col(0.42f, 0.4f, 0.43f);    // bag put down
        rrect(250, FY - 5, 44, 60, 8);
    }
    if (seated)
    {
        p = seatedPose();
        p.sandalOn[0] = p.sandalOn[1] = true;
        x = 548;
        p.thighL = p.thighR = 90;
        p.mouth = 0;
        if (gT >= 4.6f && gT < 10.2f)
        {
            float c = fmodf(gT - 4.6f, 1.6f) / 1.6f;
            float m = prog(c, 0.45f, 0.75f) - prog(c, 0.8f, 1.0f) * 0;   // 0 = at plate, 1 = at mouth
            float s = (c < 0.45f) ? prog(c, 0, 0.45f) : 1.0f;
            (void)s;
            float toMouth = (c < 0.4f) ? 0 : ((c < 0.7f) ? prog(c, 0.4f, 0.7f) : 1 - prog(c, 0.7f, 1.0f));
            p.armR = lerpf(80, 50, toMouth);
            p.foreR = lerpf(10, 135, toMouth);
            p.propR = 3;
            p.mouth = (c > 0.7f) ? 1 : 3;
            p.lean = 6 - 4 * toMouth;
            (void)m;
            p.armL = 40;
            p.foreL = 60;
        }
        else if (gT >= 10.2f && gT < 11.8f)
        {
            float c = prog(gT, 10.2f, 10.8f) * (1 - prog(gT, 11.2f, 11.8f));
            p.propR = 4;
            p.armR = lerpf(80, 55, c);
            p.foreR = lerpf(10, 130, c);
            p.headTilt = -12 * c;
        }
        else if (gT >= 11.8f)
        {
            p.mouth = 0;
            p.armL = 30;
        }
        y = FY + ((gT < 4.4f) ? 0 : 0);
    }
    drawPerson(x, y, PS, 1, p, L);
    if (seated)
    {
        col(0.45f, 0.3f, 0.18f);
        rect(600, 190, 330, 12);
    }
    if (gT > 12.0f)
    {
        col(0.1f, 0.4f, 0.1f);
        text(470, 300, "Ahh... delicious!", GLUT_BITMAP_HELVETICA_12);
    }
    col(0, 0, 0, 0.5f);
    rrect(445, 515, 120, 28, 8);
    col(1, 0.95f, 0.6f);
    textC(505, 523, "Lunch time", GLUT_BITMAP_HELVETICA_18);
    timeBadge(15.6f);
    overlay(1, 0.7f, 0.3f, 0.08f);
}

// ============================================================
//  desk.h - "student at the laptop" close-up (composition from reference 2):
//  wall clock + speech bubble, chair, chin-on-hand pose, blue laptop, mug, pencil cup, plants, phone, paper, books
// ============================================================
inline void deskPlant(float x, float y, float s, bool bluePot, int kind)
{
    glPushMatrix();
    glTranslatef(x, y, 0);
    glScalef(s, s, 1);
    col(0.55f, 0.62f, 0.45f);
    if (kind == 0)
    {
        for (int i = 0; i < 3; i++)
        {
            glPushMatrix();
            glTranslatef(0, 34, 0);
            glRotatef(-30 + i * 30.0f, 0, 0, 1);
            ellipse(0, 20, 9, 22, 14);
            glPopMatrix();
        }
        col(0.45f, 0.38f, 0.28f);
        line(0, 34, 0, 56, 2);
    }
    else
    {
        for (int i = 0; i < 5; i++)
        {
            glPushMatrix();
            glTranslatef(0, 28, 0);
            glRotatef(-48 + i * 24.0f, 0, 0, 1);
            tri(-5, 0, 5, 0, 0, 36);
            glPopMatrix();
        }
    }
    if (bluePot)
    {
        col(0.25f, 0.4f, 0.62f);
        quad(-24, 0, 24, 0, 28, 30, -28, 30);
        col(0.18f, 0.3f, 0.5f);
        rect(-28, 26, 56, 5);
    }
    else
    {
        col(0.88f, 0.88f, 0.86f);
        quad(-26, 0, 26, 0, 30, 36, -30, 36);
        col(0.7f, 0.7f, 0.68f);
        quad(-26, 0, -4, 0, 4, 36, -30, 36);
        col(0.25f, 0.2f, 0.15f);
        ellipse(0, 36, 30, 4);
    }
    glPopMatrix();
}
// mode: 0 typing | 1 chin on hand (thinking) | 2 hand on head (stressed)   t = scene time   stress 0..1
inline void drawDeskCloseup(float t, int mode, float stress, float hrs, bool codeBubble)
{
    Look L = mainLook();
    float bt = sinf(gClock * 1.7f);
    // ---- wall (evening room) ----
    rectGrad(0, 0, W, H, 0.2f - 0.08f * stress, 0.24f - 0.09f * stress, 0.34f - 0.08f * stress, 0.12f, 0.15f, 0.24f);
    col(1, 1, 1, 0.05f);
    glEnable(GL_BLEND);
    for (int i = 0; i < 9; i++) rect(i * 125.0f + 20, 200, 60, 400);
    drawClock(170, 440, 62, hrs);                                              // round wall clock (left)
    // chair back (blue, behind him)
    col(0.2f, 0.36f, 0.52f);
    rrect(40, 120, 190, 270, 26);
    col(0.14f, 0.26f, 0.4f);
    rrect(70, 140, 130, 220, 16);
    // ---- body: beige hoodie + head ----
    float hx = 450 + (mode == 1 ? 18 : 0), hy = 440 + 3 * bt - (mode == 2 ? 8 : 0);
    shadow(hx, 220, 190, 16, 0.25f);
    Pose p = newPose();
    p.front = true;
    p.eyes = (mode == 2) ? 0.5f : 0.9f;
    p.brow = (mode == 1) ? -0.6f : -stress;
    p.mouth = (mode == 2) ? 2 : (mode == 1 ? 0 : 3);
    p.headTilt = (mode == 1) ? -9.0f : ((mode == 2) ? 5 * sinf(gClock * 6) : 3.0f);
    drawBigHead(hx, hy, 3.4f, p, L);
    // ---- desk ----
    rectGrad(0, 40, W, 175, 0.74f, 0.52f, 0.36f, 0.66f, 0.43f, 0.28f);
    col(0.5f, 0.32f, 0.2f, 0.45f);
    glEnable(GL_BLEND);
    for (int i = 0; i < 7; i++) line(0, 62 + i * 22.0f, W, 62 + i * 22.0f + 6, 1.4f);
    rectGrad(0, 0, W, 40, 0.5f, 0.3f, 0.18f, 0.42f, 0.25f, 0.15f);
    col(0.85f, 0.65f, 0.45f, 0.5f);
    rect(0, 38, W, 3);
    // items behind the laptop
    deskPlant(86, 168, 1.35f, false, 0);
    col(0.28f, 0.45f, 0.65f);
    rrect(165, 160, 52, 58, 5);
    col(0.2f, 0.34f, 0.52f);
    rect(165, 160, 52, 6);         // pencil cup
    static const float pc[4][3] = {{0.82f,0.55f,0.35f},{0.2f,0.2f,0.22f},{0.85f,0.62f,0.4f},{0.5f,0.35f,0.28f}};
    for (int i = 0; i < 4; i++)
    {
        col(pc[i][0], pc[i][1], pc[i][2]);
        line(176 + i * 10.0f, 214, 166 + i * 14.0f, 258 + (i % 2) * 8, 4);
        col(0.15f, 0.15f, 0.15f);
        tri(163 + i * 14.0f, 255 + (i % 2) * 8, 169 + i * 14.0f, 255 + (i % 2) * 8, 166 + i * 14.0f, 266 + (i % 2) * 8);
    }
    col(0.62f, 0.78f, 0.9f);
    rrect(250, 162, 62, 56, 9);
    col(0.5f, 0.66f, 0.8f);
    rect(250, 162, 62, 6);
    ring(313, 190, 14, 16);     // mug
    col(0.2f, 0.12f, 0.07f);
    ellipse(281, 215, 27, 4);
    // ---- arms first (they go behind the lid, so the laptop reads as being in front of him) ----
    float tw = sinf(gClock * 22), tw2 = sinf(gClock * 19 + 1), tp = (mode == 0) ? 1.0f : 0.0f;
    float lx = hx - 105, rx = hx + 105;
    if (mode != 2)
    {
        drawArmIK(hx + 170, hy - 170, rx + 6 * tw2 * tp, 218 + 5 * tw * tp, 125, 130, 1, 2.4f, L, 200);
        if (mode == 0) drawArmIK(hx - 170, hy - 170, lx + 6 * tw * tp, 218 + 5 * tw2 * tp, 125, 130, -1, 2.4f, L, 200);
    }
    // ---- laptop in front of him: silver lid back with logo, hinge, keyboard deck below ----
    {
        float cx = hx, lw = 165, ltop = 312, lbot = 196;
        col(0.1f, 0.12f, 0.16f);
        quad(cx - lw - 40, 178, cx + lw + 40, 178, cx + lw + 24, 200, cx - lw - 24, 200);                 // base seen edge-on
        col(0.62f, 0.66f, 0.72f);
        quad(cx - lw - 40, 170, cx + lw + 40, 170, cx + lw + 40, 182, cx - lw - 40, 182);
        glBegin(GL_POLYGON);
        col(0.66f, 0.7f, 0.77f);
        glVertex2f(cx - lw, lbot);
        glVertex2f(cx + lw, lbot);
        col(0.82f, 0.85f, 0.9f);
        glVertex2f(cx + lw, ltop);
        glVertex2f(cx - lw, ltop);
        glEnd();
        col(0.4f, 0.44f, 0.5f);
        line(cx - lw, lbot, cx - lw, ltop, 4);
        line(cx + lw, lbot, cx + lw, ltop, 4);
        line(cx - lw, ltop, cx + lw, ltop, 4);
        line(cx - lw, lbot, cx + lw, lbot, 4);
        col(0.45f, 0.49f, 0.55f);
        rect(cx - lw + 6, lbot, 2 * lw - 12, 10);                                                          // hinge
        col(0.92f, 0.94f, 0.97f);
        circle(cx, (lbot + ltop) / 2 + 8, 16, 20);
        col(0.5f, 0.56f, 0.64f);
        circle(cx, (lbot + ltop) / 2 + 8, 11, 20);   // logo
        glEnable(GL_BLEND);
        col(1, 1, 1, 0.16f);
        quad(cx - lw + 12, lbot + 14, cx - lw + 70, lbot + 14, cx - lw + 118, ltop - 8, cx - lw + 12, ltop - 8);
        col(0.5f, 0.7f, 1, 0.5f);
        rect(cx - lw, ltop - 2, 2 * lw, 3);   // reflection + screen light on the rim
    }
    if (mode == 2)
    {
        drawArmIK(hx - 170, hy - 170, hx - 62, hy + 20, 125, 130, 1, 2.4f, L, 180);
        drawArmIK(hx + 170, hy - 170, hx + 62, hy + 20, 125, 130, -1, 2.4f, L, 180);
    }
    if (mode == 1) drawArmIK(hx - 170, hy - 170, hx - 8, hy - 72, 125, 130, -1, 2.4f, L, 170);                                       // elbow on the desk, hand under the chin
    // ---- foreground items ----
    col(0.98f, 0.98f, 0.97f);
    quad(215, 52, 480, 62, 510, 122, 255, 112);
    col(0.78f, 0.8f, 0.84f);
    for (int i = 0; i < 4; i++) line(262 + i * 8.0f, 106 - i * 17.0f, 440 + i * 8.0f, 114 - i * 17.0f, 1.6f);   // paper
    col(0.18f, 0.3f, 0.5f);
    line(352, 84, 408, 100, 3);
    col(0.12f, 0.12f, 0.14f);
    rrect(255, 54, 82, 38, 5);                                       // pen + smartphone
    col(0.55f, 0.58f, 0.62f);
    rect(261, 60, 70, 26);
    col(0.15f, 0.25f, 0.4f);
    quad(620, 56, 880, 70, 905, 118, 640, 100);
    col(0.95f, 0.95f, 0.95f);
    quad(634, 96, 872, 112, 888, 124, 646, 106);
    col(0.65f, 0.75f, 0.88f);
    line(668, 104, 840, 116, 5);   // notebook
    col(0.52f, 0.27f, 0.2f);
    quad(850, 130, 990, 142, 990, 176, 860, 170);
    col(0.9f, 0.9f, 0.88f);
    rect(868, 130, 118, 5);                           // brown book
    deskPlant(940, 168, 1.0f, true, 1);
    // ---- speech bubble with "code"/"text" lines (like the reference) ----
    glEnable(GL_BLEND);
    float bx = 760, by = 470;
    col(0.45f, 0.62f, 0.78f, 0.95f);
    rrect(bx - 120, by - 20, 240, 125, 14);
    tri(bx - 100, by - 20, bx - 60, by - 20, bx - 118, by - 54);
    for (int i = 0; i < 4; i++)
    {
        float fill = codeBubble ? clampf(((t * 1.6f + 3.0f) - i * 1.6f) / 1.6f, 0, 1) : 1.0f;
        col(0.95f, 0.97f, 1, 0.9f);
        rect(bx - 92, by + 72 - i * 22.0f, (i == 3 ? 100.0f : 184.0f) * fill, 4);
    }
    // monitor glow on his face
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBegin(GL_TRIANGLE_FAN);
    col(0.5f, 0.7f, 1, 0.16f + 0.03f * sinf(gClock * 11));
    glVertex2f(hx + 70, hy - 20);
    col(0.4f, 0.6f, 1, 0);
    for (int i = 0; i <= 24; i++)
    {
        float a = 2 * PI * i / 24;
        glVertex2f(hx + 70 + 240 * cosf(a), hy - 20 + 200 * sinf(a));
    }
    glEnd();
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}


// ============================================================
//  scenes_h.h - Scene 15 afternoon rest (time-lapse), Scene 16 study, Scene 17 finale
// ============================================================
inline void hmStr(char* o, float hrs)
{
    int hh = (int)hrs % 12;
    if (hh == 0) hh = 12;
    sprintf(o, "%d:%02d", hh, (int)((hrs - floorf(hrs)) * 60));
}
inline void drawSleeper(const Look& L, float eyes, float pull, float breath)
{
    Pose p = newPose();
    p.front = true;
    p.eyes = eyes;
    p.mouth = 0;
    glPushMatrix();
    glTranslatef(108, 236, 0);
    drawHead(L, p, true);
    glPopMatrix();
    drawBlanket(86, lerpf(130, 350, pull), 4 + breath);
}
// ---------------- SCENE 15 : afternoon rest, time-lapse 4 PM -> 6 PM ----------------
inline void sceneRest()
{
    float hrs = (gT < 8.5f) ? lerpf(15.6f, 16.0f, gT / 8.5f) : lerpf(16.0f, 18.0f, prog(gT, 8.5f, 13.5f));
    float sunAmt = clampf(1.0f - (hrs - 15.6f) / 2.2f, 0, 1);
    drawBedroomWall(hrs, sunAmt);
    drawBed(1);
    drawBedsideTable();
    drawWardrobe();
    drawDoor();
    drawStudyTable(false, 0);
    drawClock(500, 480, 34, hrs);
    char tb[16];
    hmStr(tb, hrs);
    drawDigitalClock(428, 236, tb, true);
    Look L = mainLook();
    bool phoneOn = gT > 4.0f;
    bool ring = gT > 13.6f;
    if (phoneOn) drawPhone(402, 236, 0.85f, ring ? 1 : 0, "6:00 PM", "Study time!");
    if (ring) ringWaves(402, 270, gT);
    if (gT < 7.0f)
    {
        drawBlanket(86, 290, 8);
        Pose p = newPose();
        p.sandalOn[0] = p.sandalOn[1] = true;
        float x;
        int face = -1;
        if (gT < 3.2f)
        {
            x = lerpf(940, 520, prog(gT, 0, 3.2f));
            p = walkPose(x * 0.07f, 0.9f);
        }
        else if (gT < 4.2f)
        {
            x = 520;
            p.armR = 75;
            p.foreR = 15;
            p.propR = (gT < 4.0f) ? 5 : 0;
            p.lean = 5;
        }
        else if (gT < 5.5f)
        {
            x = lerpf(520, 330, prog(gT, 4.2f, 5.5f));
            p = walkPose(x * 0.07f, 0.9f);
        }
        else
        {
            x = 330;
            p.thighL = p.thighR = 40;
            p.kneeL = p.kneeR = 8;
            p.lean = 6;
            p.eyes = 0.6f;
            p.armL = p.armR = 10;
        }
        p.sandalOn[0] = p.sandalOn[1] = true;
        drawPerson(x, FY, PS, face, p, L);
    }
    else drawSleeper(L, 1 - prog(gT, 7.2f, 9.0f), prog(gT, 7.0f, 8.4f), sinf(gClock * 1.5f) * 2);
    if (gT > 8.0f && gT < 13.6f)
    {
        col(0.2f, 0.2f, 0.6f);
        float zz = fmodf(gClock, 2) / 2;
        text(160 + 30 * zz, 280 + 50 * zz, "Z", GLUT_BITMAP_TIMES_ROMAN_24);
    }
    // lighting: afternoon -> evening
    overlay(1, 0.5f, 0.15f, 0.16f * prog(hrs, 15.8f, 17.2f));
    overlay(0.05f, 0.05f, 0.28f, 0.55f * prog(hrs, 17.2f, 18.0f));
    if (gT > 8.5f && gT < 13.6f)
    {
        col(0, 0, 0, 0.55f);
        rrect(320, 520, 360, 38, 10);
        col(1, 1, 1, 0.8f + 0.4f * sinf(gClock * 6));
        textC(500, 530, "TIME-LAPSE  >>  4 PM - 6 PM", GLUT_BITMAP_HELVETICA_18);
    }
    timeBadge(hrs);
}

// ---------------- SCENE 16 : evening study session ----------------
inline void drawStudyDesk(bool monOn, float t)
{
    col(0.4f, 0.26f, 0.14f);
    rect(540, 232, 360, 12);
    rect(548, 140, 12, 92);
    rect(880, 140, 12, 92);
    col(0.1f, 0.1f, 0.12f);
    rect(790, 244, 14, 22);
    rect(770, 244, 54, 5);
    col(0.08f, 0.08f, 0.1f);
    rrect(718, 262, 158, 100, 4);
    if (monOn)
    {
        col(0.08f, 0.12f, 0.25f);
        rect(724, 268, 146, 88);
        col(0.2f, 0.25f, 0.4f);
        rect(724, 342, 146, 14);
        col(1, 1, 1);
        text(728, 345, "assignment.pdf   main.cpp", GLUT_BITMAP_HELVETICA_10);
        static const char* code[7] = {"#include <GL/glut.h>", "void display() {", "  glPushMatrix();", "  glRotatef(a,0,0,1);", "  drawStudent();", "  glPopMatrix();", "}"};
        float n = (t - 7.0f) * 14;
        for (int i = 0; i < 7; i++)
        {
            float k = clampf(n - i * 22.0f, 0, 22);
            if (k <= 0) continue;
            col(i % 2 ? 0.6f : 0.5f, i % 3 ? 0.9f : 0.8f, i % 2 ? 0.7f : 1);
            textType(728, 330 - i * 12.0f, code[i], k, GLUT_BITMAP_HELVETICA_10);
        }
        glPushMatrix();
        glTranslatef(842, 300, 0);
        glRotatef(gClock * 60, 0, 0, 1);
        col(1, 0.4f, 0.3f);
        tri(-12, -10, 12, -10, 0, 14);
        glPopMatrix();   // OpenGL triangle
        col(0.5f, 0.8f, 1);
        text(800, 275, "gluOrtho2D", GLUT_BITMAP_HELVETICA_10);
    }
    else
    {
        col(0.03f, 0.03f, 0.05f);
        rect(724, 268, 146, 88);
    }
    col(0.25f, 0.25f, 0.3f);
    rrect(636, 244, 76, 9, 3);
    col(0.5f, 0.5f, 0.55f);
    rrect(722 + 2 * sinf(gClock * 1.3f) * 0, 244, 14, 9, 4);
    col(0.9f, 0.87f, 0.75f);
    rect(568, 244, 60, 6);
    col(0.3f, 0.3f, 0.3f);
    for (int i = 0; i < 3; i++) line(572, 246 + i * 1.5f, 618, 246 + i * 1.5f, 1);                   // notebook
    col(0.2f, 0.5f, 0.8f);
    rrect(910 - 30, 244, 18, 30, 3);                                                                                                   // water bottle
    col(0.15f, 0.15f, 0.18f);
    rrect(850, 244, 18, 10, 2);                                                                                                       // smartphone
    col(0.3f, 0.3f, 0.3f);
    rect(552, 244, 22, 4);
    line(562, 248, 558, 300, 3);
    line(558, 300, 590, 318, 3);
    col(0.95f, 0.6f, 0.2f);
    tri(580, 320, 612, 312, 596, 296);   // lamp
}
inline void sceneStudy()
{
    Look L = mainLook();
    float hrs = 18.7f;
    drawBedroomWall(hrs, 0);
    drawBed(1);
    drawBlanket(86, 290, 8);
    drawBedsideTable();
    drawWardrobe();
    drawDoor();
    bool mon = gT > 5.8f;
    drawStudyDesk(mon, gT);
    drawClock(500, 480, 34, hrs);
    drawDigitalClock(428, 236, "6:42", true);
    drawPhone(402, 236, 0.85f, gT < 2.0f ? 1.0f : 0, "6:00 PM", "Study time!");
    col(0.42f, 0.4f, 0.43f);
    rrect(470, FY - 5, 44, 60, 8);                                                         // university bag
    col(0.45f, 0.3f, 0.18f);
    rect(560, 168, 60, 8);
    rect(566, 100, 7, 68);
    rect(612, 100, 7, 68);
    rect(550, 176, 8, 84);  // chair (behind him)
    float lift = 22, x;
    int face = 1;
    Pose p = newPose();
    p.sandalOn[0] = p.sandalOn[1] = true;
    p.eyes = 0.7f;
    if (gT < 1.5f)
    {
        drawBlanket(86, 350, 6);
        Pose q = newPose();
        q.front = true;
        q.eyes = 0.8f * prog(gT, 0.2f, 1.2f);
        glPushMatrix();
        glTranslatef(108, 236, 0);
        drawHead(L, q, true);
        glPopMatrix();
        drawBlanket(86, 350, 6);
    }
    else
    {
        float sit1 = prog(gT, 1.5f, 2.5f), stand = prog(gT, 2.5f, 3.2f), walk = prog(gT, 3.2f, 5.0f), seat = prog(gT, 6.0f, 6.8f);
        x = lerpf(290, 650, walk);
        float y = FY;
        bool seated = gT >= 6.6f;
        if (gT < 2.5f)
        {
            x = 290;
            p.thighL = p.thighR = 45;
            p.kneeL = p.kneeR = 8;
            p.lean = lerpf(40, 8, sit1);
            p.eyes = 0.4f;
            p.armL = p.armR = 10;
        }
        else if (gT < 3.2f)
        {
            p.lean = 6 * (1 - stand);
            p.eyes = 0.6f;
        }
        else if (gT < 5.0f)
        {
            p = walkPose(x * 0.07f, 0.9f);
            p.sandalOn[0] = p.sandalOn[1] = true;
            p.eyes = 0.8f;
        }
        else if (gT < 6.0f)
        {
            x = 650;    // presses power button
            p.lean = 20;
            p.armR = 105;
            p.foreR = 15;
            p.eyes = 1;
        }
        else if (!seated)
        {
            x = lerpf(650, 590, seat);
            p = walkPose(x * 0.07f, 0.5f);
            p.eyes = 1;
        }
        else
        {
            x = 590;
            y = FY + lift;
            p = seatedPose();
            p.eyes = 1;
            p.mouth = 3;
            p.sandalOn[0] = p.sandalOn[1] = true;
            float w = sinf(gClock * 22), w2 = sinf(gClock * 19 + 1);
            if (gT < 10.0f || (gT >= 11.8f && gT < 13.0f) || gT >= 14.0f)
            {
                p.armR = 108 + 5 * w;
                p.foreR = 12 + 6 * w2;
                p.armL = 105 - 5 * w2;
                p.foreL = 14 + 6 * w;
                p.lean = 4;
            }
            else if (gT < 11.8f)
            {
                p.armR = 60 + 6 * sinf(gClock * 12);    // writes notes
                p.foreR = 50 + 10 * sinf(gClock * 12);
                p.propR = 2;
                p.lean = 14;
                p.headTilt = 8;
                p.armL = 100;
                p.foreL = 12;
            }
            else
            {
                p.armR = 112 + 10 * sinf(gClock * 4);    // moves the mouse
                p.foreR = 10;
                p.lean = 12;
                p.armL = 100;
                p.foreL = 12;
            }
        }
        if (gT >= 6.6f)
        {
            drawPerson(x, y, PS, face, p, L);
            col(0.4f, 0.26f, 0.14f);
            rect(540, 232, 6, 12);
        }
        else drawPerson(x, y, PS, face, p, L);
    }
    if (gT >= 6.9f)                                                         // cut to the laptop close-up (reference-2 style)
    {
        int mode = (gT < 10.0f || (gT >= 11.8f && gT < 14.0f)) ? 0 : 1;
        drawDeskCloseup(gT - 6.9f, mode, 0, hrs, true);
        vignette(0.4f);
        overlay(0, 0, 0, 1 - prog(gT, 6.9f, 7.6f));
        timeBadge(hrs);
        return;
    }
    overlay(0, 0, 0, prog(gT, 6.4f, 6.9f));
    // ---- lighting: dark blue evening, warm lamp, monitor glow ----
    overlay(0.03f, 0.05f, 0.22f, 0.5f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBegin(GL_TRIANGLE_FAN);
    col(1, 0.75f, 0.35f, 0.45f);
    glVertex2f(596, 300);
    col(1, 0.6f, 0.2f, 0.0f);
    for (int i = 0; i <= 20; i++)
    {
        float a = PI + PI * i / 20.0f;
        glVertex2f(596 + 190 * cosf(a), 300 + 190 * sinf(a) * 0.9f);
    }
    glEnd();           // lamp glow
    if (mon)
    {
        float fl = 0.3f + 0.04f * sinf(gClock * 11);
        glBegin(GL_TRIANGLE_FAN);
        col(0.4f, 0.65f, 1, fl);
        glVertex2f(790, 310);
        col(0.3f, 0.5f, 1, 0);
        for (int i = 0; i <= 24; i++)
        {
            float a = 2 * PI * i / 24;    // monitor glow
            glVertex2f(790 + 230 * cosf(a), 310 + 160 * sinf(a));
        }
        glEnd();
    }
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (gT < 2.0f) ringWaves(402, 270, gT);
    timeBadge(hrs);
}

// ---------------- SCENE 17 : final stress + title ----------------
inline void sceneFinale()
{
    gAltNames = true;
    float dark = prog(gT, 10.0f, 15.0f), stressed = prog(gT, 12.5f, 14.0f), typing = (gT < 13.0f) ? 1.0f : 0.0f;
    drawDeskCloseup(gT, stressed > 0.2f ? 2 : 0, stressed, 18.7f + gT * 0.12f, typing > 0.5f);
    if (stressed > 0.2f) stressLines(450, 440, 190, stressed);
    overlay(0, 0, 0, 0.55f * dark);
    // floating notifications / orbiting thoughts
    static const int cid[4] = {0, 2, 3, 5};
    static const float bx[4] = {800, 800, 800, 800}, by[4] = {500, 410, 320, 230};
    float orb = prog(gT, 10.0f, 11.5f), spd = lerpf(0.6f, 2.8f, prog(gT, 10.0f, 17.0f));
    static float ang = 0;
    ang = gClock * spd;
    for (int i = 0; i < 7; i++)
    {
        float base[4];
        bool hasBase = false;
        float px = 0, py = 0, sc = 0.7f, al = 1;
        int id = i;
        int bi = -1;
        for (int b = 0; b < 4; b++) if (cid[b] == i) bi = b;
        float oa = ang + i * 2 * PI / 7;
        float ox = 400 + 330 * cosf(oa), oy = 300 + 190 * sinf(oa), os = 0.55f + 0.25f * sinf(oa + 1.0f);
        if (bi >= 0)
        {
            float t0 = 2.0f + bi * 2.0f;
            float k = prog(gT, t0, t0 + 0.7f);
            if (gT < t0) continue;
            px = lerpf(1150, bx[bi], k);
            py = by[bi];
            hasBase = true;
            al = 1;
            px = lerpf(px, ox, orb);
            py = lerpf(py, oy, orb);
            sc = lerpf(0.85f, os, orb);
        }
        else
        {
            if (gT < 10.0f) continue;
            al = orb;
            px = ox;
            py = oy;
            sc = os;
        }
        (void)base;
        (void)hasBase;
        drawIconCard(id, px, py, sc, 1.0f + 3 * dark, al);
    }
    if (gT > 2.0f && gT < 10.0f)
    {
        col(1, 0.4f, 0.3f);
        text(760, 560, "New notifications!", GLUT_BITMAP_HELVETICA_12);
    }
    float tb = prog(gT, 14.0f, 15.0f) * (1 - prog(gT, 18.4f, 19.0f));
    if (tb > 0)
    {
        drawThoughtBubble(640, 450, 330, 105, 470, 360, tb);
        col(0.1f, 0.1f, 0.2f, tb);
        textC(640, 462, "Assignments, Projects, Lab Reports, Quizzes, Exams...", GLUT_BITMAP_HELVETICA_18);
        col(0.7f, 0.1f, 0.1f, tb);
        textC(640, 432, "How will I finish everything?", GLUT_BITMAP_TIMES_ROMAN_24);
    }
    vignette(0.6f);
    overlay(0, 0, 0, prog(gT, 18.0f, 19.5f));                          // fade scene out
    float ta = prog(gT, 20.0f, 21.5f), sa = prog(gT, 22.0f, 23.5f);
    if (ta > 0)
    {
        glEnable(GL_BLEND);
        glPushMatrix();
        glTranslatef(500, 400, 0);
        glRotatef(-gClock * 90, 0, 0, 1);
        col(1, 0.8f, 0.3f, ta * 0.8f);
        glBegin(GL_LINE_STRIP);
        for (int i = 0; i <= 28; i++)
        {
            float a = rad(i * 11.0f);
            glVertex2f(26 * cosf(a), 26 * sinf(a));
        }
        glEnd();
        tri(26, 8, 34, -4, 18, -4);
        glPopMatrix();      // looping "cycle" arrow
        col(1, 1, 1, ta);
        textC(500, 320, "Student Life: A Never-Ending Cycle", GLUT_BITMAP_TIMES_ROMAN_24);
        col(1, 0.8f, 0.4f, sa);
        textC(500, 280, "Dreams, Deadlines, and Determination.", GLUT_BITMAP_HELVETICA_18);
    }
    gAltNames = false;
}


// ============================================================
//  GLOBAL SCENE MANAGER  (Remotion-style Series + TransitionSeries)
// ============================================================
typedef void (*SceneFn)();
struct SceneInfo
{
    SceneFn draw;
    float duration;
    const char* name;
};
const SceneInfo SCENES[] =
{
    { sceneMorning,   13.0f, "Rajshahi, Bangladesh  -  Sunrise"          },   //  1
    { sceneBedroom,   20.0f, "7:00 AM  -  The alarm rings"               },   //  2
    { sceneSandals,   10.5f, "7:15 AM  -  Getting ready"                 },   //  3
    { sceneWashroom,  14.5f, "7:25 AM  -  Fresh start"                   },   //  4
    { scenePacking,   12.5f, "8:00 AM  -  Packing the bag"               },   //  5
    { sceneRickshaw,  18.0f, "8:30 AM  -  Rickshaw to campus"            },   //  6
    { sceneCampus,    12.5f, "Varendra University"                       },   //  7
    { sceneBuilding,  19.0f, "Fifth floor of the ten-floor building"     },   //  8
    { sceneClassEnter,14.0f, "9:00 AM  -  Room 503"                      },   //  9
    { sceneTeacher,   12.0f, "9:05 AM  -  Active Computer Graphics"      },   // 10
    { sceneAnnounce,  16.0f, "The semester ahead..."                     },   // 11
    { sceneStress,    14.0f, "Everything at once"                        },   // 12
    { sceneReturn,    19.0f, "3:30 PM  -  Heading home"                  },   // 13
    { sceneLunch,     13.5f, "Lunch time"                                },   // 14
    { sceneRest,      15.5f, "4:00 PM - 6:00 PM  -  Rest"                },   // 15
    { sceneStudy,     17.0f, "Evening  -  Study session"                 },   // 16
    { sceneFinale,    26.0f, "Night  -  The never-ending cycle"          }    // 17
};
const int SCENE_COUNT = sizeof(SCENES) / sizeof(SCENES[0]);

enum Trans { T_FADE, T_SLIDE, T_WIPE, T_ZOOM };
// transition INTO scene i+1 (index i). Pick whatever suits the story.
const Trans TRANS[SCENE_COUNT - 1] =
{
    T_ZOOM,  T_FADE, T_SLIDE, T_FADE,  T_SLIDE, T_FADE, T_WIPE, T_WIPE,
    T_FADE,  T_FADE, T_FADE,  T_FADE,  T_SLIDE, T_FADE, T_FADE, T_FADE
};
const float TR = 0.9f;                      // overlap length in seconds, like a <TransitionSeries.Transition>

float gStart[SCENE_COUNT];                  // start time of every scene (like <Series> offsets)
float gTotal = 0;                           // film length
float gTimeline = 0;                        // the ONE source of time (seconds)
long  gFrame = 0;                           // frame counter (render mode)
int   startMs = 0;
int   winW = 1000, winH = 600;
GLuint gTex = 0;                            // snapshot of the outgoing scene

void buildTimeline()
{
    float t = 0;
    for (int i = 0; i < SCENE_COUNT; i++)
    {
        gStart[i] = t;
        t += SCENES[i].duration - (i < SCENE_COUNT - 1 ? TR : 0);
    }
    gTotal = gStart[SCENE_COUNT - 1] + SCENES[SCENE_COUNT - 1].duration;
}

// draw one scene at local time lt, with a spring "settle" camera push-in plus a slow drift
void drawScene(int i, float lt)
{
    gT = lt;
    gDur = SCENES[i].duration;
    float push = 1.0f + 0.06f * (1 - spring(lt, 20, 80)) + 0.025f * lin(lt, 0, gDur);
    glPushMatrix();
    glTranslatef(W / 2, H / 2, 0);
    glScalef(push, push, 1);
    glTranslatef(-W / 2, -H / 2, 0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    SCENES[i].draw();
    glPopMatrix();
}
// textured quad of the outgoing frame
void texQuad(float x0, float x1, float u0, float u1, float alpha)
{
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, gTex);
    glColor4f(1, 1, 1, alpha);
    glBegin(GL_QUADS);
    glTexCoord2f(u0, 0);
    glVertex2f(x0, 0);
    glTexCoord2f(u1, 0);
    glVertex2f(x1, 0);
    glTexCoord2f(u1, 1);
    glVertex2f(x1, H);
    glTexCoord2f(u0, 1);
    glVertex2f(x0, H);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}
void drawTransition(Trans type, float p)              // p: 0 -> 1, outgoing scene lives in gTex
{
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    switch (type)
    {
    case T_FADE:
        texQuad(0, W, 0, 1, 1 - p);
        break;
    case T_SLIDE:
        texQuad(-W * p, W - W * p, 0, 1, 1);
        break;                    // old scene slides out to the left
    case T_WIPE:
        texQuad(W * p, W, p, 1, 1);
        break;                             // reveal from the left edge
    case T_ZOOM:
    {
        float s = 1 + 0.35f * p;
        glPushMatrix();
        glTranslatef(W / 2, H / 2, 0);
        glScalef(s, s, 1);
        glTranslatef(-W / 2, -H / 2, 0);
        texQuad(0, W, 0, 1, 1 - p);
        glPopMatrix();
        break;
    }
    }
}

void display()
{
    float t = gTimeline;
    int cur = 0;
    for (int i = 0; i < SCENE_COUNT; i++) if (gStart[i] <= t) cur = i;
    float lt = t - gStart[cur];
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    bool trans = cur > 0 && lt < TR;
    if (trans)                                                       // 1) render outgoing scene and snapshot it
    {
        int pv = cur - 1;
        drawScene(pv, t - gStart[pv]);
        glBindTexture(GL_TEXTURE_2D, gTex);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, gVX, gVY, gVW, gVH);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    drawScene(cur, lt);                                              // 2) render incoming scene
    if (trans) drawTransition(TRANS[cur - 1], easeInOutCubic(lt / TR));   // 3) blend the snapshot on top
    glLoadIdentity();

    // cinematic look
    vignette(0.32f);
    overlay(1.0f, 0.93f, 0.8f, 0.035f);
    grain(0.07f);
    overlay(0, 0, 0, fmaxf(1 - prog(t, 0, 0.8f), prog(t, gTotal - 0.8f, gTotal)));   // fade only at film start / loop point

    // letterbox + spring-animated caption
    glEnable(GL_BLEND);
    col(0, 0, 0);
    rect(0, 0, W, 30);
    rect(0, H - 30, W, 30);
    float ca = interpolate(lt, 0.9f, 1.4f, 0, 1) * (1 - interpolate(lt, 5.4f, 6.2f, 0, 1));
    float slide = (1 - spring(lt - 0.9f, 14, 120)) * 16.0f;
    char sb[32];
    snprintf(sb, sizeof sb, "%d / %d", cur + 1, SCENE_COUNT);
    col(1, 1, 1, ca);
    text(26, 9 - slide, SCENES[cur].name, GLUT_BITMAP_HELVETICA_18);
    col(1, 0.85f, 0.4f, ca);
    text(W - 90, 9, sb, GLUT_BITMAP_HELVETICA_12);

#ifdef RENDER                                                        // opt-in: dump raw RGB frames to stdout
    static std::vector<unsigned char> buf;
    buf.resize((size_t)gVW * gVH * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(gVX, gVY, gVW, gVH, GL_RGB, GL_UNSIGNED_BYTE, buf.data());
    fwrite(buf.data(), 1, buf.size(), stdout);
    gFrame++;
    gTimeline = gFrame / (float)FPS;
    gClock = gTimeline;
    if (gTimeline >= gTotal)
    {
        fflush(stdout);
        exit(0);
    }
#endif
    glutSwapBuffers();
}

void update(int)
{
#ifndef RENDER
    gTimeline = fmodf((glutGet(GLUT_ELAPSED_TIME) - startMs) / 1000.0f, gTotal);   // wall clock -> timeline, loops forever
    gClock = gTimeline;
#endif
    glutPostRedisplay();
    glutTimerFunc(8, update, 0);
}

// reshape(): keep the 1000x600 picture at the right aspect ratio (black bars if needed)
void reshape(int w, int h)
{
    winW = w;
    winH = h > 0 ? h : 1;
    float target = W / H, cur = (float)winW / winH;
    int vw = winW, vh = winH, vx = 0, vy = 0;
    if (cur > target)
    {
        vw = (int)(winH * target);
        vx = (winW - vw) / 2;
    }
    else
    {
        vh = (int)(winW / target);
        vy = (winH - vh) / 2;
    }
    glViewport(vx, vy, vw, vh);
    gVX = vx;
    gVY = vy;
    gVW = vw;
    gVH = vh;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluOrtho2D(0, W, 0, H);
    glMatrixMode(GL_MODELVIEW);
    glBindTexture(GL_TEXTURE_2D, gTex);                              // snapshot texture matches the viewport
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, vw, vh, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
}
void init()
{
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_LINE_SMOOTH);
    glHint(GL_LINE_SMOOTH_HINT, GL_NICEST);
    glEnable(GL_POINT_SMOOTH);
    glGenTextures(1, &gTex);
    glBindTexture(GL_TEXTURE_2D, gTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}
int main(int argc, char** argv)
{
    buildTimeline();
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGB);
#ifdef RENDER
    glutInitWindowSize(1000, 600);                                   // exact 1000x600 so the frame fills the viewport
#else
    glutInitWindowSize(1200, 720);
#endif
    glutInitWindowPosition(60, 40);
    glutCreateWindow("A Day in the Life of a CSE Student");
    init();
    glutDisplayFunc(display);
    glutReshapeFunc(reshape);
    startMs = glutGet(GLUT_ELAPSED_TIME);
    glutTimerFunc(8, update, 0);                                     // animation starts automatically
    glutMainLoop();
    return 0;
}
