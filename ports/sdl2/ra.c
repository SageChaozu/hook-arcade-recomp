/*
 * ra.c - RetroAchievements: the set made for the arcade game (game 12183 on retroachievements.org, by Wimpy),
 * earned here in casual mode.
 *
 * The rules for recompilations (docs.retroachievements.org/general/recomps-and-decomps.html): casual only (hardcore
 * is switched off as the client is made, and never on), the existing set unchanged, the game known by its hash (never
 * by a game id written here), the user's token kept and never the password, and a User-Agent of our own on every
 * request ("HookRecompiled/0.6.0 (Windows)" and rcheevos' own part).
 *
 * The set was made in FinalBurn Neo, so its addresses are offsets into the block of memory FBNeo's M92 driver gives
 * RetroAchievements ("All Ram", d_m92.cpp's MemIndex, the same for the three versions):
 *     0x00000  sprite RAM (0x800)            0x21000  the sound CPU's RAM (0x4000)
 *     0x00800  the sprite buffer (0x800)      0x25000  palette RAM (0x1000)
 *     0x01000  video RAM (0x10000)            0x26000  sound status, sound latch (4 bytes each)
 *     0x11000  the main CPU's RAM E0000-EFFFF 0x26008  the playfields' controls (4 x 8 bytes)
 * read_memory() below gives the board's bytes in that order. The achievements only read: the game and its replays
 * are the same with them or without.
 *
 * Achievements count in offline Arcade games chosen with them (Play > Arcade > With RetroAchievements: Session.ra,
 * which plays the arcade's game with the switches the set was made with, and none of the port's aids), not online (the set is one player's,
 * and every peer runs the same game), nor in Plus, Training, Practice or replays, nor with Widescreen's or No
 * Slowdown's rule (they change where enemies come from and how often the game slows down, which some achievements
 * depend on).
 *
 * The server is spoken to by WinHTTP on a thread of its own; its answers are handed to rcheevos on the game's thread,
 * in ra_update().
 */
#include "app.h"
#include "ra.h"
#include "ui.h"
#include "rc_client.h"
#include "rc_consoles.h"
#include "../../third_party/rcheevos/src/rhash/md5.h"
#include "../../third_party/rcheevos/src/rc_client_internal.h"   /* (the rich presence's override: what the site says between games) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#endif

static rc_client_t *client;
static struct App *app;
static char status_line[160];
static bool logging_in, loading, frame_ran;
/* a set that would not load (no set for this hash, or no server) is not asked for again until the next reset,
 * login or switch-on, rather than every frame */
static char failed_set[13];
static char loaded_set[13];      /* the version whose set is loaded ("": none) */
/* The set is loaded whenever the account is logged in (so its list can be looked at from the menus), but the
 * achievements are checked only in a RetroAchievements game ("active"): was_active is what they were last frame */
static bool was_active;
static uint32_t pop_serial, ind_serial;   /* change when the pop-up's or the corner's picture must be drawn again */

static void popup(int kind, const char *head, const char *title, const char *text, const char *badge_url, uint32_t points);
static void snapshots_clear(void);
static void indicators_clear(void);
static void list_clear(void);

/* ---- the server: requests done by a thread of their own --------------------------------------------------------- */
typedef struct Req {
	char *url, *post, *ctype;
	int kind;                         /* 0 rcheevos' request, 1 a badge's picture */
	rc_client_server_callback_t cb;
	void *cb_data;
	char *body;
	size_t len;
	int status;
	struct Req *next;
} Req;
static SDL_Thread *worker;
static SDL_mutex *lock;
static SDL_cond *wake;
static Req *pending, *done;
static bool quitting;
static char user_agent[200];

static char *dup_str(const char *s) { if (!s) return NULL; size_t n = strlen(s) + 1; char *d = (char *)malloc(n); memcpy(d, s, n); return d; }

static void queue_push(Req **q, Req *r)
{
	r->next = NULL;
	while (*q) q = &(*q)->next;
	*q = r;
}

#ifdef _WIN32
static HINTERNET http_session;

/* one request: the body and the HTTP status, or status RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR if the server
 * could not be reached */
