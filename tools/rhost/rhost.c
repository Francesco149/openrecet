/* rhost — run retail Recettear inside this process, deterministically.
 * Productized from tools/oracle/p2_run.c + p3_run.c (2026-10-13 prototype).
 *
 *   rhost.exe --exe recettear.unpacked.exe --game <gamedir> --run <rundir> [options]
 *
 * Determinism (all ON by default; --no-* to disable one for experiments):
 *   vtime   timeGetTime/GetTickCount/QPC/QPF/GetLocalTime/GetSystemTime → frame clock
 *   defer   retail CreateThread workers start suspended and run to completion at the
 *           next tick boundary (every load = 1 frame; no CreateThread race)
 *   arena   retail heap = fixed-address deterministic allocator (rh_heap.c)
 *   overlay game dir read-only; writes go copy-on-write to the run dir (rh_files.c)
 *   seed    DAT_006023a0 = --seed (default 19937) at frame 0
 *   input   the real DInput poll is NOT called; slot masks come only from the script
 * Options:
 *   --frames N        stop after N ticks (default: trace end + --tail, else 3000)
 *   --trace F         tests/scenarios/<s>/trace.jsonl (anchor-segmented or flat)
 *   --masks F         "<frame> <hexmask>" lines (sticky)
 *   --flatten F       write the replayed input as a flat frame-absolute trace
 *   --record F        HUMAN PLAY: realtime, real input, writes a flat trace
 *   --realtime        pace ticks at 60 Hz wall clock
 *   --dump-at F[,F]   state dump(s) <rundir>\state_fNNNNNN.rhs (also "end")
 *   --hash-every N    log the state hash every N frames
 *   --hook SPEC       shadow:/replace:/off: + name, comma-separated (rh_hooks.c)
 *   --coverage F      first-hit coverage over the hex VAs in F → <rundir>\coverage.txt
 *   --d3d-proxy DLL   record the D3D8 stream with the v3 proxy; --cap FROM:COUNT
 *   --stall-ms N      hold the window N ms at the end (eyeballing)
 *   --cut             free-play capture: end at a day-boundary save / a later game start (rh_play.c)
 *   --preamble C[:B[:T]]  drive the title to that game start first (turbo; --record hands over after it)
 *   --turbo           --record without realtime pacing (headless tests of the record path)
 *   --headless        fake devices (rh_dev.c); --live PORT the command server (rh_live.c); --snap-test A:B[:K]
 *   --skip-fn VA,..   calls of these (proven-pure render) functions become no-ops; --profile F  EIP samples from tick F
 * Output: <rundir>\rhost.log; last line "RESULT ..." (key=value, parsed by rhost.py). */
#include "rhost.h"

rh_opts_t O;
volatile uint32_t g_frame;
FILE *g_log;
static FILE *g_logf;
static uint32_t g_vclock;
static char g_gamedir_abs[MAX_PATH];
volatile LONG g_live_threads, g_threads_created;
static int g_finished;

/* rhost.log is fully buffered (flushed every 1000 frames, on any exception, at exit): a
 * flush per line cost nothing alone but ~40x wall time with 6 --log-rand runs side by side
 * on Windows (2026-11-04: buy-45pct-accept 4.5 s alone, 160 s each ×6). stdout carries only
 * what the driver reads (RESULT / FATAL / DIVERGE / hook-result), and everything until the
 * log is open. */
static int driver_line(const char *b)
{
    return strstr(b, "RESULT ") || strstr(b, "FATAL") || strstr(b, "DIVERGE") || strstr(b, "hook-result");
}
void rh_log(const char *fmt, ...)
{
    char sb[1024], *b = sb;
    va_list ap;
    va_start(ap, fmt); int n = vsnprintf(sb, sizeof sb, fmt, ap); va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof sb && (b = malloc((size_t)n + 1)) != NULL) {
        va_start(ap, fmt); vsnprintf(b, (size_t)n + 1, fmt, ap); va_end(ap);
    } else if (n >= (int)sizeof sb) b = sb;              /* truncated */
    if (g_logf) fputs(b, g_logf);
    if (!g_logf || driver_line(b)) { fputs(b, stdout); fflush(stdout); }
    if (b != sb) free(b);
}
void rh_log_flush(void) { if (g_logf) fflush(g_logf); fflush(stdout); }
void rh_fatal(const char *fmt, ...)
{
    char b[512]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    rh_log("FATAL %s\nRESULT status=fatal frame=%u\n", b, g_frame);
    rh_log_flush();
    ExitProcess(3);
}
/* last in the VEH chain: flush the buffered log on any real exception, so a crash keeps
 * the lines before it (the INT3 / single-step traps of --coverage / --watch-* excluded) */
