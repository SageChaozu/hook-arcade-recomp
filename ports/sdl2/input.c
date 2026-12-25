/* input.c - keyboards and game controllers to the board's input ports */
#include "app.h"
#include "colors.h"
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

/* ---- the pads' buttons, as bindings ---- */
#define PB(b) (1u << SDL_CONTROLLER_BUTTON_##b)

void input_pad_defaults(uint32_t pad[BTN_COUNT])
{
	pad[BTN_UP] = PB(DPAD_UP);
	pad[BTN_DOWN] = PB(DPAD_DOWN);
	pad[BTN_LEFT] = PB(DPAD_LEFT);
	pad[BTN_RIGHT] = PB(DPAD_RIGHT);
	pad[BTN_ATTACK] = PB(A) | PB(X);
	pad[BTN_JUMP] = PB(B);
	pad[BTN_START] = PB(START);
	pad[BTN_COIN] = PB(BACK);
	pad[BTN_SPECIAL] = PB(Y) | PB(LEFTSHOULDER) | PB(RIGHTSHOULDER);
	pad[BTN_RESET] = PB(RIGHTSTICK);
}

static const char *pad_short[] = { "A", "B", "X", "Y", "Back", "Guide", "Start", "LS", "RS", "LB", "RB",
	"D-Up", "D-Down", "D-Left", "D-Right", "Misc", "Paddle 1", "Paddle 2", "Paddle 3", "Paddle 4", "Touchpad" };

void input_pad_label(uint32_t mask, char *out, size_t n)
{
	size_t k = 0;
	out[0] = 0;
	for (int i = 0; i < 26; i++) {
		if (!(mask & (1u << i))) continue;
		const char *t = i == 24 ? "LT" : i == 25 ? "RT" : i < (int)(sizeof(pad_short) / sizeof(pad_short[0])) ? pad_short[i] : "?";
		k += (size_t)snprintf(out + k, k < n ? n - k : 0, "%s%s", k ? "/" : "", t);
		if (k >= n) break;
	}
}

void input_pad_to_ini(uint32_t mask, char *out, size_t n)
{
	size_t k = 0;
	out[0] = 0;
	for (int i = 0; i < 26; i++) {
		if (!(mask & (1u << i))) continue;
		const char *t = i == 24 ? SDL_GameControllerGetStringForAxis(SDL_CONTROLLER_AXIS_TRIGGERLEFT) :
			i == 25 ? SDL_GameControllerGetStringForAxis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT) :
			SDL_GameControllerGetStringForButton((SDL_GameControllerButton)i);
		if (!t) continue;
		k += (size_t)snprintf(out + k, k < n ? n - k : 0, "%s%s", k ? "," : "", t);
		if (k >= n) break;
	}
}

uint32_t input_pad_from_ini(const char *s)
{
	uint32_t m = 0;
	char buf[256];
	snprintf(buf, sizeof(buf), "%s", s);
	for (char *t = strtok(buf, ", "); t; t = strtok(NULL, ", ")) {
		SDL_GameControllerButton b = SDL_GameControllerGetButtonFromString(t);
		SDL_GameControllerAxis x = SDL_GameControllerGetAxisFromString(t);
		if (b != SDL_CONTROLLER_BUTTON_INVALID && b < 24) m |= 1u << b;
		else if (x == SDL_CONTROLLER_AXIS_TRIGGERLEFT) m |= PADB_LT;
		else if (x == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) m |= PADB_RT;
	}
	return m;
}

