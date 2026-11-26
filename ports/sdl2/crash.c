/*
 * crash.c - on a crash, write hook_crash.txt beside the program: the
 * exception, a symbolized native stack (DbgHelp) and the state of both
 * emulated CPUs, so a report says where the game was.
 */
#include "app.h"
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>

static App *crash_app;

static void dump_cpu(FILE *f, const char *name, NecCpu *c)
{
	if (!c || !c->rw) return;
	fprintf(f, "%s: PS:IP %04x:%04x (linear %05x)  SS:SP %04x:%04x  DS0 %04x DS1 %04x\n", name,
		c->sr[1], c->ip, ((unsigned)c->sr[1] << 4) + c->ip, c->sr[2], c->rw[4], c->sr[3], c->sr[0]);
	fprintf(f, "    regs %04x %04x %04x %04x %04x %04x %04x %04x  cycles %llu  interpreted %llu\n",
		c->rw[0], c->rw[1], c->rw[2], c->rw[3], c->rw[4], c->rw[5], c->rw[6], c->rw[7],
		(unsigned long long)c->total_cycles, (unsigned long long)c->interp_steps);
}

static LONG WINAPI on_crash(EXCEPTION_POINTERS *ep)
{
	char path[1100];
	snprintf(path, sizeof(path), "%shook_crash.txt", crash_app ? crash_app->base_dir : "");
	FILE *f = fopen(path, "w");
	if (!f) f = stderr;
	fprintf(f, "Hook recompiled %s crashed: exception %08lx at %p\n", HOOK_VERSION,
		ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
	if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
		fprintf(f, "  %s address %p\n", ep->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading",
			(void *)ep->ExceptionRecord->ExceptionInformation[1]);
	HANDLE proc = GetCurrentProcess(), thread = GetCurrentThread();
	SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
	SymInitialize(proc, NULL, TRUE);
	CONTEXT ctx = *ep->ContextRecord;
	STACKFRAME64 sf;
	memset(&sf, 0, sizeof(sf));
	sf.AddrPC.Offset = ctx.Rip; sf.AddrPC.Mode = AddrModeFlat;
	sf.AddrFrame.Offset = ctx.Rbp; sf.AddrFrame.Mode = AddrModeFlat;
	sf.AddrStack.Offset = ctx.Rsp; sf.AddrStack.Mode = AddrModeFlat;
	char symbuf[sizeof(SYMBOL_INFO) + 256];
	SYMBOL_INFO *sym = (SYMBOL_INFO *)symbuf;
	for (int i = 0; i < 32; i++) {
		if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, thread, &sf, &ctx, NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL))
			break;
		memset(symbuf, 0, sizeof(symbuf));
		sym->SizeOfStruct = sizeof(SYMBOL_INFO);
		sym->MaxNameLen = 255;
		DWORD64 disp = 0;
		IMAGEHLP_LINE64 line;
		DWORD ldisp = 0;
		memset(&line, 0, sizeof(line));
		line.SizeOfStruct = sizeof(line);
		const char *name = SymFromAddr(proc, sf.AddrPC.Offset, &disp, sym) ? sym->Name : "?";
		if (SymGetLineFromAddr64(proc, sf.AddrPC.Offset, &ldisp, &line))
			fprintf(f, "  #%d %s+0x%llx  %s:%lu\n", i, name, (unsigned long long)disp, line.FileName, line.LineNumber);
		else
			fprintf(f, "  #%d %s+0x%llx\n", i, name, (unsigned long long)disp);
	}
	if (crash_app && crash_app->m) {
		dump_cpu(f, "main V33", &crash_app->m->main);
		if (crash_app->snd) dump_cpu(f, "sound V35", &crash_app->snd->cpu);
		fprintf(f, "frame %llu\n", (unsigned long long)crash_app->m->frame_number);
	}
	if (f != stderr) {
		fclose(f);
		fprintf(stderr, "crashed: see %s\n", path);
	}
	return EXCEPTION_EXECUTE_HANDLER;
}

void crash_install(App *a)
{
	crash_app = a;
	SetUnhandledExceptionFilter(on_crash);
}
#else
void crash_install(App *a) { (void)a; }
#endif
