#include "easings.h"

#include <math.h>

#define PI_F    3.14159274f
#define HALFPI_F (PI_F / 2.0f)

static float out_bounce(float p)
{
    if (p < 4 / 11.0f)
        return (121 * p * p) / 16.0f;
    if (p < 8 / 11.0f)
        return (((363 / 40.0f) * p * p) - ((99 / 10.0f) * p)) + (17 / 5.0f);
    if (p < 9 / 10.0f)
        return (((4356 / 361.0f) * p * p) - ((35442 / 1805.0f) * p)) + (16061 / 1805.0f);
    return (((54 / 5.0f) * p * p) - ((513 / 25.0f) * p)) + (268 / 25.0f);
}

float heck_ease(float p, int function)
{
    float f;
    switch (function) {
    case 1: return floorf(p);                                                   // easeStep
    case 2: return p * p;                                                       // easeInQuad
    case 3: return -(p * (p - 2));                                              // easeOutQuad
    case 4: return p < 0.5f ? 2 * p * p : ((-2 * p * p) + (4 * p)) - 1;         // easeInOutQuad
    case 5: return p * p * p;                                                   // easeInCubic
    case 6: f = p - 1; return (f * f * f) + 1;                                  // easeOutCubic
    case 7:                                                                     // easeInOutCubic
        if (p < 0.5f)
            return 4 * p * p * p;
        f = (2 * p) - 2;
        return (0.5f * f * f * f) + 1;
    case 8: return p * p * p * p;                                               // easeInQuart
    case 9: f = p - 1; return (f * f * f * (1 - p)) + 1;                        // easeOutQuart
    case 10:                                                                    // easeInOutQuart
        if (p < 0.5f)
            return 8 * p * p * p * p;
        f = p - 1;
        return (-8 * f * f * f * f) + 1;
    case 11: return p * p * p * p * p;                                          // easeInQuint
    case 12: f = p - 1; return (f * f * f * f * f) + 1;                         // easeOutQuint
    case 13:                                                                    // easeInOutQuint
        if (p < 0.5f)
            return 16 * p * p * p * p * p;
        f = (2 * p) - 2;
        return (0.5f * f * f * f * f * f) + 1;
    case 14: return sinf((p - 1) * HALFPI_F) + 1;                               // easeInSine
    case 15: return sinf(p * HALFPI_F);                                         // easeOutSine
    case 16: return 0.5f * (1 - cosf(p * PI_F));                                // easeInOutSine
    case 17: return 1 - sqrtf(1 - (p * p));                                     // easeInCirc
    case 18: return sqrtf((2 - p) * p);                                         // easeOutCirc
    case 19:                                                                    // easeInOutCirc
        if (p < 0.5f)
            return 0.5f * (1 - sqrtf(1 - (4 * (p * p))));
        return 0.5f * (sqrtf(-((2 * p) - 3) * ((2 * p) - 1)) + 1);
    case 20: return p <= 0.0f ? p : powf(2, 10 * (p - 1));                      // easeInExpo
    case 21: return p >= 1.0f ? p : 1 - powf(2, -10 * p);                       // easeOutExpo
    case 22:                                                                    // easeInOutExpo
        if (p == 0.0f || p >= 1.0f)
            return p;
        if (p < 0.5f)
            return 0.5f * powf(2, (20 * p) - 10);
        return (-0.5f * powf(2, (-20 * p) + 10)) + 1;
    case 23: return sinf(13 * HALFPI_F * p) * powf(2, 10 * (p - 1));            // easeInElastic
    case 24: return (sinf(-13 * HALFPI_F * (p + 1)) * powf(2, -10 * p)) + 1;    // easeOutElastic
    case 25:                                                                    // easeInOutElastic
        if (p < 0.5f)
            return 0.5f * sinf(13 * HALFPI_F * (2 * p)) * powf(2, 10 * ((2 * p) - 1));
        return 0.5f * ((sinf(-13 * HALFPI_F * (2 * p)) * powf(2, -10 * ((2 * p) - 1))) + 2);
    case 26: return (p * p * p) - (p * sinf(p * PI_F));                         // easeInBack
    case 27: f = 1 - p; return 1 - ((f * f * f) - (f * sinf(f * PI_F)));        // easeOutBack
    case 28:                                                                    // easeInOutBack
        if (p < 0.5f) {
            f = 2 * p;
            return 0.5f * ((f * f * f) - (f * sinf(f * PI_F)));
        }
        f = 1 - ((2 * p) - 1);
        return (0.5f * (1 - ((f * f * f) - (f * sinf(f * PI_F))))) + 0.5f;
    case 29: return 1 - out_bounce(1 - p);                                      // easeInBounce
    case 30: return out_bounce(p);                                              // easeOutBounce
    case 31:                                                                    // easeInOutBounce
        if (p < 0.5f)
            return 0.5f * (1 - out_bounce(1 - p * 2));
        return (0.5f * out_bounce((p * 2) - 1)) + 0.5f;
    default: return p;                                                          // easeLinear (0) and unknown
    }
}

static float lerpf(float a, float b, float t) { return a + (b - a) * t; }

Color lerp_rgb(Color a, Color b, float t)
{
    return (Color){lerpf(a.r, b.r, t), lerpf(a.g, b.g, t), lerpf(a.b, b.b, t), lerpf(a.a, b.a, t)};
}

// UnityEngine.Color.RGBToHSV.
static void rgb_to_hsv(Color c, float *h, float *s, float *v)
{
    float off, x, y;
    if (c.b > c.g && c.b > c.r) {
        off = 4, *v = c.b, x = c.r, y = c.g;
    } else if (c.g > c.r) {
        off = 2, *v = c.g, x = c.b, y = c.r;
    } else {
        off = 0, *v = c.r, x = c.g, y = c.b;
    }
    if (*v == 0) {
        *h = *s = 0;
        return;
    }
    float mn = x < y ? x : y;
    float d = *v - mn;
    if (d > 0) {
        *s = d / *v;
        *h = off + (x - y) / d;
    } else {
        *s = 0;
        *h = off + (x - y);
    }
    *h /= 6;
    if (*h < 0)
        *h += 1;
}

// UnityEngine.Color.HSVToRGB(h, s, v, hdr: true).
static Color hsv_to_rgb(float h, float s, float v)
{
    Color c = {v, v, v, 1};
    if (s == 0)
        return c;
    if (v == 0)
        return (Color){0, 0, 0, 1};
    float h6 = h * 6;
    int i = (int)floorf(h6);
    float f = h6 - (float)i, p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    c = (Color){0, 0, 0, 1}; // other sectors stay black, as in Unity
    switch (i) {
    case -1: c = (Color){v, p, q, 1}; break;
    case 0: c = (Color){v, t, p, 1}; break;
    case 1: c = (Color){q, v, p, 1}; break;
    case 2: c = (Color){p, v, t, 1}; break;
    case 3: c = (Color){p, q, v, 1}; break;
    case 4: c = (Color){t, p, v, 1}; break;
    case 5: c = (Color){v, p, q, 1}; break;
    case 6: c = (Color){v, t, p, 1}; break;
    }
    return c;
}

Color lerp_hsv(Color a, Color b, float t)
{
    float ah, as, av, bh, bs, bv;
    rgb_to_hsv(a, &ah, &as, &av);
    rgb_to_hsv(b, &bh, &bs, &bv);
    Color c = hsv_to_rgb(lerpf(ah, bh, t), lerpf(as, bs, t), lerpf(av, bv, t));
    c.a = lerpf(a.a, b.a, t);
    return c;
}