static void read_player(App *a, int p, int held[BTN_COUNT])
{
	const Uint8 *ks = SDL_GetKeyboardState(NULL);
	memset(held, 0, sizeof(int) * BTN_COUNT);
	/* a player plays on the keys or on one controller, not both (the menus take the arrows, Enter and Esc and
	 * every pad's D-pad and A/B whatever this says) */
	if (!a->menu_open && !a->pads[p])
		for (int b = 0; b < BTN_COUNT; b++)
			if (a->cfg.keys[p][b] && ks[a->cfg.keys[p][b]]) held[b] = 1;
	/* (Enter with Alt held is the full screen's, not a button the game sees) */
	if (!a->menu_open && !a->pads[p] && (SDL_GetModState() & KMOD_ALT) && ks[SDL_SCANCODE_RETURN])
		for (int b = 0; b < BTN_COUNT; b++)
			if (a->cfg.keys[p][b] == SDL_SCANCODE_RETURN) held[b] = 0;
	SDL_GameController *gc = a->pads[p];
	if (gc && !a->menu_open) {
		const int dz = 12000;
		int lx = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTX);
		int ly = SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTY);
		held[BTN_UP] |= ly < -dz;
		held[BTN_DOWN] |= ly > dz;
		held[BTN_LEFT] |= lx < -dz;
		held[BTN_RIGHT] |= lx > dz;
		const uint32_t down = input_pad_held(gc);
		for (int b = 0; b < BTN_COUNT; b++)
			if (down & a->cfg.pad[p][b]) held[b] = 1;
	}
	/* the joystick can't be held both ways at once (an 8-way stick) */
	if (held[BTN_UP] && held[BTN_DOWN]) held[BTN_UP] = held[BTN_DOWN] = 0;
	if (held[BTN_LEFT] && held[BTN_RIGHT]) held[BTN_LEFT] = held[BTN_RIGHT] = 0;
	if (a->cfg.autofire && !a->sess.ra && held[BTN_ATTACK] && ((a->frames_run >> 2) & 1)) held[BTN_ATTACK] = 0;
	/* Plus's third button, the Super. (A game gone on with from a replay of before 0.7.0 has that game's rules: there it is
	 * the game's own two pressed at the same moment) */
	if (!a->sess.plus.on || !a->sess.plus.moves) held[BTN_SPECIAL] = 0;
	else if (held[BTN_SPECIAL] && !a->sess.plus.super) { held[BTN_ATTACK] = held[BTN_JUMP] = 1; held[BTN_SPECIAL] = 0; }
	held[BTN_MENU] = held[BTN_RESET] = held[BTN_SAVE] = held[BTN_LOAD] = 0;   /* (not the game's: see input_button_event) */
	/* a coin or start lasts at least a few frames: the game misses one held for a single frame (a quick tap) */
	static int coin_left[4], start_left[4];
	if (held[BTN_COIN]) coin_left[p] = 3; else if (coin_left[p] > 0) { coin_left[p]--; held[BTN_COIN] = 1; }
	if (held[BTN_START]) start_left[p] = 3; else if (start_left[p] > 0) { start_left[p]--; held[BTN_START] = 1; }
}

uint32_t input_pad_held(SDL_GameController *gc)
{
	uint32_t down = 0;
	if (!gc) return 0;
	for (int i = 0; i < SDL_CONTROLLER_BUTTON_MAX && i < 24; i++)
		if (SDL_GameControllerGetButton(gc, (SDL_GameControllerButton)i)) down |= 1u << i;
	if (SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000) down |= PADB_LT;
	if (SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000) down |= PADB_RT;
	return down;
}

/* A key or pad button bound to Menu (any player's key; a pad's own player's binding), pressed */
bool input_menu_event(App *a, const SDL_Event *e) { return input_button_event(a, e, BTN_MENU); }

bool input_button_event(App *a, const SDL_Event *e, int button)
{
	if (e->type == SDL_KEYDOWN && !e->key.repeat) {
		for (int p = 0; p < 4; p++)
			if (a->cfg.keys[p][button] && a->cfg.keys[p][button] == e->key.keysym.scancode) return true;
		return false;
	}
	SDL_JoystickID id;
	uint32_t bit;
	static bool trigger_was[BTN_COUNT][4][2];
	if (e->type == SDL_CONTROLLERBUTTONDOWN && e->cbutton.button < 24) { id = e->cbutton.which; bit = 1u << e->cbutton.button; }
	else if (e->type == SDL_CONTROLLERAXISMOTION && (e->caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || e->caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT)) {
		id = e->caxis.which;
		bit = e->caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? PADB_LT : PADB_RT;
	} else return false;
	for (int p = 0; p < 4; p++) {
		if (!a->pads[p] || SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(a->pads[p])) != id) continue;
		if (e->type == SDL_CONTROLLERAXISMOTION) {
			/* (a trigger: once as it goes past half way) */
			bool *was = &trigger_was[button][p][bit == PADB_RT];
			const bool now = e->caxis.value > 20000;
			const bool pressed = now && !*was;
			*was = now;
			return pressed && (a->cfg.pad[p][button] & bit);
		}
		return (a->cfg.pad[p][button] & bit) != 0;
	}
	return false;
}

/* On the game's select screen the choice of a character's colours comes between the controls and the game (see
 * colors.h): what a seat's controls are, and what the game is given of them. */
static void colors_between(App *a, int seat, int held[BTN_COUNT])
{
	const uint8_t pressed = (uint8_t)((held[BTN_RIGHT] ? 0x01 : 0) | (held[BTN_LEFT] ? 0x02 : 0) | (held[BTN_DOWN] ? 0x04 : 0) | (held[BTN_UP] ? 0x08 : 0) |
		(held[BTN_JUMP] ? 0x40 : 0) | (held[BTN_ATTACK] ? 0x80 : 0));
	const uint8_t given = colors_controls(a, seat, pressed);
	if (given == pressed) return;
	held[BTN_RIGHT] = (given & 0x01) != 0; held[BTN_LEFT] = (given & 0x02) != 0; held[BTN_DOWN] = (given & 0x04) != 0; held[BTN_UP] = (given & 0x08) != 0;
	held[BTN_JUMP] = (given & 0x40) != 0; held[BTN_ATTACK] = (given & 0x80) != 0;
}