static LONG CALLBACK flush_veh(EXCEPTION_POINTERS *e)
{
    DWORD c = e->ExceptionRecord->ExceptionCode;
    if (c != EXCEPTION_BREAKPOINT && c != EXCEPTION_SINGLE_STEP && c != 0x406D1388 /* thread name */) {
        static int n;
        if (rh_snap_fault(e)) return EXCEPTION_CONTINUE_EXECUTION;   /* a savestate write-track fault (rh_snap.c) */
        if (n++ < 8) {
            const CONTEXT *x = e->ContextRecord; const EXCEPTION_RECORD *r = e->ExceptionRecord;
            char st[200] = ""; size_t so = 0;
            const uint32_t *sp = (const uint32_t *)(uintptr_t)x->Esp, *top = (const uint32_t *)((NT_TIB *)NtCurrentTeb())->StackBase;
            for (int i = 0, k = 0; i < 400 && k < 12 && sp + i < top; i++)
                if (sp[i] >= RT_TEXT_LO && sp[i] < RT_TEXT_LO + RT_TEXT_SZ) { so += snprintf(st + so, sizeof st - so, " %x", sp[i]); k++; }
            rh_log("exception %08lx at eip=%08lx (f%u) %s %08lx eax=%08lx ecx=%08lx edx=%08lx ebx=%08lx esi=%08lx edi=%08lx ebp=%08lx esp=%08lx stack:%s\n",
                   c, (unsigned long)x->Eip, g_frame, r->NumberParameters >= 2 ? (r->ExceptionInformation[0] ? "write" : "read") : "-",
                   r->NumberParameters >= 2 ? (unsigned long)r->ExceptionInformation[1] : 0ul, (unsigned long)x->Eax, (unsigned long)x->Ecx,
                   (unsigned long)x->Edx, (unsigned long)x->Ebx, (unsigned long)x->Esi, (unsigned long)x->Edi, (unsigned long)x->Ebp,
                   (unsigned long)x->Esp, st);
        }
        rh_log_flush();
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

/* ---- IAT + call-site patching (retail image only) ---- */
static IMAGE_IMPORT_DESCRIPTOR *imports(void)
{
    IMAGE_NT_HEADERS32 *nt = (void *)(0x400000 + ((IMAGE_DOS_HEADER *)0x400000)->e_lfanew);
    return (void *)(0x400000 + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
}
static uint32_t *iat_slot(const char *name)
{
    for (IMAGE_IMPORT_DESCRIPTOR *d = imports(); d->Name; d++) {
        IMAGE_THUNK_DATA32 *ilt = (void *)(0x400000 + d->OriginalFirstThunk), *iat = (void *)(0x400000 + d->FirstThunk);
        for (; ilt->u1.AddressOfData; ilt++, iat++)
            if (!(ilt->u1.Ordinal & IMAGE_ORDINAL_FLAG32) &&
                !strcmp((char *)((IMAGE_IMPORT_BY_NAME *)(0x400000 + ilt->u1.AddressOfData))->Name, name))
                return (uint32_t *)&iat->u1.Function;
    }
    return NULL;
}
void iat_override(const char *name, void *fn)
{
    uint32_t *s = iat_slot(name);
    if (!s) rh_fatal("iat_override: retail does not import %s", name);
    *s = (uint32_t)(uintptr_t)fn;
}
static int iat_try(const char *name, void *fn) { uint32_t *s = iat_slot(name); if (s) *s = (uint32_t)(uintptr_t)fn; return s != NULL; }
void *iat_lookup(const char *name) { uint32_t *s = iat_slot(name); return s ? (void *)(uintptr_t)*s : NULL; }
int redirect_calls(uint32_t va, void *hook)
{
    int n = 0;
    for (uint8_t *p = (uint8_t *)RT_TEXT_LO, *e = p + RT_TEXT_SZ - 5; p < e; p++) {
        if (*p != 0xE8) continue;
        uint32_t tgt = (uint32_t)(uintptr_t)p + 5 + *(int32_t *)(p + 1);
        if (tgt != va) continue;
        *(int32_t *)(p + 1) = (int32_t)((uint32_t)(uintptr_t)hook - ((uint32_t)(uintptr_t)p + 5));
        n++;
    }
    return n;
}

/* ---- fixed-address stacks ----
 * Retail stores stack addresses in globals (CRT __NLG_Notify writes EBP to
 * 0x602374) and the OS places thread stacks differently per run, so retail runs
 * on stacks at fixed VAs: main 0x58000000..0x59000000, the (serialized, DEFER)
 * loader workers share 0x59000000..0x59800000. The bottom 64 KB of each stays
 * uncommitted (overflow faults instead of corrupting). TEB StackBase/StackLimit
 * are set because SEH dispatch rejects registration records outside them. */
#define MAIN_STACK_LO 0x58000000u
#define MAIN_STACK_HI 0x59000000u
#define WORK_STACK_LO 0x59000000u
#define WORK_STACK_HI 0x59800000u
#define STACK_GUARD   0x10000u
static void stacks_init(void)
{
    if (VirtualAlloc((void *)(uintptr_t)MAIN_STACK_LO, WORK_STACK_HI - MAIN_STACK_LO, MEM_RESERVE, PAGE_READWRITE) != (void *)(uintptr_t)MAIN_STACK_LO)
        rh_fatal("cannot reserve the fixed stacks at %08x (err %lu)", MAIN_STACK_LO, GetLastError());
    if (!VirtualAlloc((void *)(uintptr_t)(MAIN_STACK_LO + STACK_GUARD), MAIN_STACK_HI - MAIN_STACK_LO - STACK_GUARD, MEM_COMMIT, PAGE_READWRITE) ||
        !VirtualAlloc((void *)(uintptr_t)(WORK_STACK_LO + STACK_GUARD), WORK_STACK_HI - WORK_STACK_LO - STACK_GUARD, MEM_COMMIT, PAGE_READWRITE))
        rh_fatal("cannot commit the fixed stacks (err %lu)", GetLastError());
}
/* call cdecl fn(arg) with ESP = top, TEB stack bounds = [lo,top), fresh SEH chain */
static uint32_t __attribute__((noinline)) call_on_stack(void *fn, void *arg, uint32_t lo, uint32_t top)
{
    NT_TIB *tib = (NT_TIB *)NtCurrentTeb();
    void *ob = tib->StackBase, *ol = tib->StackLimit; struct _EXCEPTION_REGISTRATION_RECORD *oe = tib->ExceptionList;
    tib->StackBase = (void *)(uintptr_t)top; tib->StackLimit = (void *)(uintptr_t)(lo + STACK_GUARD);
    tib->ExceptionList = (void *)(uintptr_t)0xffffffffu;
    uint32_t r;
    __asm__ volatile(
        "movl %%esp, %%esi\n\t"
        "movl %3, %%esp\n\t"
        "pushl %2\n\t"
        "call *%1\n\t"
        "movl %%esi, %%esp\n\t"
        : "=a"(r) : "r"(fn), "r"(arg), "r"(top - 64) : "esi", "ecx", "edx", "memory", "cc");
    tib->StackBase = ob; tib->StackLimit = ol; tib->ExceptionList = oe;
    return r;
}

/* ---- threads: deferred loader workers ---- */
static void ww_arm_thread(void);
static struct { HANDLE h; uint32_t fn, frame; } g_def[32]; static int g_ndef;
static volatile int g_in_defer;   /* run_deferred is resolving workers (boundary before tick g_frame+1) */
typedef struct { LPTHREAD_START_ROUTINE fn; LPVOID arg; } thr_wrap_t;
static DWORD WINAPI thread_wrapper(LPVOID p)
{
    thr_wrap_t w = *(thr_wrap_t *)p; free(p);
    ww_arm_thread();
    /* retail thread procs end in a plain `ret` (cdecl). DEFER serializes workers,
     * so they can share one fixed stack; without DEFER they keep OS stacks. */
    DWORD r = O.no_defer ? ((DWORD (__cdecl *)(LPVOID))w.fn)(w.arg)
                         : call_on_stack((void *)w.fn, w.arg, WORK_STACK_LO, WORK_STACK_HI);
    InterlockedDecrement(&g_live_threads);
    return r;
}
static HANDLE WINAPI my_CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T st, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD fl, LPDWORD tid)
{
    InterlockedIncrement(&g_threads_created);
    thr_wrap_t *w = malloc(sizeof *w); w->fn = fn; w->arg = arg;
    InterlockedIncrement(&g_live_threads);
    if (O.no_defer) return CreateThread(sa, st, thread_wrapper, w, fl, tid);
    if (g_ndef >= 32) rh_fatal("too many deferred threads");
    HANDLE h = CreateThread(sa, st, thread_wrapper, w, fl | CREATE_SUSPENDED, tid);
    if (tid) *tid = 0x1000 + (DWORD)g_threads_created;     /* deterministic id seen by the game */
    HANDLE dup; DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS);
    g_def[g_ndef].h = dup; g_def[g_ndef].fn = (uint32_t)(uintptr_t)fn; g_def[g_ndef].frame = g_frame; g_ndef++;
    return h;
}
static void run_deferred(void)
{
    g_in_defer = 1;
    for (int i = 0; i < g_ndef; i++) {
        ResumeThread(g_def[i].h);
        DWORD r = WaitForSingleObject(g_def[i].h, 120000);
        if (r != WAIT_OBJECT_0) rh_fatal("deferred worker %08x (created f%u) did not finish (wait=%lu)", g_def[i].fn, g_def[i].frame, r);
        if (O.log_anchors) rh_log("worker %08x created f%u done f%u\n", g_def[i].fn, g_def[i].frame, g_frame);
        CloseHandle(g_def[i].h);
    }
    g_ndef = 0;
    g_in_defer = 0;
}

/* ---- virtual time ---- */
static DWORD v_ms(void) { return 1000000u + g_frame * 17u; }
static DWORD WINAPI my_timeGetTime(void) { return v_ms(); }
static DWORD WINAPI my_GetTickCount(void) { return v_ms(); }
static BOOL WINAPI my_QPC(LARGE_INTEGER *p) { p->QuadPart = (LONGLONG)v_ms() * 1000; return TRUE; }
static BOOL WINAPI my_QPF(LARGE_INTEGER *p) { p->QuadPart = 1000000; return TRUE; }
static void WINAPI my_GetLocalTime(SYSTEMTIME *t)
{ memset(t, 0, sizeof *t); t->wYear = 2010; t->wMonth = 1; t->wDay = 1; t->wHour = 12; t->wSecond = (WORD)((v_ms() / 1000) % 60); t->wMinute = (WORD)((v_ms() / 60000) % 60); }
static void WINAPI my_GetSystemTime(SYSTEMTIME *t) { my_GetLocalTime(t); }
static DWORD WINAPI my_GetTimeZoneInformation(TIME_ZONE_INFORMATION *z) { memset(z, 0, sizeof *z); return TIME_ZONE_ID_UNKNOWN; }

/* ---- process identity the CRT copies into retail memory at startup ----
 * The real values differ per launch (our own --run path is in the command line;
 * the runner vs an interactive shell have different environments and std
 * handles) and the CRT stores them in its heap/.data, so they must be fixed. */
static char g_cmdline[MAX_PATH + 8];
static LPSTR WINAPI my_GetCommandLineA(void) { return g_cmdline; }
static char g_envA[] = "SystemRoot=C:\\Windows\0\0";
static WCHAR g_envW[] = L"SystemRoot=C:\\Windows\0\0";
static LPCH WINAPI my_GetEnvironmentStrings(void) { return g_envA; }
static LPWCH WINAPI my_GetEnvironmentStringsW(void) { return g_envW; }
static BOOL WINAPI my_FreeEnvironmentStringsA(LPCH p) { (void)p; return TRUE; }
static BOOL WINAPI my_FreeEnvironmentStringsW(LPWCH p) { (void)p; return TRUE; }
static VOID WINAPI my_GetStartupInfoA(LPSTARTUPINFOA si) { memset(si, 0, sizeof *si); si->cb = sizeof *si; si->wShowWindow = SW_SHOWNORMAL; }
static HANDLE WINAPI my_GetStdHandle(DWORD n) { (void)n; return INVALID_HANDLE_VALUE; }

/* ---- --quiet: batch runs stay off the user's desktop ----
 * The window must exist (D3D8 windowed device) but is placed off-screen, never
 * activated and has no taskbar button. Sim state does not depend on placement:
 * retail reads its window rect only on WM_DESTROY (rhost exits before that). */
typedef HWND (WINAPI *cwx_t)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static HWND WINAPI my_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR name, DWORD st, int x, int y, int w, int h, HWND p, HMENU m, HINSTANCE i, LPVOID lp)
{
    (void)x; (void)y;
    /* --headless: a message-only window. It needs no desktop and no display driver (wine without
     * an X server refuses any other window), still has retail's WndProc and message queue (the
     * ESC key posts), and is the same on every host. */
    if (O.headless && !p) p = HWND_MESSAGE;
    HWND hw = CreateWindowExA(ex | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, cls, name, st, -8000, -8000, w, h, p, m, i, lp);
    if (!hw) rh_log("window: CreateWindowExA failed (err %lu)\n", GetLastError());
    return hw;
}
static BOOL WINAPI my_ShowWindow(HWND h, int cmd) { (void)cmd; return ShowWindow(h, SW_SHOWNOACTIVATE); }
static BOOL WINAPI my_SetWindowPlacement(HWND h, const WINDOWPLACEMENT *wp)
{
    WINDOWPLACEMENT q = *wp; OffsetRect(&q.rcNormalPosition, -8000 - q.rcNormalPosition.left, -8000 - q.rcNormalPosition.top);
    q.showCmd = SW_SHOWNOACTIVATE; return SetWindowPlacement(h, &q);
}

