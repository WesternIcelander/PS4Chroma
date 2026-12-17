#pragma once
// Heck's easing functions (Heck/Animation/Easings.cs, enum Functions = ChEasing) and Unity's Color.RGBToHSV /
// HSVToRGB, for Chroma's light tweens (ChromaIDColorTween.GetValue: RGB or HSV lerp of the eased time).

#include "unity.h"

float heck_ease(float p, int function); // unknown functions: linear (Interpolate's default)
Color lerp_rgb(Color a, Color b, float t);  // Color.LerpUnclamped
Color lerp_hsv(Color a, Color b, float t);  // the HSV branch of ChromaIDColorTween.GetValue