uint8_t input_player_bits(App *a, int player)
{
	int h[BTN_COUNT];
	read_player(a, player, h);
	colors_between(a, a->mode == MODE_NETGAME && a->np ? a->np->my_slot : player, h);
	uint8_t v = 0;
	if (h[BTN_UP]) v |= NPB_UP;
	if (h[BTN_DOWN]) v |= NPB_DOWN;
	if (h[BTN_LEFT]) v |= NPB_LEFT;
	if (h[BTN_RIGHT]) v |= NPB_RIGHT;
	if (h[BTN_ATTACK]) v |= NPB_ATTACK;
	if (h[BTN_JUMP]) v |= NPB_JUMP;
	if (h[BTN_START]) v |= NPB_START;
	if (h[BTN_COIN]) v |= NPB_COIN;
	/* (the Super button: the eight bits are all taken, so it goes as a stick pushed two opposite ways at once, which no
	 * stick can be: left and right, or, when it is held to a side, up and down; see input_to_board) */
	if (h[BTN_SPECIAL]) {
		if (v & (NPB_LEFT | NPB_RIGHT)) v |= NPB_UP | NPB_DOWN;
		else v |= NPB_LEFT | NPB_RIGHT;
	}
	return v;
}

/* the four players' controls to the board's ports (m92_4player: RIGHT 1, LEFT 2,
 * DOWN 4, UP 8, BUTTON2 0x40, BUTTON1 0x80 per player byte; starts and coins
 * of players 1-2 on the coin port, of players 3-4 in their own byte: start 0x10, coin 0x20) */
void input_to_board(M92 *m, const uint8_t from[4])
{
	uint8_t pb[4], in[4];
	uint16_t third = 0;
	for (int p = 0; p < 4; p++) {   /* (the Super button: see input_player_bits) */
		in[p] = from[p];
		if ((in[p] & (NPB_LEFT | NPB_RIGHT)) == (NPB_LEFT | NPB_RIGHT)) { in[p] &= (uint8_t)~(NPB_LEFT | NPB_RIGHT); third |= PLUS_THIRD_BIT(p); }
		else if ((in[p] & (NPB_UP | NPB_DOWN)) == (NPB_UP | NPB_DOWN)) { in[p] &= (uint8_t)~(NPB_UP | NPB_DOWN); third |= PLUS_THIRD_BIT(p); }
	}
	for (int p = 0; p < 4; p++) {
		uint8_t v = 0xff, b = in[p];
		if (b & NPB_RIGHT) v &= ~0x01;
		if (b & NPB_LEFT) v &= ~0x02;
		if (b & NPB_DOWN) v &= ~0x04;
		if (b & NPB_UP) v &= ~0x08;
		if (b & NPB_JUMP) v &= ~0x40;
		if (b & NPB_ATTACK) v &= ~0x80;
		pb[p] = v;
	}
	/* (players three and four: start is bit 4 of their byte, coin bit 5 (MAME's IREM_INPUT_PLAYER_3/4); with the
	 * cabinet's common coin slots, Hook's default, the game takes no coin from bit 5, so their coins also go into
	 * the common slots, three's as coin 1 and four's as coin 2) */
	if (in[2] & NPB_START) pb[2] &= ~0x10;
	if (in[2] & NPB_COIN) pb[2] &= ~0x20;
	if (in[3] & NPB_START) pb[3] &= ~0x10;
	if (in[3] & NPB_COIN) pb[3] &= ~0x20;
	m->in.p1_p2 = (uint16_t)(pb[0] | (pb[1] << 8));
	m->in.p3_p4 = (uint16_t)(pb[2] | (pb[3] << 8));
	uint16_t c = 0x7f;
	if (in[0] & NPB_START) c &= ~0x01;
	if (in[1] & NPB_START) c &= ~0x02;
	if (in[0] & NPB_COIN) c &= ~0x04;
	if (in[1] & NPB_COIN) c &= ~0x08;
	if (in[2] & NPB_COIN) c &= ~0x04;   /* (see above) */
	if (in[3] & NPB_COIN) c &= ~0x08;
	m->in.coins = c | third;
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
	for (int p = 0; p < 4; p++) { read_player(a, p, h[p]); colors_between(a, p, h[p]); }
	M92Inputs *in = &a->m->in;
	in->p1_p2 = (uint16_t)(joy_bits(h[0]) | (joy_bits(h[1]) << 8));
	uint8_t p3 = joy_bits(h[2]), p4 = joy_bits(h[3]);
	if (h[2][BTN_START]) p3 &= ~0x10;   /* (start 0x10, coin 0x20, and the coins in the common slots too: see input_to_board) */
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
	if (h[2][BTN_COIN]) c &= ~0x04;
	if (h[3][BTN_COIN]) c &= ~0x08;
	if (!a->menu_open && ks[SDL_SCANCODE_9]) c &= ~0x10;    /* service coin */
	for (int p = 0; p < 4; p++) if (h[p][BTN_SPECIAL]) c |= PLUS_THIRD_BIT(p);
	in->coins = c;
	in->dsw = app_dsw(a);
}