/* Retail's main loop ticks only while DAT_073dfca0 != 0, else WaitMessage().
 * WM_ACTIVATE sets the gate to !minimized, so a window that is never activated
 * (--quiet) would park forever. Deterministic runs never pause: raise the gate
 * and return. (--record keeps the real behaviour.) */
static BOOL WINAPI my_WaitMessage(void)
{
    if (O.record && !O.quiet && !rh_play_preamble_active()) return WaitMessage();   /* human play: real pausing */
    G32(DAT_TICKGATE) = 1; return TRUE;
}

/* FUN_0040110f/0040112a (from the WndProc, 47b6cf/47b6de): EnumWindows saves the
 * WINDOWPLACEMENT of every visible titled HOST window except Progman into
 * 0x603dc0[100] (count DAT_00605080) and restores them later — host desktop state
 * (z-order!) leaking into retail memory (day2-shop record vs replay: two entries
 * swapped). Hermetic: enumerate nothing; no game logic reads the table. */
static BOOL WINAPI my_EnumWindows(WNDENUMPROC cb, LPARAM lp) { (void)cb; (void)lp; return TRUE; }

/* ---- module identity ---- */
static HMODULE WINAPI my_GetModuleHandleA(LPCSTR n) { return n ? GetModuleHandleA(n) : (HMODULE)0x400000; }
static DWORD WINAPI my_GetModuleFileNameA(HMODULE h, LPSTR buf, DWORD n)
{
    if (!h || h == (HMODULE)0x400000) { snprintf(buf, n, "%s\\recettear.exe", g_gamedir_abs); return (DWORD)strlen(buf); }
    return GetModuleFileNameA(h, buf, n);
}

/* ---- coverage: one-shot INT3 at listed entries ---- */
static uint32_t *g_cov_va; static uint8_t *g_cov_orig; static uint32_t *g_cov_hit; static int g_cov_n;
static int cov_find(uint32_t va)
{ int lo = 0, hi = g_cov_n - 1; while (lo <= hi) { int m = (lo + hi) / 2; if (g_cov_va[m] == va) return m; if (g_cov_va[m] < va) lo = m + 1; else hi = m - 1; } return -1; }
static LONG CALLBACK cov_veh(EXCEPTION_POINTERS *e)
{
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_BREAKPOINT) return EXCEPTION_CONTINUE_SEARCH;
    uint32_t a = (uint32_t)(uintptr_t)e->ExceptionRecord->ExceptionAddress;
    int i = cov_find(a);
    if (i < 0) return EXCEPTION_CONTINUE_SEARCH;
    *(volatile uint8_t *)(uintptr_t)a = g_cov_orig[i];
    if (!g_cov_hit[i]) g_cov_hit[i] = g_frame + 1;
    e->ContextRecord->Eip = a;
    return EXCEPTION_CONTINUE_EXECUTION;
}
static int cmpu(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
static void cov_install(void)
{
    FILE *f = fopen(O.coverage, "r"); if (!f) rh_fatal("cannot read %s", O.coverage);
    unsigned v; int cap = 4096; g_cov_va = malloc(cap * 4);
    while (fscanf(f, "%x", &v) == 1) { if (g_cov_n == cap) { cap *= 2; g_cov_va = realloc(g_cov_va, cap * 4); } g_cov_va[g_cov_n++] = v; }
    fclose(f);
    qsort(g_cov_va, g_cov_n, 4, cmpu);
    g_cov_orig = malloc(g_cov_n); g_cov_hit = calloc(g_cov_n, 4);
    AddVectoredExceptionHandler(1, cov_veh);
    for (int i = 0; i < g_cov_n; i++) { g_cov_orig[i] = *(uint8_t *)(uintptr_t)g_cov_va[i]; *(uint8_t *)(uintptr_t)g_cov_va[i] = 0xCC; }
    rh_log("coverage: %d entries armed\n", g_cov_n);
}
static void cov_dump(void)
{
    if (!g_cov_n) return;
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\coverage.txt", O.rundir);
    FILE *f = fopen(p, "w"); if (!f) return;
    int hits = 0;
    for (int i = 0; i < g_cov_n; i++) if (g_cov_hit[i]) { fprintf(f, "%08x %u\n", g_cov_va[i], g_cov_hit[i] - 1); hits++; }
    fclose(f);
    rh_log("coverage: %d/%d hit\n", hits, g_cov_n);
}

/* ---- --watch-write: x86 debug-register write traps that name a global's writers ---- */
static uint32_t g_ww_va[4]; static int g_ww_n; static int g_ww_exec[4]; static uint32_t g_ww_from, g_ww_to = 0xffffffffu;
static FILE *g_ww_log; static long g_ww_lines;
static int ww_stack_ok(uint32_t p)
{
    MEMORY_BASIC_INFORMATION mi;
    return p >= 0x10000 && (p & 3) == 0 && VirtualQuery((void *)(uintptr_t)p, &mi, sizeof mi) &&
           mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD));
}
static LONG CALLBACK ww_veh(EXCEPTION_POINTERS *e)
{
    CONTEXT *c = e->ContextRecord;
    const DWORD code = e->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    const DWORD dr6 = c->Dr6;
    if (!(dr6 & 0xf)) return EXCEPTION_CONTINUE_SEARCH;
    for (int i = 0; i < g_ww_n; i++) {
        if (!(dr6 & (1u << i))) continue;
        if (g_frame < g_ww_from || g_frame > g_ww_to || !g_ww_log) continue;
        char st[160]; size_t so = 0;
        uint32_t bp = c->Ebp;
        for (int k = 0; k < 4 && ww_stack_ok(bp) && ww_stack_ok(bp + 4); k++) {
            so += snprintf(st + so, sizeof st - so, " %08x", *(uint32_t *)(uintptr_t)(bp + 4));
            bp = *(uint32_t *)(uintptr_t)bp;
        }
        if (g_ww_exec[i]) {
            /* at a function entry [esp] = return address, [esp+4] / [esp+8] = the first stack args; s1 = arg 1
             * read as text when it points at printable bytes (a path / name argument) */
            uint32_t ra = 0, a1 = 0, a2 = 0; char s1[80] = "";
            if (ww_stack_ok(c->Esp) && ww_stack_ok(c->Esp + 8)) {
                ra = *(uint32_t *)(uintptr_t)c->Esp;
                a1 = *(uint32_t *)(uintptr_t)(c->Esp + 4);
                a2 = *(uint32_t *)(uintptr_t)(c->Esp + 8);
                if (ww_stack_ok(a1 & ~3u) && ww_stack_ok((a1 + 64) & ~3u)) {
                    const unsigned char *q = (const unsigned char *)(uintptr_t)a1;
                    int n = 0;
                    while (n < 63 && q[n] >= 0x20 && q[n] < 0x7f && q[n] != '"') n++;
                    if (n >= 3 && q[n] == 0) snprintf(s1, sizeof s1, " s1=\"%.*s\"", n, (const char *)q);
                }
            }
            fprintf(g_ww_log, "wx f%u %08x eax=%08x ecx=%08x edx=%08x esi=%08x edi=%08x ra=%08x a1=%08x a2=%08x%s%s%s\n",
                    g_frame, g_ww_va[i], (uint32_t)c->Eax, (uint32_t)c->Ecx, (uint32_t)c->Edx, (uint32_t)c->Esi,
                    (uint32_t)c->Edi, ra, a1, a2, s1, so ? " <" : "", st);
        }
        else
            fprintf(g_ww_log, "ww f%u %08x=%08x eip=%08x%s%s\n", g_frame, g_ww_va[i],
                    *(volatile uint32_t *)(uintptr_t)g_ww_va[i], (uint32_t)c->Eip, so ? " <" : "", st);
        if (++g_ww_lines % 256 == 0) fflush(g_ww_log);
    }
    c->Dr6 = 0;
    c->ContextFlags |= CONTEXT_DEBUG_REGISTERS;
    c->EFlags |= 0x10000;   /* RF: an execute trap is a fault — don't re-fire on the same instruction */
    return EXCEPTION_CONTINUE_EXECUTION;
}
/* debug registers can't be set on the running thread: a helper thread suspends
 * it, writes Dr0..3 / Dr7 with SetThreadContext and resumes it */