static void http_do(Req *r)
{
	r->status = RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
	wchar_t wurl[2048], host[256], path[2048];
	if (!MultiByteToWideChar(CP_UTF8, 0, r->url, -1, wurl, 2048)) return;
	URL_COMPONENTS uc;
	memset(&uc, 0, sizeof(uc));
	uc.dwStructSize = sizeof(uc);
	uc.dwHostNameLength = uc.dwUrlPathLength = uc.dwExtraInfoLength = (DWORD)-1;
	if (!WinHttpCrackUrl(wurl, 0, 0, &uc) || uc.dwHostNameLength >= 256) return;
	memcpy(host, uc.lpszHostName, uc.dwHostNameLength * sizeof(wchar_t));
	host[uc.dwHostNameLength] = 0;
	_snwprintf(path, 2048, L"%.*s%.*s", (int)uc.dwUrlPathLength, uc.lpszUrlPath, (int)uc.dwExtraInfoLength, uc.lpszExtraInfo ? uc.lpszExtraInfo : L"");
	path[2047] = 0;
	if (!http_session) {
		wchar_t ua[200];
		MultiByteToWideChar(CP_UTF8, 0, user_agent, -1, ua, 200);
		http_session = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		if (!http_session) http_session = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		if (!http_session) return;
		WinHttpSetTimeouts(http_session, 10000, 10000, 15000, 30000);
	}
	HINTERNET con = WinHttpConnect(http_session, host, uc.nPort, 0);
	HINTERNET req = con ? WinHttpOpenRequest(con, r->post ? L"POST" : L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
		uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : NULL;
	if (req) {
		wchar_t headers[256] = L"";
		if (r->post) _snwprintf(headers, 256, L"Content-Type: %hs\r\n", r->ctype ? r->ctype : "application/x-www-form-urlencoded");
		const DWORD plen = r->post ? (DWORD)strlen(r->post) : 0;
		if (WinHttpSendRequest(req, headers[0] ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers[0] ? (DWORD)-1L : 0,
		                       r->post ? r->post : WINHTTP_NO_REQUEST_DATA, plen, plen, 0) && WinHttpReceiveResponse(req, NULL)) {
			DWORD code = 0, sz = sizeof(code);
			WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
			size_t cap = 16384, len = 0;
			char *body = (char *)malloc(cap + 1);
			bool ok = true;
			for (;;) {
				DWORD avail = 0, got = 0;
				if (!WinHttpQueryDataAvailable(req, &avail)) { ok = false; break; }
				if (!avail) break;
				if (len + avail > cap) { while (len + avail > cap) cap *= 2; body = (char *)realloc(body, cap + 1); }
				if (!WinHttpReadData(req, body + len, avail, &got)) { ok = false; break; }
				len += got;
			}
			if (ok) { body[len] = 0; r->body = body; r->len = len; r->status = (int)code; }
			else free(body);
		}
		WinHttpCloseHandle(req);
	}
	if (con) WinHttpCloseHandle(con);
}
#else
static void http_do(Req *r) { r->status = RC_API_SERVER_RESPONSE_CLIENT_ERROR; }
#endif

static int worker_main(void *unused)
{
	(void)unused;
	SDL_LockMutex(lock);
	while (!quitting) {
		if (!pending) { SDL_CondWait(wake, lock); continue; }
		Req *r = pending;
		pending = r->next;
		SDL_UnlockMutex(lock);
		http_do(r);
		SDL_LockMutex(lock);
		queue_push(&done, r);
	}
	SDL_UnlockMutex(lock);
	return 0;
}

static void send_req(Req *r)
{
	SDL_LockMutex(lock);
	queue_push(&pending, r);
	SDL_CondSignal(wake);
	SDL_UnlockMutex(lock);
}

static void RC_CCONV server_call(const rc_api_request_t *request, rc_client_server_callback_t callback, void *callback_data, rc_client_t *c)
{
	(void)c;
	Req *r = (Req *)calloc(1, sizeof(Req));
	r->url = dup_str(request->url);
	r->post = dup_str(request->post_data);
	r->ctype = dup_str(request->content_type);
	r->cb = callback;
	r->cb_data = callback_data;
	send_req(r);
}

/* ---- the badges: pictures from the server, kept in cache/ra beside the program ---------------------------------- */
#define BADGES 320
typedef struct { char url[160]; int state; UiCanvas img; } Badge;   /* state: 1 asked for, 2 here, 3 none */
static Badge badges[BADGES];
static int nbadges;

static void badge_file(const char *url, char *out, size_t n)
{
	/* .../Badge/12345_lock.png -> cache/ra/Badge_12345_lock.png */
	const char *last = strrchr(url, '/');
	const char *dir = last;
	while (dir && dir > url && dir[-1] != '/') dir--;
	char name[96];
	snprintf(name, sizeof(name), "%.*s_%s", dir && last ? (int)(last - dir) : 0, dir ? dir : "", last ? last + 1 : url);
	for (char *p = name; *p; p++) if (*p == '?' || *p == '&' || *p == ':' || *p == '\\') *p = '_';
	snprintf(out, n, "%scache/ra/%s", app->base_dir, name);
}

static void make_dirs(void)
{
#ifdef _WIN32
	char d[1100];
	snprintf(d, sizeof(d), "%scache", app->base_dir);
	CreateDirectoryA(d, NULL);
	snprintf(d, sizeof(d), "%scache/ra", app->base_dir);
	CreateDirectoryA(d, NULL);
#endif
}

static const UiCanvas *badge(const char *url)
{
	if (!url || !url[0]) return NULL;
	for (int i = 0; i < nbadges; i++)
		if (!strcmp(badges[i].url, url)) return badges[i].state == 2 ? &badges[i].img : NULL;
	if (nbadges == BADGES) return NULL;
	Badge *b = &badges[nbadges++];
	snprintf(b->url, sizeof(b->url), "%s", url);
	char path[1200];
	badge_file(url, path, sizeof(path));
	if (ui_image_load(path, &b->img)) { b->state = 2; return &b->img; }
	b->state = 1;
	Req *r = (Req *)calloc(1, sizeof(Req));
	r->url = dup_str(url);
	r->kind = 1;
	send_req(r);
	return NULL;
}

static void badge_arrived(Req *r)
{
	for (int i = 0; i < nbadges; i++) {
		Badge *b = &badges[i];
		if (strcmp(b->url, r->url)) continue;
		b->state = 3;
		if (r->status != 200 || !r->body || r->len < 8) return;
		char path[1200];
		badge_file(r->url, path, sizeof(path));
		make_dirs();
		FILE *f = fopen(path, "wb");
		if (!f) return;
		fwrite(r->body, 1, r->len, f);
		fclose(f);
		if (ui_image_load(path, &b->img)) { b->state = 2; pop_serial++; ind_serial++; }
		return;
	}
}

/* ---- the board's memory, as FBNeo's M92 driver lays it out ------------------------------------------------------ */
static int mem_byte(uint32_t a)
{
	M92 *m = app->m;
	if (!m) return -1;
	if (a < 0x00800) return ((const uint8_t *)m->spriteram)[a];
	if (a < 0x01000) return ((const uint8_t *)m->spriteram_buffer)[a - 0x00800];
	if (a < 0x11000) return m->vram[a - 0x01000];
	if (a < 0x21000) return m->ram[a - 0x11000];
	if (a < 0x25000) return app->snd ? app->snd->ram[a - 0x21000] : 0;
	if (a < 0x26000) return ((const uint8_t *)m->paletteram)[a - 0x25000];
	if (a < 0x26004) return a == 0x26000 ? m->soundlatch2.value : 0;
	if (a < 0x26008) return a == 0x26004 ? m->soundlatch.value : 0;
	if (a < 0x26028) {
		const uint32_t i = a - 0x26008, layer = i / 8, w = (i % 8) / 2;
		const uint16_t v = layer < 3 ? m->pf_control[layer][w] : m->pf_master_control[w];
		return (i & 1) ? v >> 8 : v & 0xff;
	}
	return -1;
}

static uint32_t RC_CCONV read_memory(uint32_t address, uint8_t *buffer, uint32_t num_bytes, rc_client_t *c)
{
	(void)c;
	if (address >= 0x11000 && address + num_bytes <= 0x21000 && app->m) {   /* (nearly every read: the main RAM) */
		memcpy(buffer, &app->m->ram[address - 0x11000], num_bytes);
		return num_bytes;
	}
	for (uint32_t i = 0; i < num_bytes; i++) {
		const int v = mem_byte(address + i);
		if (v < 0) return i;
		buffer[i] = (uint8_t)v;
	}
	return num_bytes;
}

/* ---- which games count ------------------------------------------------------------------------------------------ */
const char *ra_why_off(const App *a)
{
	if (!client || !a->cfg.ra_on || !ra_logged_in() || a->mode == MODE_LAUNCHER) return NULL;
	if (a->mode == MODE_NETGAME) return "Achievements are earned in offline games only";
	if (replay_playing()) return "Replays earn no achievements";
	if (app_bot_on()) return "No achievements with the test bot (--demo)";
	if (practice_on()) return "Practice earns no achievements";
	if (a->sess.training) return "Training earns no achievements";
	if (!a->sess.ra) return "Choose Play > Arcade > With RetroAchievements to earn achievements";
	if (a->sess.plus.on) return "Achievements are earned in Arcade games only";
	if (a->sess.plus.wide) return "Achievements are off with Widescreen's enemy rule (set Widescreen Off before the game starts)";
	if (a->sess.plus.no_slowdown) return "Achievements are off with No Slowdown";
	return NULL;
}

static bool wanted(const App *a)
{
	return client && a->cfg.ra_on && ra_logged_in() && a->m && a->mode != MODE_LAUNCHER && !ra_why_off(a);
}

/* the set kept loaded: logged in, achievements on, a ROM set chosen */
static bool want_loaded(const App *a)
{
	return client && a->cfg.ra_on && ra_logged_in() && a->have_rom && a->roms.info.set[0];
}

static bool active(const App *a) { return ra_game_loaded() && wanted(a); }

/* ---- events ----------------------------------------------------------------------------------------------------- */
enum { POP_UNLOCK, POP_INFO, POP_MASTERED, POP_ERROR };

static void RC_CCONV on_event(const rc_client_event_t *e, rc_client_t *c)
{
	(void)c;
	char t[96];
	switch (e->type) {
	case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
		if (e->achievement->id >= 101000001u) break;   /* (the server's own "Unknown Emulator" warning: not an achievement) */
		popup(POP_UNLOCK, "Achievement Unlocked", e->achievement->title, e->achievement->description, e->achievement->badge_url, e->achievement->points);
		break;
	case RC_CLIENT_EVENT_GAME_COMPLETED: {
		const rc_client_game_t *g = rc_client_get_game_info(client);
		popup(POP_MASTERED, "Set Completed", g ? g->title : "Hook", "Every achievement earned (casual)", g ? g->badge_url : NULL, 0);
		break;
	}
	case RC_CLIENT_EVENT_SERVER_ERROR:
		snprintf(t, sizeof(t), "%s", e->server_error && e->server_error->error_message ? e->server_error->error_message : "The server refused a request");
		popup(POP_ERROR, "RetroAchievements", "Server error", t, NULL, 0);
		break;
	case RC_CLIENT_EVENT_DISCONNECTED:
		if (was_active) popup(POP_ERROR, "RetroAchievements", "Offline", "Unlocks are kept and sent when the connection is back", NULL, 0);
		break;
	case RC_CLIENT_EVENT_RECONNECTED:
		if (was_active) popup(POP_INFO, "RetroAchievements", "Back online", "The unlocks waiting were sent", NULL, 0);
		break;
	case RC_CLIENT_EVENT_ACHIEVEMENT_CHALLENGE_INDICATOR_SHOW:
	case RC_CLIENT_EVENT_ACHIEVEMENT_CHALLENGE_INDICATOR_HIDE:
	case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_SHOW:
	case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_UPDATE:
	case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_HIDE: {
		/* the challenge being attempted (shown small at the bottom right), the progress of a counted one */
		extern void ra_indicator(const rc_client_event_t *e);
		ra_indicator(e);
		break;
	}
	default: break;   /* (leaderboards are hardcore's: none in casual) */
	}
}

static void RC_CCONV on_log(const char *message, const rc_client_t *c)
{
	(void)c;
	printf("ra: %s\n", message);
	fflush(stdout);
}

/* ---- the account ------------------------------------------------------------------------------------------------ */
static void summary_line(void)
{
	const rc_client_user_t *u = rc_client_get_user_info(client);
	if (u) snprintf(status_line, sizeof(status_line), "%s  -  %u points (casual)", u->display_name, u->score_softcore);
}

static void RC_CCONV login_done(int result, const char *error, rc_client_t *c, void *ud)
{
	(void)c; (void)ud;
	logging_in = false;
	if (result == RC_OK) {
		const rc_client_user_t *u = rc_client_get_user_info(client);
		snprintf(app->cfg.ra_user, sizeof(app->cfg.ra_user), "%s", u->username);
		snprintf(app->cfg.ra_token, sizeof(app->cfg.ra_token), "%s", u->token);
		summary_line();
		return;
	}
	if (result == RC_INVALID_CREDENTIALS || result == RC_EXPIRED_TOKEN) app->cfg.ra_token[0] = 0;   /* (log in again) */
	snprintf(status_line, sizeof(status_line), "Not logged in: %s", error && error[0] ? error : "the server could not be reached");
}

void ra_login(App *a, const char *user, const char *password)
{
	if (!client || logging_in || !user[0] || !password[0]) return;
	if (ra_logged_in()) ra_logout(a);
	logging_in = true;
	failed_set[0] = 0;
	snprintf(status_line, sizeof(status_line), "Logging in as %s...", user);
	rc_client_begin_login_with_password(client, user, password, login_done, NULL);
}

static void unload(void)
{
	list_clear();   /* (its rows point into the set) */
	if (client && (loaded_set[0] || loading)) rc_client_unload_game(client);
	loaded_set[0] = 0;
	loading = false;
	was_active = false;
	indicators_clear();
	snapshots_clear();
}

void ra_logout(App *a)
{
	if (!client) return;
	unload();
	rc_client_logout(client);
	a->cfg.ra_token[0] = 0;
	snprintf(status_line, sizeof(status_line), "Type your user name and password, then Log In.");
}

void ra_enable(App *a, bool on)
{
	a->cfg.ra_on = on;
	failed_set[0] = 0;
	if (!client) return;
	if (!on) unload();
	else if (!ra_logged_in() && !logging_in && a->cfg.ra_user[0] && a->cfg.ra_token[0]) {
		logging_in = true;
		snprintf(status_line, sizeof(status_line), "Logging in as %s...", a->cfg.ra_user);
		rc_client_begin_login_with_token(client, a->cfg.ra_user, a->cfg.ra_token, login_done, NULL);
	}
}

bool ra_logged_in(void) { return client && rc_client_get_user_info(client) != NULL; }
bool ra_busy(void) { return logging_in; }
const char *ra_status(void) { return status_line; }
bool ra_game_loaded(void) { return client && loaded_set[0] && rc_client_is_game_loaded(client); }

/* ---- the game's set --------------------------------------------------------------------------------------------- */
static void RC_CCONV load_done(int result, const char *error, rc_client_t *c, void *ud)
{
	(void)c;
	loading = false;
	if (result != RC_OK) {
		loaded_set[0] = 0;
		snprintf(failed_set, sizeof(failed_set), "%s", (const char *)ud);
		snprintf(status_line, sizeof(status_line), "The achievements could not be loaded: %s", error && error[0] ? error : "the server could not be reached");
		if (wanted(app)) popup(POP_ERROR, "RetroAchievements", "No achievements for this game", error && error[0] ? error : "The server could not be reached", NULL, 0);
		return;
	}
	snprintf(loaded_set, sizeof(loaded_set), "%s", (const char *)ud);
	was_active = false;   /* (a RetroAchievements game going on: it starts now, with its summary) */
	summary_line();
}

/* a RetroAchievements game begins: how far the account has got */
static void summary_popup(void)
{
	const rc_client_game_t *g = rc_client_get_game_info(client);
	rc_client_user_game_summary_t s;
	rc_client_get_user_game_summary(client, &s);
	char line[120];
	snprintf(line, sizeof(line), "%u of %u achievements earned  -  casual", s.num_unlocked_achievements, s.num_core_achievements);
	popup(POP_INFO, "RetroAchievements", g && g->title ? g->title : "Hook", line, g ? g->badge_url : NULL, 0);
}

/* the achievements start being checked (a RetroAchievements game began) or stop (it ended, or another game began):
 * from a clean start each time, with nothing left in the corner */
static void sync_active(App *a)
{
	const bool now = active(a);
	if (now == was_active) return;
	was_active = now;
	indicators_clear();
	snapshots_clear();
	if (now) { rc_client_reset(client); summary_popup(); }
}

/* between RetroAchievements games the site is told so, not a stage from memory no achievement is watching */
static int RC_CCONV presence_override(rc_client_t *c, char buffer[], size_t n)
{
	(void)c;
	if (app && was_active) return 0;
	snprintf(buffer, n, "%s", !app || app->mode == MODE_LAUNCHER ? "In the menus" : "Playing without achievements");
	return 1;
}

static void begin_load(App *a)
{
	/* the arcade's hash: the MD5 of the ROM set's name (as rcheevos' rc_hash_arcade makes it from "hook.zip"); the
	 * set known from its contents, whatever the file is called */
	static char set[13];
	snprintf(set, sizeof(set), "%s", a->roms.info.set);
	md5_state_t st;
	md5_byte_t d[16];
	md5_init(&st);
	md5_append(&st, (const md5_byte_t *)set, (int)strlen(set));
	md5_finish(&st, d);
	char hash[33];
	for (int i = 0; i < 16; i++) snprintf(hash + 2 * i, 3, "%02x", d[i]);
	loading = true;
	snapshots_clear();
	rc_client_begin_load_game(client, hash, load_done, set);
}

/* HOOK_DEBUG_RA_POPUP=N: at the Nth display frame, the pop-up of the account's first earned achievement, as an unlock
 * shows it (for pictures; nothing is earned or sent) */
static void debug_popup(void)
{
	static long at = -2, n;
	if (at == -2) { const char *e = SDL_getenv("HOOK_DEBUG_RA_POPUP"); at = e ? atol(e) : -1; }
	if (at < 0 || ++n != at || !ra_game_loaded()) return;
	rc_client_achievement_list_t *l = rc_client_create_achievement_list(client, RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
	if (!l) return;
	for (uint32_t b = 0; b < l->num_buckets; b++)
		for (uint32_t i = 0; i < l->buckets[b].num_achievements; i++) {
			const rc_client_achievement_t *x = l->buckets[b].achievements[i];
			if (x->state != RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED || x->id >= 101000001u) continue;
			popup(POP_UNLOCK, "Achievement Unlocked", x->title, x->description, x->badge_url, x->points);
			rc_client_destroy_achievement_list(l);
			return;
		}
	rc_client_destroy_achievement_list(l);
}

/* ---- each frame ------------------------------------------------------------------------------------------------- */
void ra_frame(App *a)
{
	if (!client) return;
	sync_active(a);
	if (!was_active) return;
	rc_client_do_frame(client);
	frame_ran = true;
}

void ra_reset(App *a)
{
	if (client && active(a)) rc_client_reset(client);
	snapshots_clear();
	failed_set[0] = 0;
}

static void indicators_tick(uint32_t now);

void ra_update(App *a)
{
	if (!client) return;
	app = a;
	/* the server's answers */
	for (;;) {
		SDL_LockMutex(lock);
		Req *r = done;
		if (r) done = r->next;
		SDL_UnlockMutex(lock);
		if (!r) break;
		if (r->kind == 1) badge_arrived(r);
		else {
			rc_api_server_response_t resp;
			resp.body = r->body;
			resp.body_length = r->len;
			resp.http_status_code = r->status;
			r->cb(&resp, r->cb_data);
		}
		free(r->url); free(r->post); free(r->ctype); free(r->body); free(r);
	}
	/* the set loaded while logged in (its list can be looked at anywhere), checked only in a RetroAchievements game */
	const bool keep = want_loaded(a);
	if (keep && !loading && strcmp(loaded_set, a->roms.info.set) && strcmp(failed_set, a->roms.info.set)) {
		if (loaded_set[0]) unload();
		begin_load(a);
	} else if (!keep && (loaded_set[0] || loading)) {
		unload();
	}
	sync_active(a);
	debug_popup();
	/* paused, in the menu, between games: still spoken for (rich presence, unlocks waiting) */
	if (!frame_ran) rc_client_idle(client);
	frame_ran = false;
	indicators_tick(SDL_GetTicks());
}

/* ---- start and end ---------------------------------------------------------------------------------------------- */
void ra_init(App *a)
{
	app = a;
	snprintf(status_line, sizeof(status_line), "Type your user name and password, then Log In.");
	client = rc_client_create(read_memory, server_call);
	if (!client) return;
	rc_client_set_hardcore_enabled(client, 0);   /* casual only: recompilations may not play hardcore */
	rc_client_enable_logging(client, RC_CLIENT_LOG_LEVEL_INFO, on_log);
	rc_client_set_event_handler(client, on_event);
	client->callbacks.rich_presence_override = presence_override;
	char clause[128] = "";
	rc_client_get_user_agent_clause(client, clause, sizeof(clause));
	snprintf(user_agent, sizeof(user_agent), "HookRecompiled/%s (Windows) %s", HOOK_VERSION, clause);
	lock = SDL_CreateMutex();
	wake = SDL_CreateCond();
	worker = SDL_CreateThread(worker_main, "ra_http", NULL);
	SDL_DetachThread(worker);
	if (a->cfg.ra_on && a->cfg.ra_user[0] && a->cfg.ra_token[0]) ra_enable(a, true);
}

void ra_shutdown(void)
{
	if (!client) return;
	unload();
	rc_client_destroy(client);
	client = NULL;
	SDL_LockMutex(lock);
	quitting = true;
	SDL_CondSignal(wake);
	SDL_UnlockMutex(lock);
}

/* ---- progress with states --------------------------------------------------------------------------------------- */
size_t ra_progress_size(void) { return was_active ? rc_client_progress_size(client) : 0; }

bool ra_progress_save(uint8_t *out, size_t n) { return was_active && rc_client_serialize_progress_sized(client, out, n) == RC_OK; }

void ra_progress_load(const uint8_t *in, size_t n)
{
	if (!was_active) return;
	if (in) rc_client_deserialize_progress_sized(client, in, n);
	else rc_client_deserialize_progress(client, NULL);   /* (a state without it: the achievements start over from it) */
}

/* beside the rewind ring's and netplay's state buffers, by their address */
#define SNAPS 2048
typedef struct { const void *key; uint8_t *data; size_t n; } Snap;
static Snap snaps[SNAPS];

static Snap *snap_find(const void *key, bool make)
{
	size_t h = ((uintptr_t)key >> 4) * 2654435761u % SNAPS;
	for (int i = 0; i < SNAPS; i++, h = (h + 1) % SNAPS) {
		if (snaps[h].key == key) return &snaps[h];
		if (!snaps[h].key) {
			if (!make) return NULL;
			snaps[h].key = key;
			return &snaps[h];
		}
	}
	return NULL;
}

static void snapshots_clear(void)
{
	for (int i = 0; i < SNAPS; i++) { free(snaps[i].data); snaps[i].data = NULL; snaps[i].key = NULL; snaps[i].n = 0; }
}

void ra_snapshot(const void *key)
{
	if (!was_active) return;
	Snap *s = snap_find(key, true);
	if (!s) return;
	const size_t n = rc_client_progress_size(client);
	if (s->n != n) { free(s->data); s->data = (uint8_t *)malloc(n); s->n = n; }
	if (s->data && rc_client_serialize_progress_sized(client, s->data, n) != RC_OK) s->n = 0;
}

void ra_restore(const void *key)
{
	if (!was_active) return;
	Snap *s = snap_find(key, false);
	if (s && s->data && s->n) rc_client_deserialize_progress_sized(client, s->data, s->n);
	else rc_client_deserialize_progress(client, NULL);
}

/* ---- the pop-ups ------------------------------------------------------------------------------------------------ */
/* Each is drawn once into a small picture of its own (and again only if its badge arrives), which the renderer
 * then slides and fades over the game: nothing is drawn again frame by frame, so the game never waits for it */
typedef struct { int kind; char head[48], title[96], text[160], badge[160]; uint32_t points; uint32_t shown_at; } Popup;
#define POPUPS 8
static Popup pops[POPUPS];
static int npops;

static uint32_t popup_ms(void) { return (uint32_t)(app && app->cfg.ra_time >= 3 ? app->cfg.ra_time : 5) * 1000u; }

static void popup(int kind, const char *head, const char *title, const char *text, const char *badge_url, uint32_t points)
{
	if (!app->cfg.ra_popups && kind != POP_ERROR) {
		if (kind == POP_UNLOCK) app_message(app, "ACHIEVEMENT: %s", title);
		if ((kind == POP_UNLOCK || kind == POP_MASTERED) && app->cfg.ra_sound) sfx_achievement();
		return;
	}
	if (npops == POPUPS) { memmove(&pops[0], &pops[1], sizeof(Popup) * (POPUPS - 1)); npops--; pop_serial++; }
	Popup *p = &pops[npops++];
	memset(p, 0, sizeof(*p));
	p->kind = kind;
	snprintf(p->head, sizeof(p->head), "%s", head ? head : "");
	snprintf(p->title, sizeof(p->title), "%s", title ? title : "");
	snprintf(p->text, sizeof(p->text), "%s", text ? text : "");
	snprintf(p->badge, sizeof(p->badge), "%s", badge_url ? badge_url : "");
	p->points = points;
	if (p->badge[0]) badge(p->badge);   /* (asked for now, here by the time it shows) */
	if ((kind == POP_UNLOCK || kind == POP_MASTERED) && app->cfg.ra_sound) sfx_achievement();
	if (npops == 1) pop_serial++;
}

void ra_popup_test(App *a)
{
	app = a;
	npops = 0;
	pop_serial++;
	const char *url = NULL;
	if (ra_game_loaded()) {
		rc_client_achievement_list_t *l = rc_client_create_achievement_list(client, RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_PROGRESS);
		static char first[160];
		first[0] = 0;
		if (l && l->num_buckets && l->buckets[0].num_achievements) snprintf(first, sizeof(first), "%s", l->buckets[0].achievements[0]->badge_url);
		if (l) rc_client_destroy_achievement_list(l);
		if (first[0]) url = first;
	}
	const int was = a->cfg.ra_popups;
	a->cfg.ra_popups = 1;   /* (a test is a pop-up, whatever the switch) */
	/* (HOOK_RA_TEST_TITLE / HOOK_RA_TEST_TEXT: other words, to see how long ones are shown) */
	const char *tt = SDL_getenv("HOOK_RA_TEST_TITLE");
	char title[200];
	snprintf(title, sizeof(title), "%s", tt ? tt : "Stage 1");
	const char *tx = SDL_getenv("HOOK_RA_TEST_TEXT");
	popup(POP_UNLOCK, "Achievement Unlocked", title, tx ? tx : "Complete stage 1 by defeating Butcher (a test: nothing is earned)", url, 2);
	a->cfg.ra_popups = was;
}

/* what a challenge needs held, and a counted achievement's progress */
typedef struct { uint32_t id; char badge[160]; } Challenge;
static Challenge challenges[8];
static int nchallenges;
static char progress_badge[160], progress_text[24];
static uint32_t progress_until;

static void indicators_clear(void)
{
	if (nchallenges || progress_until) ind_serial++;
	nchallenges = 0;
	progress_until = 0;
}

void ra_indicator(const rc_client_event_t *e)
{
	switch (e->type) {
	case RC_CLIENT_EVENT_ACHIEVEMENT_CHALLENGE_INDICATOR_SHOW:
		if (nchallenges < 8) {
			challenges[nchallenges].id = e->achievement->id;
			snprintf(challenges[nchallenges].badge, sizeof(challenges[0].badge), "%s", e->achievement->badge_url ? e->achievement->badge_url : "");
			badge(challenges[nchallenges].badge);
			nchallenges++;
		}
		break;
	case RC_CLIENT_EVENT_ACHIEVEMENT_CHALLENGE_INDICATOR_HIDE:
		for (int i = 0; i < nchallenges; i++)
			if (challenges[i].id == e->achievement->id) { challenges[i] = challenges[--nchallenges]; break; }
		break;
	case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_SHOW:
	case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_UPDATE:
		snprintf(progress_badge, sizeof(progress_badge), "%s", e->achievement->badge_url ? e->achievement->badge_url : "");
		snprintf(progress_text, sizeof(progress_text), "%s", e->achievement->measured_progress);
		badge(progress_badge);
		progress_until = SDL_GetTicks() + 2500;
		break;
	case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_HIDE:
		progress_until = 0;
		break;
	}
	ind_serial++;
}

static void indicators_tick(uint32_t now)
{
	if (app->menu_open) {
		/* (the pop-up waits while the menu is up: shown afresh after it) */
		if (npops) pops[0].shown_at = 0;
		return;
	}
	if (npops && !pops[0].shown_at) pops[0].shown_at = now ? now : 1;
	if (npops && now - pops[0].shown_at > popup_ms()) {
		memmove(&pops[0], &pops[1], sizeof(Popup) * (POPUPS - 1));
		npops--;
		pop_serial++;
	}
	if (progress_until && now > progress_until) { progress_until = 0; ind_serial++; }
}

/* a badge, or while it is on its way the game's hook, small, on a dark square */
static void draw_badge(UiCanvas *c, const char *url, int x, int y, int size, int alpha)
{
	const UiCanvas *b = badge(url);
	if (b && b->w > 0) { ui_blit_scaled(c, b, (float)x, (float)y, (float)size / b->w, alpha, true); return; }
	ui_fill_rect(c, x, y, size, size, UI_RGBA(30, 20, 50, alpha * 3 / 4));
	/* no badge: the game's own hook (Hook's, with its cup and lace cuff, from the attract mode), fitted in */
	const UiArt *art = ui_get_art();
	if (art && art->hook.w > 0 && art->hook.h > 0) {
		/* (the hook and its cup: the top of the picture, as wide as it is tall; the cuff below left out) */
		static UiCanvas top;
		static const void *made_from;
		if (made_from != art->hook.px) {
			const int side = art->hook.w < art->hook.h ? art->hook.w : art->hook.h;
			free(top.px);
			top.w = top.h = side;
			top.px = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)side * side);
			if (top.px) for (int r = 0; r < side; r++) memcpy(&top.px[r * side], &art->hook.px[r * art->hook.w + (art->hook.w - side) / 2], sizeof(uint32_t) * (size_t)side);
			made_from = art->hook.px;
		}
		if (top.px) {
			const float k = (float)(size - 6) / (float)top.w;
			ui_blit_scaled(c, &top, (float)(x + 3), (float)(y + 3), k, alpha, true);
			return;
		}
	}
	/* (ui_hook_icon: s = 1 is about 71 px from the hook's top to the cuff's foot, centred 10 px left of x and 9 px
	 * above y) */
	const float s = size * 0.7f / 71.0f;
	ui_hook_icon(c, x + size * 0.5f + 10 * s, y + size * 0.5f + 9.5f * s, s, 0, UI_RGBA(240, 200, 110, alpha));
}

