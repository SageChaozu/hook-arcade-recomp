/* input.c - keyboards and game controllers to the board's input ports */
#include "app.h"
#include <string.h>

void input_open_pads(App *a)
{
	for (int i = 0; i < SDL_NumJoysticks() && i < 8; i++) {
		if (!SDL_IsGameController(i)) continue;
		for (int p = 0; p < 4; p++) {
			if (a->pads[p]) continue;
			a->pads[p] = SDL_GameControllerOpen(i);
			break;
		}
	}
}

void input_close_pads(App *a)
{
	for (int p = 0; p < 4; p++)
		if (a->pads[p]) { SDL_GameControllerClose(a->pads[p]); a->pads[p] = NULL; }
}

void input_handle_device_event(App *a, const SDL_Event *e)
{
	if (e->type == SDL_CONTROLLERDEVICEADDED) {
		SDL_GameController *gc = SDL_GameControllerOpen(e->cdevice.which);
		if (!gc) return;
		SDL_JoystickID id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gc));
		for (int p = 0; p < 4; p++)
			if (a->pads[p] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(a->pads[p])) == id) {
				SDL_GameControllerClose(gc);
				return;
			}
		for (int p = 0; p < 4; p++)
			if (!a->pads[p]) { a->pads[p] = gc; app_message(a, "PAD %d: %.24s", p + 1, SDL_GameControllerName(gc)); return; }
		SDL_GameControllerClose(gc);
	} else if (e->type == SDL_CONTROLLERDEVICEREMOVED) {
		for (int p = 0; p < 4; p++)
			if (a->pads[p] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(a->pads[p])) == e->cdevice.which) {
				SDL_GameControllerClose(a->pads[p]);
				a->pads[p] = NULL;
			}
	}
}

static void read_player(App *a, int p, int held[BTN_COUNT])
{
	const Uint8 *ks = SDL_GetKeyboardState(NULL);
	memset(held, 0, sizeof(int) * BTN_COUNT);
	if (!a->menu_open)
		for (int b = 0; b < BTN_COUNT; b++)
			if (a->cfg.keys[p][b] && ks[a->cfg.keys[p][b]]) held[b] = 1;
	SDL_GameController *gc = a->pads[p];
	if (gc && !a->menu_open) {
		const int dz = 12000;
		int lx = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTX);
		int ly = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTY);
		held[BTN_UP] |= SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_DPAD_UP) || ly < -dz;
		held[BTN_DOWN] |= SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_DPAD_DOWN) || ly > dz;
		held[BTN_LEFT] |= SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_DPAD_LEFT) || lx < -dz;
		held[BTN_RIGHT] |= SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || lx > dz;
		held[BTN_ATTACK] |= SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_A) || SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_X);
		held[BTN_JUMP] |= SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_B) || SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_Y);
		held[BTN_START] |= SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_START);
		held[BTN_COIN] |= SDL_GameControllerGetButton(gc, SDL_CONTROLLER_BUTTON_BACK);
	}
	/* the joystick can't be held both ways at once (an 8-way stick) */
	if (held[BTN_UP] && held[BTN_DOWN]) held[BTN_UP] = held[BTN_DOWN] = 0;
	if (held[BTN_LEFT] && held[BTN_RIGHT]) held[BTN_LEFT] = held[BTN_RIGHT] = 0;
	if (a->cfg.autofire && held[BTN_ATTACK] && ((a->frames_run >> 2) & 1)) held[BTN_ATTACK] = 0;
}

/* m92_4player: RIGHT 1, LEFT 2, DOWN 4, UP 8, BUTTON2 0x40, BUTTON1 0x80 per player byte */
static uint8_t joy_bits(const int h[BTN_COUNT])
{
	uint8_t v = 0xff;
	if (h[BTN_RIGHT]) v &= ~0x01;
	if (h[BTN_LEFT]) v &= ~0x02;
	if (h[BTN_DOWN]) v &= ~0x04;
	if (h[BTN_UP]) v &= ~0x08;
	if (h[BTN_JUMP]) v &= ~0x40;
	if (h[BTN_ATTACK]) v &= ~0x80;
	return v;
}

void input_apply(App *a)
{
	int h[4][BTN_COUNT];
	for (int p = 0; p < 4; p++) read_player(a, p, h[p]);
	M92Inputs *in = &a->m->in;
	in->p1_p2 = (uint16_t)(joy_bits(h[0]) | (joy_bits(h[1]) << 8));
	uint8_t p3 = joy_bits(h[2]), p4 = joy_bits(h[3]);
	if (h[2][BTN_START]) p3 &= ~0x10;
	if (h[2][BTN_COIN]) p3 &= ~0x20;
	if (h[3][BTN_START]) p4 &= ~0x10;
	if (h[3][BTN_COIN]) p4 &= ~0x20;
	in->p3_p4 = (uint16_t)(p3 | (p4 << 8));
	const Uint8 *ks = SDL_GetKeyboardState(NULL);
	uint16_t c = 0x7f;
	if (h[0][BTN_START]) c &= ~0x01;
	if (h[1][BTN_START]) c &= ~0x02;
	if (h[0][BTN_COIN]) c &= ~0x04;
	if (h[1][BTN_COIN]) c &= ~0x08;
	if (!a->menu_open && ks[SDL_SCANCODE_9]) c &= ~0x10;    /* service coin */
	if (!a->menu_open && ks[SDL_SCANCODE_F2]) c &= ~0x20;   /* service (test) switch */
	in->coins = c;
	uint16_t dsw = (uint16_t)a->cfg.dsw;
	if (a->cfg.four_players) dsw &= ~0x0200; else dsw |= 0x0200;
	in->dsw = dsw;
}