static DWORD WINAPI ww_arm_helper(LPVOID p)
{
    HANDLE t = (HANDLE)p;
    if (SuspendThread(t) == (DWORD)-1) return 1;
    CONTEXT c; memset(&c, 0, sizeof c);
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    DWORD ok = GetThreadContext(t, &c);
    DWORD dr7 = 0;
    for (int i = 0; i < g_ww_n; i++)   /* L_i; write: R/W 01 LEN 11 (dword); exec: R/W 00 LEN 00 */
        dr7 |= (1u << (2 * i)) | ((g_ww_exec[i] ? 0u : 0xdu) << (16 + 4 * i));
    c.Dr0 = g_ww_va[0]; c.Dr1 = g_ww_va[1]; c.Dr2 = g_ww_va[2]; c.Dr3 = g_ww_va[3];
    c.Dr6 = 0; c.Dr7 = dr7;
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (ok) ok = SetThreadContext(t, &c);
    ResumeThread(t);
    return ok ? 0 : 2;
}
static void ww_arm_thread(void)
{
    if (!g_ww_n) return;
    HANDLE self;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self, 0, FALSE, DUPLICATE_SAME_ACCESS);
    HANDLE h = CreateThread(NULL, 0, ww_arm_helper, self, 0, NULL);
    WaitForSingleObject(h, INFINITE);
    DWORD rc = 1; GetExitCodeThread(h, &rc);
    CloseHandle(h); CloseHandle(self);
    if (rc) rh_log("watch-write: arming thread %lu failed (%lu)\n", GetCurrentThreadId(), rc);
}
static void ww_install(void)
{
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\watchwrite.log", O.rundir);
    g_ww_log = fopen(p, "w");
    AddVectoredExceptionHandler(1, ww_veh);
    ww_arm_thread();
    rh_log("watch-write: %d VA(s) armed, frames %u..%u\n", g_ww_n, g_ww_from, g_ww_to);
}

/* ---- --profile: EIP samples of the main thread (a helper suspends it ~every ms) ----
 * <rundir>\\profile.txt: "<eip> <count>" per sampled address (frames FROM.. only);
 * tools/rhost/rhost.py profile buckets them into retail functions. */
static HANDLE g_prof_main; static volatile int g_prof_stop; static uint32_t g_prof_from;
static struct { uint32_t eip, n; } *g_prof; static uint32_t g_prof_cap = 1u << 16, g_prof_total;
static DWORD WINAPI prof_thread(LPVOID p)
{
    (void)p;
    while (!g_prof_stop) {
        Sleep(1);
        if (g_frame < g_prof_from) continue;
        if (SuspendThread(g_prof_main) == (DWORD)-1) continue;
        CONTEXT c; c.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(g_prof_main, &c)) {
            uint32_t e = (uint32_t)c.Eip, h = (e * 2654435761u) >> 16;
            for (uint32_t k = 0; k < g_prof_cap; k++) {
                uint32_t i = (h + k) & (g_prof_cap - 1);
                if (!g_prof[i].n || g_prof[i].eip == e) { g_prof[i].eip = e; g_prof[i].n++; break; }
            }
            g_prof_total++;
        }
        ResumeThread(g_prof_main);
    }
    return 0;
}
static void prof_install(void)
{
    g_prof = calloc(g_prof_cap, sizeof *g_prof);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_prof_main, 0, FALSE, DUPLICATE_SAME_ACCESS);
    CloseHandle(CreateThread(NULL, 0, prof_thread, NULL, 0, NULL));
}
static void prof_dump(void)
{
    if (!g_prof) return;
    g_prof_stop = 1; Sleep(5);
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\profile.txt", O.rundir);
    FILE *f = fopen(p, "w"); if (!f) return;
    for (uint32_t i = 0; i < g_prof_cap; i++) if (g_prof[i].n) fprintf(f, "%08x %u\n", g_prof[i].eip, g_prof[i].n);
    fclose(f);
    rh_log("profile: %u samples from f%u -> profile.txt\n", g_prof_total, g_prof_from);
}

/* ---- D3D8 stream recording via the v3 proxy (loaded in-process) ---- */
typedef void (WINAPI *arm_fn)(unsigned, unsigned);
typedef unsigned (WINAPI *pc_fn)(void);
static arm_fn g_arm; static pc_fn g_present_count;
static void d3d_proxy_install(void)
{
    char dst[MAX_PATH], cfg[MAX_PATH], out[MAX_PATH];
    snprintf(dst, sizeof dst, "%s\\v3proxy_d3d8.dll", O.rundir);
    snprintf(cfg, sizeof cfg, "%s\\v3proxy.cfg", O.rundir);
    snprintf(out, sizeof out, "%s\\v3", O.rundir);
    CreateDirectoryA(out, NULL);
    if (!CopyFileA(O.d3d_proxy, dst, FALSE)) rh_fatal("copy %s failed", O.d3d_proxy);
    FILE *f = fopen(cfg, "w"); if (!f) rh_fatal("write %s", cfg);
    fprintf(f, "out=%s\narmwait=1\n", out); fclose(f);
    HMODULE m = LoadLibraryA(dst);
    if (!m) rh_fatal("LoadLibrary %s failed (%lu)", dst, GetLastError());
    void *create = (void *)GetProcAddress(m, "Direct3DCreate8");
    g_arm = (arm_fn)(void *)GetProcAddress(m, "OrV3ArmWindowAt");
    g_present_count = (pc_fn)(void *)GetProcAddress(m, "OrV3PresentCount");
    if (!create || !g_arm || !g_present_count) rh_fatal("proxy lacks Direct3DCreate8/OrV3ArmWindowAt/OrV3PresentCount");
    iat_override("Direct3DCreate8", create);
    rh_log("d3d: v3 proxy %s, capture %s\n", dst, O.has_cap ? "armed by frame" : "none");
}

/* ---- --log-sbh: trace the MSVC6 CRT small-block heap (diagnostic) ---- */
static FILE *g_sbh; static long g_sbh_n;
static DWORD g_main_tid;
static void sbh_stack(char *b, size_t n)
{
    uint32_t *sp; __asm__ volatile("mov %%esp, %0" : "=r"(sp));
    int k = 0; size_t o = 0; b[0] = 0;
    for (int i = 0; i < 256 && k < 5; i++)
        if (sp[i] >= RT_TEXT_LO && sp[i] < RT_TEXT_LO + RT_TEXT_SZ) { o += snprintf(b + o, n - o, "%s%x", k ? "," : "", sp[i]); k++; }
}
static void * __cdecl my_sbh_alloc(int n)
{
    void *r = ((void *(__cdecl *)(int))0x5085ca)(n);
    char st[96]; sbh_stack(st, sizeof st);
    fprintf(g_sbh, "A %ld f%u %s n=%d -> %p [%s]\n", g_sbh_n++, g_frame, GetCurrentThreadId() == g_main_tid ? "main" : "other", n, r, st);
    return r;
}
static void __cdecl my_sbh_free(void *hdr, void *p)
{
    char st[96]; sbh_stack(st, sizeof st);
    fprintf(g_sbh, "F %ld f%u %s %p [%s]\n", g_sbh_n++, g_frame, GetCurrentThreadId() == g_main_tid ? "main" : "other", p, st);
    ((void (__cdecl *)(void *, void *))0x50829f)(hdr, p);
}

/* ---- --log-rand FROM:TO: every retail rand() call in a frame window (diagnostic) ---- */
static uint32_t g_lr_from = 1, g_lr_to = 0;
/* the call site exactly (this hook's return address), then the text addresses
 * scanned from just above its return slot: stale slots below the caller's
 * frame no longer lead the list */
static void __attribute__((noinline)) logrand_stack(char *b, size_t n, uint32_t ra, const uint32_t *above)
{
    size_t o = (size_t)snprintf(b, n, "%x", ra);
    const uint32_t *top = (const uint32_t *)((NT_TIB *)NtCurrentTeb())->StackBase;   /* never past the stack */
    for (int i = 0, k = 1; i < 256 && k < 5 && above + i < top; i++)
        if (above[i] >= RT_TEXT_LO && above[i] < RT_TEXT_LO + RT_TEXT_SZ) { o += snprintf(b + o, n - o, ",%x", above[i]); k++; }
}
static uint32_t __cdecl logrand(void)
{
    uint32_t s0 = G32(DAT_RNG);
    uint32_t r = ((uint32_t (__cdecl *)(void))VA_RAND)();
    if (g_frame >= g_lr_from && g_frame <= g_lr_to) {
        char st[96];
        logrand_stack(st, sizeof st, (uint32_t)(uintptr_t)__builtin_return_address(0),
                      (const uint32_t *)__builtin_frame_address(0) + 2);
        /* " worker": drawn by a deferred loader at the boundary BEFORE tick g_frame+1
         * (the port labels such draws with that upcoming tick) */
        rh_log("rand f%u seed %08x -> %08x [%s]%s\n", g_frame, s0, G32(DAT_RNG), st, g_in_defer ? " worker" : "");
    }
    return r;
}

/* ---- the three engine hooks ---- */
static uint32_t __cdecl hook_clock(void) { return g_vclock; }

static uint16_t g_mask;
static void __cdecl hook_input(void)
{
    if (rh_play_preamble_active()) {                 /* the title drive (--preamble): scripted, recorded */
        g_mask = rh_play_preamble_mask();
        G16(DAT_MASK) = g_mask;
        G16(DAT_MASK + 42) = 0;
        G32(DAT_TICKGATE) = 1;
        rh_trace_record(g_frame, g_mask);
        return;
    }
    if (O.record) {                                  /* human play: real devices */
        ((void (__cdecl *)(void))VA_INPUT)();
        g_mask = G16(DAT_MASK);
        rh_trace_record(g_frame, g_mask);
        return;
    }
    int have;
    uint16_t m = O.live ? rh_live_mask(g_frame, &have) : rh_trace_mask(g_frame, &have);
    g_mask = have ? m : 0;
    G16(DAT_MASK) = g_mask;
    G16(DAT_MASK + 42) = 0;                          /* player-2 slot: never real devices */
    G32(DAT_TICKGATE) = 1;                           /* never park in WaitMessage */
}