static void frame_box(UiCanvas *c, int w, int h, int edge_w, bool error)
{
	if (ui_retro()) {   /* Menu Style Retro: the game's own box */
		ui_retro_frame(c, 0, 0, w, h, RETRO_GRID, error ? UI_RGBA(60, 12, 10, 255) : UI_RGBA(10, 8, 40, 255), true);
		return;
	}
	const uint32_t edge = error ? UI_RGBA(255, 130, 110, 230) : UI_RGBA(255, 210, 120, 230);
	ui_fill_rect(c, 0, 0, w, h, error ? UI_RGBA(60, 12, 10, 255) : UI_RGBA(22, 12, 40, 255));   /* (solid: the game moves behind it) */
	ui_fill_rect(c, 0, 0, w, edge_w, edge);
	ui_fill_rect(c, 0, h - edge_w, w, edge_w, edge);
	ui_fill_rect(c, 0, 0, edge_w, h, edge);
	ui_fill_rect(c, w - edge_w, 0, edge_w, h, edge);
}

static void points_text(const Popup *p, char *out, size_t n)
{
	snprintf(out, n, "%u point%s", p->points, p->points == 1 ? "" : "s");
}

/* the pop-up's size in the menus' 1280 x 960, by style (Badge Only shows a badge only for unlocks; the rest compact) */
static int pop_style(const Popup *p)
{
	const int st = app->cfg.ra_style;
	if (st == RA_STYLE_BADGE && p->kind != POP_UNLOCK) return RA_STYLE_COMPACT;
	return st >= 0 && st < RA_STYLES ? st : RA_STYLE_CLASSIC;
}

