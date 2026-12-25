/* ex_fx.h - what the EX Special Attack puts on the picture (see ex_fx.c) */
#ifndef HOOK_EX_FX_H
#define HOOK_EX_FX_H
#include <stdint.h>
struct App;
typedef struct Canvas { uint32_t *px; int w, x0, scale; } Canvas;   /* a picture: how wide (at 1x), where the board's 320 begin in it, and how large each dot */
void ex_fx_draw(const struct App *a, const Canvas *cv);             /* once a picture, whether one is going on or not */
#endif