static void finish(const char *why);
void rh_finish(const char *why) { finish(why); }
static LARGE_INTEGER g_t0, g_qf;
/* realtime pacing runs from g_rt_t0 / tick g_rt_f0: process start, or the --preamble's handover */
static LARGE_INTEGER g_rt_t0; static uint32_t g_rt_f0; static int g_rt_on;
void rh_play_handover(void)
{
    g_rt_on = 1; g_rt_f0 = g_frame; QueryPerformanceCounter(&g_rt_t0);
    /* the relaunched window should take the keyboard (DInput is DISCL_FOREGROUND); Windows may refuse */
    HWND h = (HWND)(uintptr_t)G32(0x73dfc7cu);   /* the game HWND */
    if (O.record && !O.quiet && h && GetForegroundWindow() != h) SetForegroundWindow(h);
    rh_log_flush();
}
static int is_dump_frame(uint32_t f) { for (int i = 0; i < O.n_dump; i++) if (O.dump_at[i] == f) return 1; return 0; }
static void dump_now(const char *tag)
{
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\state_%s.rhs", O.rundir, tag);
    rh_state_dump(p);
}

/* ---- the tick hook: host work on its own stack, retail's tick at its native stack depth ----
 * Retail's main loop calls VA_TICK from one site; that call lands in hook_tick_entry. Host
 * code never runs on the game stack:
 *   - retail's tick runs with ESP exactly where the unhooked call would put it, so stack
 *     addresses that end up in retail globals (CRT __NLG_Notify) do not depend on rhost's
 *     own frames;
 *   - a savestate restore can rewrite the game stack [g_gesp, top) while it executes.
 * host_main() is a coroutine on the host stack: rh_step() = one whole tick, from one tick
 * boundary to the next (tick on the game stack → post-tick work → yield to retail's
 * message pump → resumed by the next call of the site → boundary work). */
#define HOST_STACK_SZ 0x200000u
uint32_t g_gesp, g_gret, g_gregs[4], g_gseh, g_tick_ret;   /* retail's side of the switch (saved in savestates) */
uint32_t g_hesp;                                           /* the host coroutine's stack pointer */
static uint32_t g_hstack_lo, g_hstack_hi, g_hseh = 0xffffffffu;
void rh_game_stack(uint32_t *lo, uint32_t *n) { *lo = g_gesp; *n = MAIN_STACK_HI - g_gesp; }
static void tib_set(uint32_t lo, uint32_t hi, uint32_t *save_seh, uint32_t seh)
{
    NT_TIB *tib = (NT_TIB *)NtCurrentTeb();
    *save_seh = (uint32_t)(uintptr_t)tib->ExceptionList;
    tib->StackBase = (void *)(uintptr_t)hi; tib->StackLimit = (void *)(uintptr_t)lo;
    tib->ExceptionList = (void *)(uintptr_t)seh;
}
#define TIB_GAME() tib_set(MAIN_STACK_LO + STACK_GUARD, MAIN_STACK_HI, &g_hseh, g_gseh)
#define TIB_HOST() tib_set(g_hstack_lo, g_hstack_hi, &g_gseh, g_hseh)
__attribute__((naked)) static void hook_tick_entry(void)
{
    __asm__("popl _g_gret\n\t"                         /* retail's return address; ESP = the call site's own */
            "movl %ebx, _g_gregs\n\t movl %esi, _g_gregs+4\n\t movl %edi, _g_gregs+8\n\t movl %ebp, _g_gregs+12\n\t"
            "movl %esp, _g_gesp\n\t"
            "movl _g_hesp, %esp\n\t"
            "popl %ebp\n\t popl %edi\n\t popl %esi\n\t popl %ebx\n\t"
            "ret");                                     /* into host_main (first time) / out of rh_yield */
}
__attribute__((naked)) static void rh_yield(void)      /* host → back into retail's main loop */
{
    __asm__("pushl %ebx\n\t pushl %esi\n\t pushl %edi\n\t pushl %ebp\n\t"
            "movl %esp, _g_hesp\n\t"
            "movl _g_gesp, %esp\n\t"
            "movl _g_gregs, %ebx\n\t movl _g_gregs+4, %esi\n\t movl _g_gregs+8, %edi\n\t movl _g_gregs+12, %ebp\n\t"
            "movl _g_tick_ret, %eax\n\t"
            "jmp *_g_gret");
}
__attribute__((naked)) static void rh_call_tick(void)  /* host → retail's tick on the game stack → host */
{
    __asm__("pushl %ebx\n\t pushl %esi\n\t pushl %edi\n\t pushl %ebp\n\t"
            "movl %esp, _g_hesp\n\t"
            "movl _g_gesp, %esp\n\t"
            "movl _g_gregs, %ebx\n\t movl _g_gregs+4, %esi\n\t movl _g_gregs+8, %edi\n\t movl _g_gregs+12, %ebp\n\t"
            "movl $0x47be92, %eax\n\t"
            "call *%eax\n\t"
            "movl %eax, _g_tick_ret\n\t"
            "movl _g_hesp, %esp\n\t"
            "popl %ebp\n\t popl %edi\n\t popl %esi\n\t popl %ebx\n\t"
            "ret");
}

/* --tick-hash: after each tick F (at the boundary, before the deferred workers that count in F+1) a
 * `th F [i:HASH ..]` line with the blocks whose FNV-1a (over dwords) changed — the golden's per-tick
 * state check (src/rng_golden.h; the port hashes its retail-layout mirrors the same way) */
static uint32_t rh_block_hash(uint32_t va, uint32_t len)
{
    uint32_t h = 2166136261u;
    for (uint32_t o = 0; o + 4 <= len; o += 4) { h ^= G32(va + o); h *= 16777619u; }
    return h;
}
/* the scalars block is sampled right after the tick (rh_step, the `post` point), before retail's message pump:
 * a WndProc key (ESC → the pause ramp, the skip prompt) belongs to the next tick, as in the port */
static uint32_t g_th_scal_hash;
static void tick_hash_scalars(void)
{
    uint32_t h = 2166136261u;
    for (int k = 0; k < O.n_th_scal; k++) { h ^= G32(O.th_scal[k]); h *= 16777619u; }
    g_th_scal_hash = h;
}
static void tick_hash_log(void)
{
    static uint32_t last[RH_MAX_TH + 1]; static int have;
    if ((!O.n_th && !O.n_th_scal) || g_frame == 0) return;
    char b[(RH_MAX_TH + 1) * 16 + 32]; size_t o = snprintf(b, sizeof b, "th %u", g_frame);
    for (int i = 0; i < O.n_th; i++) {
        uint32_t h = rh_block_hash(O.th_va[i], O.th_len[i]);
        if (!have || h != last[i]) { o += snprintf(b + o, sizeof b - o, " %d:%08x", i, h); last[i] = h; }
    }
    if (O.n_th_scal) {   /* the scalars block (index n_th): scattered dwords, FNV-1a in list order */
        uint32_t h = g_th_scal_hash;
        if (!have || h != last[O.n_th]) { o += snprintf(b + o, sizeof b - o, " %d:%08x", O.n_th, h); last[O.n_th] = h; }
    }
    have = 1;
    rh_log("%s\n", b);
}