static void pop_size(const Popup *p, int *w, int *h)
{
	switch (pop_style(p)) {
	case RA_STYLE_COMPACT: *w = ui_retro() ? 820 : 720; *h = 92; break;   /* (Retro's letters are wider) */
	case RA_STYLE_BADGE: *w = 150; *h = 182; break;
	default: *w = 1000; *h = 140; break;
	}
}

static void pop_draw(UiCanvas *c, const Popup *p)
{
	const int w = c->w, h = c->h;
	const bool err = p->kind == POP_ERROR;
	char pts[24];
	points_text(p, pts, sizeof(pts));
	ui_clear(c, 0);
	switch (pop_style(p)) {
	case RA_STYLE_BADGE: {
		frame_box(c, w, h, 3, false);
		draw_badge(c, p->badge, 15, 15, 120, 255);
		char plus[16];
		snprintf(plus, sizeof(plus), "+%u", p->points);
		ui_text_ex(c, FONT_ARCADE, 28, (w - ui_text_width(FONT_ARCADE, 28, plus)) / 2, 140, plus, UI_RGBA(255, 226, 140, 255),
			UI_RGBA(240, 170, 70, 255), UI_RGBA(30, 10, 4, 255), 2, 0);
		break;
	}
	case RA_STYLE_COMPACT: {
		frame_box(c, w, h, 2, err);
		int tx = 18;
		if (p->badge[0] || !err) { draw_badge(c, p->badge, 14, 14, 64, 255); tx = 14 + 64 + 16; }
		const int pw = p->points ? ui_text_width(FONT_TEXT_BOLD, 20, pts) + 30 : 0;
		/* (too long: cut, ended with "...": the whole of it is on the Achievements page) */
		char cut[300];
		ui_text_clip(FONT_ARCADE, 18, p->head, w - 18 - tx - pw, cut, sizeof(cut));
		ui_text_ex(c, FONT_ARCADE, 18, tx, 10, cut, UI_RGBA(255, 226, 140, 255), UI_RGBA(240, 170, 70, 255), UI_RGBA(30, 10, 4, 255), 2, 0);
		if (p->points) ui_text(c, FONT_TEXT_BOLD, 20, w - 18 - ui_text_width(FONT_TEXT_BOLD, 20, pts), 10, pts, UI_RGBA(190, 255, 190, 255));
		ui_text_clip(FONT_TEXT_BOLD, 26, p->title, w - 18 - tx, cut, sizeof(cut));
		ui_text(c, FONT_TEXT_BOLD, 26, tx, 34, cut, UI_CREAM);
		if (p->kind != POP_UNLOCK) { ui_text_clip(FONT_TEXT, 18, p->text, w - 18 - tx, cut, sizeof(cut)); ui_text(c, FONT_TEXT, 18, tx, 66, cut, UI_RGBA(210, 205, 226, 255)); }
		break;
	}
	default: {
		frame_box(c, w, h, 3, err);
		const bool r = ui_retro();
		const int bx = r ? 32 : 22;   /* (Retro: as far from the frame's side as from its top) */
		int tx = 26;
		if (p->badge[0] || !err) { draw_badge(c, p->badge, bx, 22, 96, 255); tx = bx + 96 + 24; }
		const int tw = w - 24 - tx;
		const int pw = p->points ? ui_text_width(FONT_TEXT_BOLD, 28, pts) + 30 : 0;
		/* (brighter than UI_DIM, read at a glance over a game; in Retro a light grey, under the title's lilac) */
		const uint32_t desc = r ? UI_RGBA(190, 186, 208, 255) : UI_RGBA(210, 205, 226, 255);
		/* Retro: heading, title and description on the game's lines; one line of description: the three in the middle
		 * of the box, by the badge */
		const bool one = ui_text_width(FONT_TEXT, 22, p->text) <= tw;
		const int dy = r ? (one ? 18 : 7) : 0;
		char cut[300];
		ui_text_clip(FONT_ARCADE, 26, p->head, tw - pw, cut, sizeof(cut));
		ui_text_ex(c, FONT_ARCADE, 26, tx, (r ? 10 : 16) + dy, cut, UI_RGBA(255, 226, 140, 255), UI_RGBA(240, 170, 70, 255), UI_RGBA(30, 10, 4, 255), 2, 0);
		if (p->points) ui_text(c, FONT_TEXT_BOLD, 28, w - 26 - ui_text_width(FONT_TEXT_BOLD, 28, pts), (r ? 9 : 14) + dy, pts, UI_RGBA(190, 255, 190, 255));
		ui_text_clip(FONT_TEXT_BOLD, 32, p->title, tw, cut, sizeof(cut));
		ui_text(c, FONT_TEXT_BOLD, 32, tx, (r ? 34 : 50) + dy, cut, UI_CREAM);
		/* the description: two lines at most, the second cut with "..." */
		if (one) ui_text(c, FONT_TEXT, 22, tx, (r ? 68 : 92) + dy, p->text, desc);
		else ui_wrap_lines(c, FONT_TEXT, 22, tx, (r ? 69 : 84) + dy, tw, p->text, desc, 2);
		break;
	}
	}
}

/* the corner: the challenges being attempted (badges in a row) and a counted achievement's progress above them */
static void ind_size(int *w, int *h)
{
	const int row = nchallenges * 66;
	*w = row > 250 ? row : 250;
	*h = (nchallenges ? 62 : 0) + (progress_until ? 72 : 0);
}

static void ind_draw(UiCanvas *c, bool right)
{
	ui_clear(c, 0);
	const int w = c->w;
	int y = 0;
	if (progress_until) {
		const int s = 48, bw = 250, x = right ? w - bw : 0;
		ui_fill_rect(c, x, y, bw, s + 12, UI_RGBA(10, 6, 24, 210));
		ui_fill_rect(c, x, y, bw, 2, UI_RGBA(255, 210, 120, 200));
		draw_badge(c, progress_badge, x + 8, y + 6, s, 255);
		ui_text(c, FONT_TEXT_BOLD, 28, x + s + 22, y + 14, progress_text, UI_CREAM);
		y += 72;
	}
	for (int i = 0; i < nchallenges; i++) {
		const int s = 56, x = right ? w - (i + 1) * 66 + 3 : i * 66 + 3;
		ui_fill_rect(c, x - 3, y, s + 6, s + 6, UI_RGBA(240, 200, 110, 200));
		draw_badge(c, challenges[i].badge, x, y + 3, s, 255);
	}
}

/* a picture of the overlay's, and its texture (made again when the renderer is) */
typedef struct { UiCanvas cv; SDL_Texture *tex; SDL_Renderer *ren; uint32_t drawn; bool ok; } Layer;
static Layer pop_layer, ind_layer;