/* everything due at the boundary before tick g_frame+1 */
static void boundary(void)
{
    tick_hash_log();
    if (g_frame == 0 && O.has_seed) G32(DAT_RNG) = O.seed;
    g_vclock += 17;
    if (g_ndef) run_deferred();
    if (is_dump_frame(g_frame)) { char t[32]; snprintf(t, sizeof t, "f%06u", g_frame); dump_now(t); }
    if (O.log_every && g_frame % O.log_every == 0) {
        uint16_t cw; __asm__ volatile("fnstcw %0" : "=m"(cw));
        char wb[RH_MAX_WATCH * 24] = ""; size_t wo = 0;
        for (int i = 0; i < O.n_watch && wo < sizeof wb; i++) wo += snprintf(wb + wo, sizeof wb - wo, " %x=%d", O.watch[i], (int)G32(O.watch[i]));
        rh_log("frame %u scene=%d rng=%08x mask=%04x cw=%04x thr=%ld/%ld player=(%.2f,%.2f,%.2f)%s\n", g_frame,
               (int)G32(DAT_SCENE), G32(DAT_RNG), g_mask, cw, g_live_threads, g_threads_created,
               GF(DAT_PLAYER_POS), GF(DAT_PLAYER_POS + 4), GF(DAT_PLAYER_POS + 8), wb);
    }
    if (g_frame == 1 && O.d3d_probe) rh_d3dprobe_device();
    if (!O.headless) {
        if (g_frame == 1 && (O.n_shot || O.shot_every)) rh_shot_warm();
        if (rh_shot_on_present()) {   /* wine: arm tick F-1's Present for the shot of F */
            for (int i = 0; i < O.n_shot; i++)
                if (O.shot_at[i] != 0xffffffffu && O.shot_at[i] == g_frame + 1) { char t[32]; snprintf(t, sizeof t, "f%06u", g_frame + 1); rh_shot_arm(t); }
            if (O.shot_every && (g_frame + 1) % O.shot_every == 0) { char t[32]; snprintf(t, sizeof t, "f%06u", g_frame + 1); rh_shot_arm(t); }
        } else {
            for (int i = 0; i < O.n_shot; i++)
                if (O.shot_at[i] == g_frame) { char t[32]; snprintf(t, sizeof t, "f%06u", g_frame); rh_shot(t); }
            if (O.shot_every && g_frame && g_frame % O.shot_every == 0) { char t[32]; snprintf(t, sizeof t, "f%06u", g_frame); rh_shot(t); }
        }
    }
    if (O.hash_every && g_frame % O.hash_every == 0) {
        rh_hash_t h; rh_state_hash(&h);
        rh_log("hash f%u full=%016llx sem=%016llx masked=%u dev=%016llx\n", g_frame, (unsigned long long)h.full, (unsigned long long)h.semantic, h.masked,
               (unsigned long long)rh_state_dev_hash());
    }
    if (O.has_cap && g_frame == O.cap_from && g_arm) {
        unsigned pc = g_present_count();
        g_arm(pc, O.cap_count);
        rh_log("d3d: armed present window [%u,%u) at frame %u\n", pc, pc + O.cap_count, g_frame);
    }
    rh_snap_selftest();                                     /* --snap-test (rh_live.c) */
    if (g_frame >= O.frames) finish("frames");
    if (rh_play_cut_pending()) finish(rh_play_cut_reason());   /* the same boundary as `--frames N`: replays match */
}
/* one whole tick: from the boundary before tick g_frame+1 to the boundary after it */
void rh_step(void)
{
    g_frame++;
    if (O.realtime && g_rt_on) {
        LARGE_INTEGER t; QueryPerformanceCounter(&t);
        double due = (g_frame - g_rt_f0) * (1000.0 / 60.0), now = (t.QuadPart - g_rt_t0.QuadPart) * 1000.0 / g_qf.QuadPart;
        if (due > now + 1) Sleep((DWORD)(due - now));
    }
    if (O.live) rh_text_begin();
    TIB_GAME(); rh_call_tick(); TIB_HOST();
    if (O.n_th_scal) tick_hash_scalars();
    rh_play_after_tick();
    if (O.n_watch && O.log_every && g_frame % O.log_every == 0) {
        /* the state the anchors see: after tick N, BEFORE the next boundary's
         * deferred workers (which clear e.g. a dialogue load's DAT_06a49960). */
        char wb[RH_MAX_WATCH * 24] = ""; size_t wo = 0;
        for (int i = 0; i < O.n_watch && wo < sizeof wb; i++) wo += snprintf(wb + wo, sizeof wb - wo, " %x=%d", O.watch[i], (int)G32(O.watch[i]));
        rh_log("post %u%s\n", g_frame, wb);
    }
    rh_trace_after_tick(g_frame);
    if (g_frame % 1000 == 0) rh_log_flush();          /* a long run's log stays readable while it runs */
    if (!O.live) {                                    /* a live session outlives the trace it started from */
        if (rh_trace_done(g_frame) && O.frames > g_frame) O.frames = g_frame;
        if (rh_trace_stalled(g_frame)) finish("stalled");
    }
    TIB_GAME(); rh_yield(); TIB_HOST();               /* retail pumps its messages; the next call of the site resumes here */
    boundary();
}
static void host_main(void)
{
    TIB_HOST();
    boundary();
    if (O.live) rh_live_main();                       /* serves commands; calls rh_step() itself; never returns */
    for (;;) rh_step();
}
static void host_stack_init(void)
{
    uint8_t *st = VirtualAlloc(NULL, HOST_STACK_SZ, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!st) rh_fatal("cannot allocate the host stack");
    g_hstack_lo = (uint32_t)(uintptr_t)st; g_hstack_hi = g_hstack_lo + HOST_STACK_SZ;
    uint32_t *sp = (uint32_t *)(uintptr_t)(g_hstack_hi - 64);
    *--sp = 0;                                        /* host_main's (never used) return address */
    *--sp = (uint32_t)(uintptr_t)host_main;           /* hook_tick_entry's first `ret` */
    sp -= 4;                                          /* ebx esi edi ebp */
    g_hesp = (uint32_t)(uintptr_t)sp;
    rh_snap_register("tick", &g_gret, sizeof g_gret); rh_snap_register("regs", g_gregs, sizeof g_gregs);
    rh_snap_register("seh", &g_gseh, sizeof g_gseh); rh_snap_register("tickret", &g_tick_ret, sizeof g_tick_ret);
    rh_snap_register("frame", (void *)&g_frame, sizeof g_frame); rh_snap_register("vclock", &g_vclock, sizeof g_vclock);
    rh_snap_register("mask", &g_mask, sizeof g_mask); rh_snap_register("threads", (void *)&g_threads_created, sizeof g_threads_created);
}

static void finish(const char *why)
{
    if (g_finished) return;
    g_finished = 1;
    rh_trace_finish();
    rh_play_finish(why);
    cov_dump();
    prof_dump();
    if (g_ww_log) { fflush(g_ww_log); rh_log("watch-write: %ld writes logged\n", g_ww_lines); }
    rh_hooks_report();
    rh_dev_report();
    if (is_dump_frame(0xffffffffu)) dump_now("end");
    for (int i = 0; i < O.n_shot; i++) if (O.shot_at[i] == 0xffffffffu) rh_shot("end");
    char hs[256]; rh_heap_stats(hs, sizeof hs);
    rh_log("%s\n", hs);
    if (O.log_ext) rh_state_ext_report();
    if (rh_snap_anchored()) { char ss[320]; rh_snap_stats(ss, sizeof ss); rh_log("%s\n", ss); }
    rh_hash_t h; rh_state_hash(&h);
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    char devs[40] = "";                               /* one rh_log call: the driver reads the RESULT line from stdout */
    if (O.headless) snprintf(devs, sizeof devs, " state_dev=%016llx", (unsigned long long)rh_state_dev_hash());
    rh_log("RESULT status=%s reason=%s frame=%u rng=%08x scene=%d state_full=%016llx state_sem=%016llx masked=%u state_bytes=%u wall_ms=%.0f threads=%ld %s%s%s%s%s\n",
           !strcmp(why, "stalled") ? "stalled" : "ok", why, g_frame, G32(DAT_RNG), (int)G32(DAT_SCENE), (unsigned long long)h.full, (unsigned long long)h.semantic,
           h.masked, h.bytes, (t.QuadPart - g_t0.QuadPart) * 1000.0 / g_qf.QuadPart, g_threads_created, rh_trace_status(),
           O.cut || O.preamble ? " " : "", O.cut || O.preamble ? rh_play_status() : "", devs, rh_snap_test_status());
    if (g_sbh) fclose(g_sbh);
    rh_log_flush();
    if (O.stall_ms) Sleep(O.stall_ms);
    if (g_logf) fclose(g_logf);
    ExitProcess(rh_play_cut_pending() ? (UINT)rh_play_cut_pending() : 0);   /* 10 cut-save / 11 cut-start (the session loop) */
}
static VOID WINAPI my_ExitProcess(UINT code)
{
    if (!g_finished) { rh_log("game: ExitProcess(%u) from %p (f%u)\n", code, __builtin_return_address(0), g_frame); finish("game-exit"); }
    ExitProcess(code);
}
static VOID WINAPI my_PostQuitMessage(int code)
{ rh_log("game: PostQuitMessage(%d) from %p (f%u)\n", code, __builtin_return_address(0), g_frame); PostQuitMessage(code); }
static int WINAPI my_MessageBoxA(HWND h, LPCSTR text, LPCSTR cap, UINT type)
{
    rh_log("game: MessageBoxA(\"%s\", \"%s\", %x) from %p (f%u)%s\n", cap ? cap : "", text ? text : "", type, __builtin_return_address(0), g_frame,
           O.record ? "" : " — answered without a dialog");
    rh_log_flush();
    if (O.record) return MessageBoxA(h, text, cap, type);
    return (type & 0xf) == MB_YESNO ? IDYES : IDOK;      /* a batch run never blocks on a dialog */
}

/* ---- --skip-fn VA[,VA]: drop pure-draw render functions (headless speed) ----
 * With no device behind it, a retail function that only reads game state and issues draws
 * does nothing a tick can observe. `--skip-fn` turns every call of such a function into a
 * no-op. Only for functions PROVEN invisible: `rhost.py skip-check VA [--mask LO:HI]` runs
 * every scenario with and without the skip and demands the same frame, RNG, save.dat and
 * game-state hash (state_sem) — bar the render scratch named by --mask-range, which both
 * runs leave out of the hash. FUN_00414ee2 (the overlay particle dispatcher, 48% of a house
 * tick) writes only the static quad it draws from, 0x76b750..0x76b7b0. */