static bool layer_size(Layer *l, int w, int h)
{
	if (l->cv.w != w || l->cv.h != h || !l->cv.px) {
		free(l->cv.px);
		l->cv.px = (uint32_t *)calloc((size_t)w * h, 4);
		l->cv.w = w;
		l->cv.h = h;
		l->ok = false;
	}
	return l->cv.px != NULL;
}

static bool layer_upload(Layer *l, SDL_Renderer *ren)
{
	int tw = 0, th = 0;
	if (l->ren != ren) l->tex = NULL;   /* (a new renderer: the old one's textures went with it) */
	l->ren = ren;
	if (l->tex) SDL_QueryTexture(l->tex, NULL, NULL, &tw, &th);
	if (!l->tex || tw != l->cv.w || th != l->cv.h) {
		if (l->tex) SDL_DestroyTexture(l->tex);
		l->tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, l->cv.w, l->cv.h);
		if (!l->tex) return false;
		SDL_SetTextureBlendMode(l->tex, SDL_BLENDMODE_BLEND);
		SDL_SetTextureScaleMode(l->tex, SDL_ScaleModeLinear);
	}
	SDL_UpdateTexture(l->tex, NULL, l->cv.px, l->cv.w * 4);
	l->ok = true;
	return true;
}

void ra_overlay_render(App *a, SDL_Renderer *ren, float ax, float ay, float aw, float ah)
{
	if (!client || !app || a->menu_open) return;
	const float k = aw / UI_W, ky = ah / UI_H;
	const int place = a->cfg.ra_place >= 0 && a->cfg.ra_place < RA_PLACES ? a->cfg.ra_place : RA_PLACE_BOTTOM;
	const int col = place % 3, top = place >= RA_PLACE_TOP, margin = 24;
	/* the corner (bottom right, or bottom left when the pop-ups are there) */
	if (a->cfg.ra_indicators && was_active && (nchallenges || progress_until)) {
		const bool right = place != RA_PLACE_BOTTOM_RIGHT;
		int w, h;
		ind_size(&w, &h);
		if (layer_size(&ind_layer, w, h) && (!ind_layer.ok || ind_layer.drawn != ind_serial || ind_layer.ren != ren)) {
			ind_draw(&ind_layer.cv, right);
			ind_layer.drawn = ind_serial;
			layer_upload(&ind_layer, ren);
		}
		if (ind_layer.ok) {
			const float x = (float)(right ? UI_W - margin - w : margin), y = (float)(UI_H - margin - h);
			const SDL_FRect d = { ax + x * k, ay + y * ky, w * k, h * ky };
			SDL_SetTextureAlphaMod(ind_layer.tex, 255);
			SDL_RenderCopyF(ren, ind_layer.tex, NULL, &d);
		}
	}
	if (!npops || !pops[0].shown_at) return;
	const Popup *p = &pops[0];
	int w, h;
	pop_size(p, &w, &h);
	if (!layer_size(&pop_layer, w, h)) return;
	if (!pop_layer.ok || pop_layer.drawn != pop_serial || pop_layer.ren != ren) {
		pop_draw(&pop_layer.cv, p);
		pop_layer.drawn = pop_serial;
		if (!layer_upload(&pop_layer, ren)) return;
	}
	/* in from its edge, a while, out again */
	const float dur = (float)popup_ms(), age = (float)(SDL_GetTicks() - p->shown_at);
	float t = age < 250 ? age / 250.0f : age > dur - 300 ? (dur - age) / 300.0f : 1.0f;
	if (t < 0) t = 0;
	if (t > 1) t = 1;
	t = 1 - (1 - t) * (1 - t);
	const float x = col == 1 ? margin : col == 2 ? UI_W - margin - w : (UI_W - w) / 2.0f;
	const float y0 = (float)(top ? margin : UI_H - margin - h);
	const float y = y0 + (top ? -1.0f : 1.0f) * (h + margin) * (1 - t);
	const SDL_FRect d = { ax + x * k, ay + y * ky, w * k, h * ky };
	SDL_SetTextureAlphaMod(pop_layer.tex, (Uint8)(255 * t));
	SDL_RenderCopyF(ren, pop_layer.tex, NULL, &d);
}

bool ra_overlay_busy(void) { return npops > 0 || nchallenges || progress_until; }

/* ---- the Achievements page (the pause menu's and the main menu's): a grid of badges -------------------------------
 * The set's achievements as badges, ten to a row, in the set's own order; the one chosen (by keys, pad or the mouse
 * over it) told about in full under the grid. Above it, the filters (All, Earned, Not Earned) and Back */
#define GRID_COLS 10
#define GRID_ROWS 4                 /* rows shown at once (the rest scrolled to) */
#define GRID_CELL 88
#define GRID_PITCH 100
#define GRID_X ((UI_W - (GRID_COLS * GRID_PITCH - (GRID_PITCH - GRID_CELL))) / 2)
#define GRID_Y 288
#define TAB_Y 220
#define TAB_H 50
/* the row above the badges: the three filters, then Back at the right, the gaps even, as wide as the grid */
static void tab_rect(int t, int *x, int *w)
{
	const int grid_w = GRID_COLS * GRID_PITCH - (GRID_PITCH - GRID_CELL), back = 150, gap = 14;
	const int fw = (grid_w - back - 3 * gap) / 3;
	*w = t < 3 ? fw : back;
	*x = t < 3 ? GRID_X + t * (fw + gap) : GRID_X + grid_w - back;
}
enum { F_ALL, F_EARNED, F_NOT, F_COUNT };
#define MAX_ACH 200
static const rc_client_achievement_t *all_ach[MAX_ACH];   /* the set's, in its order */
static int nall;
static const rc_client_achievement_t *shown_ach[MAX_ACH];  /* those the filter lets through */
static int nshown;
static rc_client_achievement_list_t *list;
static int filter, gsel, gtop;
/* The server adds a warning of its own to the set (ids from 101000001, "Unknown Emulator") while this program's name
 * (its User-Agent) is not yet registered with RetroAchievements: never sent, never counted (rcheevos leaves it out of
 * the totals). Kept out of the grid; a line says so instead */
#define RA_WARNING_ID 101000001u
static bool unregistered;
static int focus;                   /* 0 the grid, 1 the row above it (the filters and Back) */
static int tab_focus;               /* on that row: 0-2 a filter, 3 Back */

static void list_clear(void)
{
	if (list) { rc_client_destroy_achievement_list(list); list = NULL; }
	nall = nshown = 0;
}

static bool earned(const rc_client_achievement_t *a) { return a->state == RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED; }

static int filter_count(int f)
{
	int n = 0;
	for (int i = 0; i < nall; i++) n += f == F_ALL || (f == F_EARNED) == earned(all_ach[i]);
	return n;
}

static void apply_filter(void)
{
	nshown = 0;
	for (int i = 0; i < nall; i++)
		if (filter == F_ALL || (filter == F_EARNED) == earned(all_ach[i])) shown_ach[nshown++] = all_ach[i];
	if (gsel >= nshown) gsel = nshown ? nshown - 1 : 0;
	if (gsel < 0) gsel = 0;
}

/* the set's order: its achievements as the server sent them (rcheevos' list groups them by state instead) */
static int order_of(uint32_t id)
{
	const rc_client_subset_info_t *s = client && client->game ? client->game->subsets : NULL;
	if (!s) return 0;
	for (uint32_t i = 0; i < s->public_.num_achievements; i++) if (s->achievements[i].public_.id == id) return (int)i;
	return (int)s->public_.num_achievements;
}

static int by_order(const void *x, const void *y)
{
	const int a = order_of((*(const rc_client_achievement_t *const *)x)->id), b = order_of((*(const rc_client_achievement_t *const *)y)->id);
	return a - b;
}