static uint32_t g_skip[8]; static int g_nskip;
static void __cdecl skip_stub(void) {}

/* ---- CLI ---- */
static void usage(void)
{
    fprintf(stderr, "usage: rhost --exe RETAIL --game DIR --run DIR [--frames N] [--seed S|--no-seed] [--trace F|--masks F]\n"
                    "  [--flatten F] [--record F] [--realtime] [--dump-at F[,F|end]] [--hash-every N] [--log-every N]\n"
                    "  [--hook SPEC] [--coverage F] [--d3d-proxy DLL --cap FROM:COUNT] [--stall-ms N] [--tail N]\n"
                    "  [--no-vtime] [--no-defer] [--no-arena] [--no-overlay] [--log-anchors] [--log-files] [--log-heap]\n"
                    "  [--watch-write VA[,VA..] --watch-exec VA[,VA..] (<= 4 in all) [--ww-frames FROM:TO]]\n"
                    "  [--cut] [--preamble CODE[:BANK[:TOGGLE]]] [--turbo] [--tick-hash VA:LEN[,..]] [--tick-hash-vas VA[,..]]\n");
    ExitProcess(2);
}
static void parse(int argc, char **argv)
{
    O.seed = 19937; O.has_seed = 1; O.tail = 300; O.log_every = 100; O.frames = 0; O.stall_frames = 20000;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        #define ARG() (i + 1 < argc ? argv[++i] : (usage(), (char *)0))
        if (!strcmp(a, "--exe")) O.exe = ARG();
        else if (!strcmp(a, "--game")) O.gamedir = ARG();
        else if (!strcmp(a, "--run")) O.rundir = ARG();
        else if (!strcmp(a, "--frames")) O.frames = strtoul(ARG(), 0, 0);
        else if (!strcmp(a, "--seed")) { O.seed = strtoul(ARG(), 0, 0); O.has_seed = 1; }
        else if (!strcmp(a, "--no-seed")) O.has_seed = 0;
        else if (!strcmp(a, "--trace")) O.trace = ARG();
        else if (!strcmp(a, "--masks")) O.masks = ARG();
        else if (!strcmp(a, "--flatten")) O.flatten = ARG();
        else if (!strcmp(a, "--record")) { O.record = ARG(); O.realtime = 1; }
        else if (!strcmp(a, "--realtime")) O.realtime = 1;
        else if (!strcmp(a, "--cut")) O.cut = 1;
        else if (!strcmp(a, "--preamble")) O.preamble = ARG();
        else if (!strcmp(a, "--turbo")) O.turbo = 1;
        else if (!strcmp(a, "--d3d-probe")) O.d3d_probe = 1;
        else if (!strcmp(a, "--profile")) { O.profile = 1; g_prof_from = strtoul(ARG(), 0, 0); }
        else if (!strcmp(a, "--headless")) { O.headless = 1; O.quiet = 1; }
        else if (!strcmp(a, "--live")) { O.live = 1; O.live_port = (int)strtoul(ARG(), 0, 0); O.headless = 1; O.quiet = 1; }
        else if (!strcmp(a, "--live-idle")) O.live_idle = strtoul(ARG(), 0, 0);
        else if (!strcmp(a, "--mask-range")) {  /* LO:HI[,LO:HI]: dwords left out of state_sem (render scratch a --skip-fn function writes) */
            char b[256]; snprintf(b, sizeof b, "%s", ARG());
            for (char *t = strtok(b, ","); t; t = strtok(NULL, ",")) {
                unsigned lo, hi;
                if (sscanf(t, "%x:%x", &lo, &hi) != 2 || hi <= lo || hi - lo > 0x4000) usage();
                for (unsigned v = lo & ~3u; v < hi; v += 4) rh_state_volatile_add(v);
            }
        }
        else if (!strcmp(a, "--skip-fn")) {     /* retail functions (cdecl, plain `ret`) whose calls become no-ops: see skip_stub */
            char b[256]; snprintf(b, sizeof b, "%s", ARG());
            for (char *t = strtok(b, ","); t && g_nskip < 8; t = strtok(NULL, ",")) g_skip[g_nskip++] = strtoul(t, 0, 16);
        }
        else if (!strcmp(a, "--snap-test")) O.snap_test = ARG();
        else if (!strcmp(a, "--dump-at")) {
            char b[256]; snprintf(b, sizeof b, "%s", ARG());
            for (char *t = strtok(b, ","); t && O.n_dump < 16; t = strtok(NULL, ","))
                O.dump_at[O.n_dump++] = !strcmp(t, "end") ? 0xffffffffu : strtoul(t, 0, 0);
        }
        else if (!strcmp(a, "--hash-every")) O.hash_every = strtoul(ARG(), 0, 0);
        else if (!strcmp(a, "--shot-at")) {
            /* F[,F..|end], or LO-HI[/STEP] ranges (video clips); at most 4096 shots */
            char b[1024]; snprintf(b, sizeof b, "%s", ARG());
            const int cap = (int)(sizeof O.shot_at / sizeof O.shot_at[0]);
            for (char *t = strtok(b, ","); t && O.n_shot < cap; t = strtok(NULL, ",")) {
                char *dash = strchr(t, '-');
                if (dash && dash != t) {
                    const uint32_t lo = strtoul(t, 0, 0);
                    char *sl = strchr(dash + 1, '/');
                    const uint32_t hi = strtoul(dash + 1, 0, 0);
                    const uint32_t st = sl ? strtoul(sl + 1, 0, 0) : 1;
                    for (uint32_t f = lo; f <= hi && st && O.n_shot < cap; f += st) O.shot_at[O.n_shot++] = f;
                } else {
                    O.shot_at[O.n_shot++] = !strcmp(t, "end") ? 0xffffffffu : strtoul(t, 0, 0);
                }
            }
        }
        else if (!strcmp(a, "--shot-every")) O.shot_every = strtoul(ARG(), 0, 0);
        else if (!strcmp(a, "--log-every")) O.log_every = strtoul(ARG(), 0, 0);
        else if (!strcmp(a, "--tail")) O.tail = strtoul(ARG(), 0, 0);
        else if (!strcmp(a, "--stall-frames")) O.stall_frames = strtoul(ARG(), 0, 0);
        else if (!strcmp(a, "--hook")) O.hooks = ARG();
        else if (!strcmp(a, "--coverage")) O.coverage = ARG();
        else if (!strcmp(a, "--watch-write")) {   /* up to 4 dword VAs: log every write (x86 debug registers) */
            char b[128]; snprintf(b, sizeof b, "%s", ARG());
            for (char *t = strtok(b, ","); t && g_ww_n < 4; t = strtok(NULL, ",")) g_ww_va[g_ww_n++] = strtoul(t, 0, 16) & ~3u;
        }
        else if (!strcmp(a, "--watch-exec")) {    /* code VAs sharing the 4 debug registers: log registers on execution */
            char b[128]; snprintf(b, sizeof b, "%s", ARG());
            for (char *t = strtok(b, ","); t && g_ww_n < 4; t = strtok(NULL, ",")) { g_ww_exec[g_ww_n] = 1; g_ww_va[g_ww_n++] = strtoul(t, 0, 16); }
        }
        else if (!strcmp(a, "--ww-frames")) { if (sscanf(ARG(), "%u:%u", &g_ww_from, &g_ww_to) != 2) usage(); }
        else if (!strcmp(a, "--d3d-proxy")) O.d3d_proxy = ARG();
        else if (!strcmp(a, "--cap")) { unsigned f, c; if (sscanf(ARG(), "%u:%u", &f, &c) != 2) usage(); O.cap_from = f; O.cap_count = c; O.has_cap = 1; }
        else if (!strcmp(a, "--stall-ms")) O.stall_ms = strtoul(ARG(), 0, 0);
        else if (!strcmp(a, "--no-vtime")) O.no_vtime = 1;
        else if (!strcmp(a, "--no-defer")) O.no_defer = 1;
        else if (!strcmp(a, "--no-arena")) O.no_arena = 1;
        else if (!strcmp(a, "--no-overlay")) O.no_overlay = 1;
        else if (!strcmp(a, "--log-anchors")) O.log_anchors = 1;
        else if (!strcmp(a, "--log-files")) O.log_files = 1;
        else if (!strcmp(a, "--log-heap")) O.log_heap = 1;
        else if (!strcmp(a, "--log-ext")) O.log_ext = 1;
        else if (!strcmp(a, "--quiet")) O.quiet = 1;
        else if (!strcmp(a, "--log-sbh")) O.log_sbh = ARG();
        else if (!strcmp(a, "--log-rand")) { if (sscanf(ARG(), "%u:%u", &g_lr_from, &g_lr_to) != 2) usage(); }
        else if (!strcmp(a, "--tick-hash")) {   /* VA:LEN[,VA:LEN..] hex: per-tick block hashes (tick_hash_log) */
            char b[RH_MAX_TH * 24]; snprintf(b, sizeof b, "%s", ARG());
            for (char *t = strtok(b, ","); t; t = strtok(NULL, ",")) {
                if (O.n_th == RH_MAX_TH || sscanf(t, "%x:%x", &O.th_va[O.n_th], &O.th_len[O.n_th]) != 2) usage();
                O.n_th++;
            }
        }
        else if (!strcmp(a, "--tick-hash-vas")) {   /* VA[,VA..] hex: one more tick-hash block over these dwords */
            static char b[RH_MAX_TH_SCAL * 12]; snprintf(b, sizeof b, "%s", ARG());
            for (char *t = strtok(b, ","); t; t = strtok(NULL, ",")) {
                if (O.n_th_scal == RH_MAX_TH_SCAL || sscanf(t, "%x", &O.th_scal[O.n_th_scal]) != 1) usage();
                O.n_th_scal++;
            }
        }
        else if (!strcmp(a, "--watch")) {   /* hex VAs: in each `frame` log line + a `post N` line after tick N */
            char b[RH_MAX_WATCH * 12]; snprintf(b, sizeof b, "%s", ARG());
            for (char *t = strtok(b, ","); t; t = strtok(NULL, ",")) {
                if (O.n_watch == RH_MAX_WATCH) { fprintf(stderr, "--watch: more than %d VAs\n", RH_MAX_WATCH); usage(); }
                O.watch[O.n_watch++] = strtoul(t, 0, 16);
            }
        }
        else { fprintf(stderr, "unknown option %s\n", a); usage(); }
        #undef ARG
    }
    if (!O.exe || !O.gamedir || !O.rundir) usage();
    if (O.turbo) O.realtime = 0;
    g_rt_on = !O.preamble;           /* with a preamble, realtime starts at its handover */
    /* --record/--flatten relative paths live in the run dir */
    static char rec_abs[MAX_PATH], flat_abs[MAX_PATH];
    if (O.record && !strchr(O.record, ':') && O.record[0] != '\\') { snprintf(rec_abs, sizeof rec_abs, "%s\\%s", O.rundir, O.record); O.record = rec_abs; }
    if (O.flatten && !strchr(O.flatten, ':') && O.flatten[0] != '\\') { snprintf(flat_abs, sizeof flat_abs, "%s\\%s", O.rundir, O.flatten); O.flatten = flat_abs; }
    /* a flat trace / mask script ends itself (its last op + --tail); an anchor trace's wait
     * segment stalls out (--stall-ms): the cap is only a backstop (dungeon3-floors: 199,626 f) */
    if (O.live) { O.live_until = O.frames; O.frames = 0; O.tail = 0; O.log_every = 0; }   /* --frames N = where the replayed prefix ends */
    if (!O.frames) O.frames = (O.record || O.live) ? 0xfffffff0u : (O.trace || O.masks) ? 2000000u : 3000u;
}