int ra_list_refresh(void)
{
	list_clear();
	if (!ra_game_loaded()) return 0;
	list = rc_client_create_achievement_list(client, RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
	if (!list) return 0;
	unregistered = false;
	for (uint32_t b = 0; b < list->num_buckets; b++)
		for (uint32_t i = 0; i < list->buckets[b].num_achievements && nall < MAX_ACH; i++) {
			const rc_client_achievement_t *ach = list->buckets[b].achievements[i];
			if (ach->id >= RA_WARNING_ID) { unregistered = true; continue; }
			all_ach[nall++] = ach;
		}
	qsort((void *)all_ach, (size_t)nall, sizeof(all_ach[0]), by_order);
	apply_filter();
	return nall;
}

void ra_list_open(void)
{
	filter = F_ALL;
	gsel = gtop = 0;
	focus = 0;
	tab_focus = 0;
	ra_list_refresh();
}

/* HOOK_DEBUG_RA_GRID: the page filled with made-up achievements, to look at it without an account */
static void debug_fill(void)
{
	static rc_client_achievement_t fake[89];
	static char titles[89][32];
	if (!SDL_getenv("HOOK_DEBUG_RA_GRID") || nall) return;
	for (int i = 0; i < 89; i++) {
		snprintf(titles[i], sizeof(titles[i]), "Achievement %d", i + 1);
		memset(&fake[i], 0, sizeof(fake[i]));
		fake[i].title = titles[i];
		fake[i].description = "A made-up achievement, to see how the page looks (HOOK_DEBUG_RA_GRID).";
		fake[i].points = (uint32_t)(1 + i % 5);
		fake[i].id = (uint32_t)i;
		fake[i].badge_url = "";
		fake[i].badge_locked_url = "";
		fake[i].state = i % 3 == 0 ? RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED : RC_CLIENT_ACHIEVEMENT_STATE_ACTIVE;
		fake[i].unlock_time = fake[i].state == RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED ? (time_t)1765700000 : 0;
		if (i % 7 == 1) { fake[i].measured_percent = 40.0f; snprintf(fake[i].measured_progress, sizeof(fake[i].measured_progress), "4/10"); }
		all_ach[nall++] = &fake[i];
	}
	apply_filter();
}

int ra_list_rows(void)
{
	if (!nall && ra_game_loaded()) ra_list_refresh();   /* (loaded since the page was opened) */
	debug_fill();
	return nall;
}

static void set_filter(int f)
{
	if (f == filter) return;
	filter = f;
	gsel = gtop = 0;
	apply_filter();
	sfx_move();
}

/* keep the chosen badge's row in view */
static void scroll_to_sel(void)
{
	const int row = gsel / GRID_COLS;
	if (row < gtop) gtop = row;
	if (row >= gtop + GRID_ROWS) gtop = row - GRID_ROWS + 1;
	if (gtop < 0) gtop = 0;
}

static void grid_move(int dx, int dy)
{
	if (focus == 1) {
		if (dy > 0 && nshown) { focus = 0; sfx_move(); return; }
		if (dx) {
			const int t = tab_focus + dx;
			if (t < 0 || t > 3) return;
			tab_focus = t;
			if (t < F_COUNT) set_filter(t);
			else sfx_move();
		}
		return;
	}
	if (!nshown) { if (dy < 0) { focus = 1; sfx_move(); } return; }
	int s = gsel;
	if (dx) { s += dx; if (s < 0 || s >= nshown) return; }
	if (dy < 0) {
		if (s < GRID_COLS) { focus = 1; tab_focus = filter; sfx_move(); return; }
		s -= GRID_COLS;
	}
	if (dy > 0) {
		if (s + GRID_COLS < nshown) s += GRID_COLS;
		else if (s / GRID_COLS < (nshown - 1) / GRID_COLS) s = nshown - 1;   /* (the last row is short) */
		else return;
	}
	if (s != gsel) { gsel = s; scroll_to_sel(); sfx_move(); }
}

/* where things are, for the mouse: -1 none, 0..nshown-1 a badge, 1000+t the row above */
static int grid_hit(int x, int y)
{
	if (y >= TAB_Y && y < TAB_Y + TAB_H) {
		for (int t = 0; t < 4; t++) {
			int tx, tw;
			tab_rect(t, &tx, &tw);
			if (x >= tx && x < tx + tw) return 1000 + t;
		}
		return -1;
	}
	if (x < GRID_X || y < GRID_Y) return -1;
	const int cx = (x - GRID_X) / GRID_PITCH, cy = (y - GRID_Y) / GRID_PITCH;
	if (cx >= GRID_COLS || cy >= GRID_ROWS || (x - GRID_X) % GRID_PITCH >= GRID_CELL || (y - GRID_Y) % GRID_PITCH >= GRID_CELL) return -1;
	const int i = (gtop + cy) * GRID_COLS + cx;
	return i < nshown ? i : -1;
}

int ra_grid_event(App *a, const SDL_Event *e)
{
	(void)a;
	if (e->type == SDL_KEYDOWN) {
		switch (e->key.keysym.scancode) {
		case SDL_SCANCODE_UP: grid_move(0, -1); break;
		case SDL_SCANCODE_DOWN: grid_move(0, 1); break;
		case SDL_SCANCODE_LEFT: grid_move(-1, 0); break;
		case SDL_SCANCODE_RIGHT: grid_move(1, 0); break;
		case SDL_SCANCODE_Q: case SDL_SCANCODE_PAGEUP: set_filter((filter + F_COUNT - 1) % F_COUNT); tab_focus = filter; break;
		case SDL_SCANCODE_E: case SDL_SCANCODE_PAGEDOWN: case SDL_SCANCODE_TAB: set_filter((filter + 1) % F_COUNT); tab_focus = filter; break;
		case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_Z:
			if (focus == 1 && tab_focus == 3) return 1;
			if (focus == 1) { focus = nshown ? 0 : 1; sfx_select(); }
			break;
		case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_X: return 1;
		default: break;
		}
		return 0;
	}
	if (e->type == SDL_CONTROLLERBUTTONDOWN) {
		switch (e->cbutton.button) {
		case SDL_CONTROLLER_BUTTON_DPAD_UP: grid_move(0, -1); break;
		case SDL_CONTROLLER_BUTTON_DPAD_DOWN: grid_move(0, 1); break;
		case SDL_CONTROLLER_BUTTON_DPAD_LEFT: grid_move(-1, 0); break;
		case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: grid_move(1, 0); break;
		case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: set_filter((filter + F_COUNT - 1) % F_COUNT); tab_focus = filter; break;
		case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: set_filter((filter + 1) % F_COUNT); tab_focus = filter; break;
		case SDL_CONTROLLER_BUTTON_A:
			if (focus == 1 && tab_focus == 3) return 1;
			if (focus == 1) { focus = nshown ? 0 : 1; sfx_select(); }
			break;
		case SDL_CONTROLLER_BUTTON_B: case SDL_CONTROLLER_BUTTON_GUIDE: case SDL_CONTROLLER_BUTTON_START: return 1;
		}
		return 0;
	}
	if (e->type == SDL_MOUSEMOTION || e->type == SDL_MOUSEBUTTONDOWN) {
		const bool click = e->type == SDL_MOUSEBUTTONDOWN;
		if (click && e->button.button == SDL_BUTTON_RIGHT) return 1;
		const int x = app_mouse_ui_x(click ? e->button.x : e->motion.x), y = (click ? e->button.y : e->motion.y) * UI_H / M92_SCREEN_H;
		const int h = grid_hit(x, y);
		if (h >= 1000) {
			const int t = h - 1000;
			if (click) { if (t == 3) return 1; set_filter(t); tab_focus = t; focus = 1; }
			else if (focus != 1 || tab_focus != t) { focus = 1; tab_focus = t; sfx_move(); }
		} else if (h >= 0 && (h != gsel || focus != 0)) { gsel = h; focus = 0; sfx_move(); }
		return 0;
	}
	if (e->type == SDL_MOUSEWHEEL && e->wheel.y) {
		const int rows = (nshown + GRID_COLS - 1) / GRID_COLS;
		gtop += e->wheel.y > 0 ? -1 : 1;
		if (gtop > rows - GRID_ROWS) gtop = rows - GRID_ROWS;
		if (gtop < 0) gtop = 0;
		if (gsel / GRID_COLS < gtop) gsel = gtop * GRID_COLS;
		if (gsel / GRID_COLS >= gtop + GRID_ROWS) gsel = (gtop + GRID_ROWS - 1) * GRID_COLS;
		if (gsel >= nshown) gsel = nshown ? nshown - 1 : 0;
	}
	return 0;
}

static void tab(UiCanvas *c, int x, int w, const char *label, bool on, bool focused)
{
	if (ui_retro()) {
		/* the game's beige frame; the one shown filled as a list's chosen line, the one pointed at blinking gold */
		ui_retro_frame(c, x, TAB_Y, w, TAB_H, RETRO_GRID, on ? UI_RGBA(88, 0, 0, 255) : UI_RGBA(8, 6, 32, 240), false);
		char cut[60];
		ui_text_clip(FONT_TEXT_BOLD, 24, label, w - 32, cut, sizeof(cut));
		const bool lit = focused && (SDL_GetTicks() / 400) % 2 == 0;
		ui_text_center(c, FONT_TEXT_BOLD, 24, x + w / 2, TAB_Y + 11, cut, lit || on ? UI_GOLD : UI_CREAM);
		return;
	}
	ui_round_rect(c, x, TAB_Y, w, TAB_H, 12, on ? UI_RGBA(150, 96, 30, 240) : UI_RGBA(30, 22, 50, 220),
		on ? UI_RGBA(100, 56, 16, 240) : UI_RGBA(18, 12, 34, 220), focused ? UI_RGBA(255, 240, 190, 255) : on ? UI_GOLD : UI_RGBA(120, 100, 70, 200),
		focused ? 4 : 2);
	ui_text_center(c, FONT_TEXT_BOLD, 24, x + w / 2, TAB_Y + 11, label, on || focused ? UI_CREAM : UI_DIM);
}

/* a line across the page, in the middle; too long: two lines, broken at the space nearest the middle (and those cut
 * with "..." if still too long); returns the y after it */
static int centre_lines(UiCanvas *c, int font, float size, int y, const char *s, uint32_t col)
{
	const int maxw = UI_W - 120, lh = ui_retro() ? 11 * ui_retro_scale(size) : (int)(size * 1.25f);
	if (ui_text_width(font, size, s) <= maxw) { ui_text_center(c, font, size, UI_W / 2, y, s, col); return y + lh; }
	const int n = (int)strlen(s);
	int best = -1;
	for (int i = 0; i < n; i++) if (s[i] == ' ' && (best < 0 || abs(i - n / 2) < abs(best - n / 2))) best = i;
	char a[300], b[300], cut[300];
	snprintf(a, sizeof(a), "%.*s", best < 0 ? n : best, s);
	snprintf(b, sizeof(b), "%s", best < 0 ? "" : s + best + 1);
	ui_text_clip(font, size, a, maxw, cut, sizeof(cut));
	ui_text_center(c, font, size, UI_W / 2, y, cut, col);
	ui_text_clip(font, size, b, maxw, cut, sizeof(cut));
	ui_text_center(c, font, size, UI_W / 2, y + lh, cut, col);
	return y + 2 * lh;
}

void ra_list_draw(App *a, UiCanvas *c, int sel_unused, double t)
{
	(void)sel_unused; (void)t;
	ra_list_rows();
	const rc_client_user_t *u = ra_logged_in() ? rc_client_get_user_info(client) : NULL;
	char head[200];
	if (ra_game_loaded()) {
		rc_client_user_game_summary_t s;
		memset(&s, 0, sizeof(s));
		rc_client_get_user_game_summary(client, &s);
		snprintf(head, sizeof(head), "%s   -   %u of %u earned   -   %u of %u points   -   casual", u ? u->display_name : "",
			s.num_unlocked_achievements, s.num_core_achievements, s.points_unlocked, s.points_core);
	} else snprintf(head, sizeof(head), "%s", !ra_logged_in() ? "Log in under Settings, RetroAchievements" :
		!a->cfg.ra_on ? "Achievements are switched off under Settings, RetroAchievements" :
		loading || !failed_set[0] ? "Loading the achievements..." : status_line);
	int hy = centre_lines(c, FONT_TEXT_BOLD, 26, ui_retro() ? 132 : 130, head, UI_GOLD);
	if (unregistered) centre_lines(c, FONT_TEXT, 20, hy + 2, "Hook Recompiled is not registered with RetroAchievements yet: its \"Unknown Emulator\" warning is left out", UI_RGBA(255, 210, 160, 255));
	else if (!was_active) centre_lines(c, FONT_TEXT, 20, hy + 2, "Earned in Play, Arcade, With Achievements", UI_DIM);
	/* the filters and Back */
	static const char *names[F_COUNT] = { "All", "Earned", "Not Earned" };
	for (int f = 0; f < F_COUNT; f++) {
		char l[40];
		/* (Retro's letters are wider: no brackets) */
		snprintf(l, sizeof(l), ui_retro() ? "%s %d" : "%s  (%d)", names[f], filter_count(f));   /* (Retro's letters are wider) */
		int tx, tw;
		tab_rect(f, &tx, &tw);
		tab(c, tx, tw, l, filter == f, focus == 1 && tab_focus == f);
	}
	const int grid_w = GRID_COLS * GRID_PITCH - (GRID_PITCH - GRID_CELL);
	{ int tx, tw; tab_rect(3, &tx, &tw); tab(c, tx, tw, "Back", false, focus == 1 && tab_focus == 3); }
	/* the badges */
	if (!nshown) {
		ui_text_center(c, FONT_TEXT_BOLD, 28, UI_W / 2, GRID_Y + 150, !nall ? "" : filter == F_EARNED ? "None earned yet" : "Every one earned!", UI_DIM);
	}
	for (int r = 0; r < GRID_ROWS; r++)
		for (int col = 0; col < GRID_COLS; col++) {
			const int i = (gtop + r) * GRID_COLS + col;
			if (i >= nshown) break;
			const rc_client_achievement_t *ach = shown_ach[i];
			const int x = GRID_X + col * GRID_PITCH, y = GRID_Y + r * GRID_PITCH;
			const bool got = earned(ach), chosen = focus == 0 && i == gsel;
			if (chosen && !ui_retro()) ui_glow_rect(c, x - 4, y - 4, GRID_CELL + 8, GRID_CELL + 8, 8, 14, UI_RGBA(255, 210, 120, 150));
			ui_fill_rect(c, x, y, GRID_CELL, GRID_CELL, chosen ? UI_RGBA(255, 236, 170, 255) : got ? UI_RGBA(220, 170, 70, 255) : UI_RGBA(70, 62, 90, 255));
			const int bw = chosen ? 5 : 3;
			draw_badge(c, got ? ach->badge_url : ach->badge_locked_url, x + bw, y + bw, GRID_CELL - 2 * bw, got ? 255 : 210);
			if (!got && ach->measured_percent > 0) {
				/* how far along: a bar along the foot */
				ui_fill_rect(c, x + bw, y + GRID_CELL - bw - 8, GRID_CELL - 2 * bw, 8, UI_RGBA(10, 8, 20, 220));
				ui_fill_rect(c, x + bw, y + GRID_CELL - bw - 8, (int)((GRID_CELL - 2 * bw) * ach->measured_percent / 100.0f), 8, UI_RGBA(120, 230, 140, 255));
			}
		}
	/* more above or below: a bar along the right */
	const int rows = (nshown + GRID_COLS - 1) / GRID_COLS;
	if (rows > GRID_ROWS) {
		const int bx = GRID_X + grid_w + 14, bh = GRID_ROWS * GRID_PITCH - (GRID_PITCH - GRID_CELL);
		ui_fill_rect(c, bx, GRID_Y, 6, bh, UI_RGBA(40, 32, 60, 200));
		ui_fill_rect(c, bx, GRID_Y + bh * gtop / rows, 6, bh * GRID_ROWS / rows, UI_GOLD);
	}
	/* the chosen one, in full */
	const int py = GRID_Y + GRID_ROWS * GRID_PITCH + 2, ph = 178;
	if (ui_retro()) ui_retro_frame(c, GRID_X, py, grid_w, ph, RETRO_GRID, UI_RGBA(8, 6, 32, 250), false);
	else ui_round_rect(c, GRID_X, py, grid_w, ph, 14, UI_RGBA(28, 18, 50, 235), UI_RGBA(16, 10, 30, 235), UI_RGBA(200, 160, 90, 220), 2);
	if (nshown && gsel < nshown) {
		const rc_client_achievement_t *ach = shown_ach[gsel];
		const bool got = earned(ach);
		draw_badge(c, got ? ach->badge_url : ach->badge_locked_url, GRID_X + 20, py + 19, 140, 255);
		const int tx = GRID_X + 190, tw = grid_w - 190 - 24;
		char pts[24];
		snprintf(pts, sizeof(pts), "%u point%s", ach->points, ach->points == 1 ? "" : "s");
		/* (the title cut to leave the points room; the description three lines at most) */
		const int pw = ui_text_width(FONT_TEXT_BOLD, 26, pts) + 24;
		char cut[300];
		ui_text_clip(FONT_TEXT_BOLD, 34, ach->title, tw - pw, cut, sizeof(cut));
		ui_text(c, FONT_TEXT_BOLD, 34, tx, py + 14, cut, ui_retro() ? UI_GOLD : UI_CREAM);
		ui_text(c, FONT_TEXT_BOLD, 26, GRID_X + grid_w - 24 - ui_text_width(FONT_TEXT_BOLD, 26, pts), py + 20, pts, UI_RGBA(190, 255, 190, 255));
		ui_wrap_lines(c, FONT_TEXT, 24, tx, py + 62, tw, ach->description, UI_RGBA(215, 208, 230, 255), 3);
		char st[96];
		if (got && ach->unlock_time) {
			struct tm *tm = localtime(&ach->unlock_time);
			snprintf(st, sizeof(st), "Earned %04d-%02d-%02d", tm ? tm->tm_year + 1900 : 0, tm ? tm->tm_mon + 1 : 0, tm ? tm->tm_mday : 0);
		} else if (got) snprintf(st, sizeof(st), "Earned");
		else if (ach->measured_progress[0]) snprintf(st, sizeof(st), "Not earned yet   -   %s so far", ach->measured_progress);
		else snprintf(st, sizeof(st), "Not earned yet");
		ui_text(c, FONT_TEXT_BOLD, 24, tx, py + ph - 40, st, got ? UI_RGBA(190, 255, 190, 255) : UI_RGBA(255, 210, 160, 255));
	}
}