static void load_volatile(void)
{
    rh_state_volatile_add(0x73dfc7cu);   /* game HWND (CreateWindowExA result) */
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\volatile.txt", O.rundir);
    FILE *f = fopen(p, "r"); if (!f) return;
    char line[256]; unsigned v;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "%x", &v) == 1) rh_state_volatile_add(v);
    fclose(f);
}

RETAIL_HOLE_DEFINE


int main(int argc, char **argv)
{
    parse(argc, argv);
    QueryPerformanceFrequency(&g_qf); QueryPerformanceCounter(&g_t0); g_rt_t0 = g_t0;
    CreateDirectoryA(O.rundir, NULL);
    char lp[MAX_PATH]; snprintf(lp, sizeof lp, "%s\\rhost.log", O.rundir);
    g_logf = fopen(lp, "w");
    if (g_logf) setvbuf(g_logf, NULL, _IOFBF, 1 << 16);
    AddVectoredExceptionHandler(0, flush_veh);
    g_log = stdout;
    if (!O.no_arena && rh_heap_init()) rh_fatal("heap arena reservation failed");
    stacks_init();
    GetFullPathNameA(O.gamedir, sizeof g_gamedir_abs, g_gamedir_abs, NULL);
    for (size_t l = strlen(g_gamedir_abs); l && g_gamedir_abs[l - 1] == '\\'; ) g_gamedir_abs[--l] = 0;
    char exe_abs[MAX_PATH]; GetFullPathNameA(O.exe, sizeof exe_abs, exe_abs, NULL);
    if (!SetCurrentDirectoryA(g_gamedir_abs)) rh_fatal("cannot cd to %s", g_gamedir_abs);
    retail_image_t img;
    if (retail_map(exe_abs, &img, 1)) rh_fatal("map %s failed", exe_abs);
    rh_log("rhost: mapped %s (imports %d resolved, %d stubbed) entry=%08x\n", exe_abs, img.n_imports_resolved, img.n_imports_stubbed, img.entry);
    iat_override("GetModuleHandleA", my_GetModuleHandleA);
    iat_override("EnumWindows", my_EnumWindows);
    iat_override("GetModuleFileNameA", my_GetModuleFileNameA);
    iat_override("CreateThread", my_CreateThread);
    iat_override("ExitProcess", my_ExitProcess);
    iat_override("PostQuitMessage", my_PostQuitMessage);
    iat_override("MessageBoxA", my_MessageBoxA);
    snprintf(g_cmdline, sizeof g_cmdline, "\"%s\\recettear.exe\"", g_gamedir_abs);
    iat_override("GetCommandLineA", my_GetCommandLineA);
    iat_override("GetEnvironmentStrings", my_GetEnvironmentStrings);
    iat_override("GetEnvironmentStringsW", my_GetEnvironmentStringsW);
    iat_override("FreeEnvironmentStringsA", my_FreeEnvironmentStringsA);
    iat_override("FreeEnvironmentStringsW", my_FreeEnvironmentStringsW);
    iat_override("GetStartupInfoA", my_GetStartupInfoA);
    iat_override("GetStdHandle", my_GetStdHandle);
    if (!O.no_vtime) {
        /* every wall-clock source retail imports (GetTickCount is not imported today) */
        iat_override("timeGetTime", my_timeGetTime);
        iat_try("GetTickCount", my_GetTickCount);
        iat_override("QueryPerformanceCounter", my_QPC);
        iat_override("QueryPerformanceFrequency", my_QPF);
        iat_override("GetLocalTime", my_GetLocalTime);
        iat_override("GetSystemTime", my_GetSystemTime);
        iat_override("GetTimeZoneInformation", my_GetTimeZoneInformation);
    }
    if (!O.no_arena) rh_heap_install();
    if (!O.no_overlay) rh_files_install();
    rh_handles_install();                            /* after files/threads: wraps their overrides */
    iat_override("WaitMessage", my_WaitMessage);   /* --record: real pausing once a human drives (my_WaitMessage) */
    if (O.headless) rh_dev_install(); else rh_dinput_install();
    if (O.quiet) {
        iat_override("CreateWindowExA", my_CreateWindowExA);
        iat_override("ShowWindow", my_ShowWindow);
        iat_override("SetWindowPlacement", my_SetWindowPlacement);
    }
    rh_snap_install();                               /* last of the IAT layers: touch-before-kernel-write wrappers */
    host_stack_init();
    int nc = redirect_calls(VA_CLOCK, hook_clock), nt = redirect_calls(VA_TICK, hook_tick_entry), ni = redirect_calls(VA_INPUT, hook_input);
    if (nc != 1 || nt != 1 || ni != 1) rh_fatal("engine call sites clock=%d tick=%d input=%d (want 1/1/1)", nc, nt, ni);
    load_volatile();
    g_main_tid = GetCurrentThreadId();
    if (O.log_sbh) {
        g_sbh = fopen(O.log_sbh, "w"); if (!g_sbh) rh_fatal("cannot write %s", O.log_sbh);
        rh_log("log-sbh: alloc sites=%d free sites=%d\n", redirect_calls(0x5085ca, my_sbh_alloc), redirect_calls(0x50829f, my_sbh_free));
    }
    rh_trace_init();
    rh_play_install();
    if (O.live) rh_live_install();
    if (g_lr_to >= g_lr_from) {   /* rand is mostly reached through the thunk j__rand @0x471084 (jmp 0x5041f6) */
        int a = redirect_calls(VA_RAND, logrand), b = redirect_calls(0x471084u, logrand);
        rh_log("log-rand: %d direct + %d thunk call sites\n", a, b);
    }
    rh_hooks_install();
    for (int i = 0; i < g_nskip; i++) rh_log("skip-fn %08x: %d call sites\n", g_skip[i], redirect_calls(g_skip[i], skip_stub));
    if (O.coverage) cov_install();
    if (g_ww_n) ww_install();
    if (O.d3d_proxy) d3d_proxy_install();
    if (O.d3d_probe) rh_d3dprobe_install();
    if (O.profile) prof_install();
    rh_log("rhost: det vtime=%d defer=%d arena=%d overlay=%d seed=%s%u frames<=%u realtime=%d\n",
           !O.no_vtime, !O.no_defer, !O.no_arena, !O.no_overlay, O.has_seed ? "" : "none/", O.seed, O.frames, O.realtime);
    call_on_stack((void *)(uintptr_t)img.entry, NULL, MAIN_STACK_LO, MAIN_STACK_HI);   /* WinMainCRTStartup: never returns */
    finish("entry-returned");
    return 0;
}
