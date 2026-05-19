#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int32_t PP_Module;
typedef int32_t PP_Instance;
typedef int32_t PP_Resource;
typedef int32_t PP_Bool;
typedef double PP_Time;
typedef double PP_TimeTicks;
typedef const void *(*PPB_GetInterface)(const char *interface_name);

typedef struct PP_CompletionCallback {
  void (*func)(void *user_data, int32_t result);
  void *user_data;
  int32_t flags;
} PP_CompletionCallback;

typedef struct PPB_Core_1_0 {
  void (*AddRefResource)(PP_Resource resource);
  void (*ReleaseResource)(PP_Resource resource);
  PP_Time (*GetTime)(void);
  PP_TimeTicks (*GetTimeTicks)(void);
  void (*CallOnMainThread)(int32_t delay_in_milliseconds, PP_CompletionCallback callback, int32_t result);
  PP_Bool (*IsMainThread)(void);
} PPB_Core_1_0;

typedef struct PPB_MessageLoop_1_0 {
  PP_Resource (*Create)(PP_Instance instance);
  PP_Resource (*GetForMainThread)(void);
  PP_Resource (*GetCurrent)(void);
  int32_t (*AttachToCurrentThread)(PP_Resource message_loop);
  int32_t (*Run)(PP_Resource message_loop);
  int32_t (*PostWork)(PP_Resource message_loop, PP_CompletionCallback callback, int64_t delay_ms);
  int32_t (*PostQuit)(PP_Resource message_loop, PP_Bool should_destroy);
} PPB_MessageLoop_1_0;

typedef int32_t (*PPP_InitializeModule_Fn)(PP_Module module, PPB_GetInterface get_browser);
typedef void (*PPP_ShutdownModule_Fn)(void);
typedef const void *(*PPP_GetInterface_Fn)(const char *interface_name);

typedef DWORD (WINAPI *GetTickCount_Fn)(void);
typedef ULONGLONG (WINAPI *GetTickCount64_Fn)(void);
typedef BOOL (WINAPI *QueryPerformanceCounter_Fn)(LARGE_INTEGER *counter);
typedef VOID (WINAPI *Sleep_Fn)(DWORD milliseconds);
typedef DWORD (WINAPI *SleepEx_Fn)(DWORD milliseconds, BOOL alertable);
typedef DWORD (WINAPI *TimeGetTime_Fn)(void);

#define SPEED_PROFILE_MAX 8
#define SPEED_REFRESH_MS 120

typedef struct SpeedCounter {
  const char *name;
  uint64_t calls;
  uint64_t changed;
} SpeedCounter;

static HMODULE g_self = NULL;
static HMODULE g_real = NULL;
static PPP_InitializeModule_Fn g_real_init = NULL;
static PPP_ShutdownModule_Fn g_real_shutdown = NULL;
static PPP_GetInterface_Fn g_real_get_interface = NULL;
static PPB_GetInterface g_real_get_browser = NULL;
static const PPB_Core_1_0 *g_real_core = NULL;
static PPB_Core_1_0 g_core;
static const PPB_MessageLoop_1_0 *g_real_message_loop = NULL;
static PPB_MessageLoop_1_0 g_message_loop;

static CRITICAL_SECTION g_lock;
static bool g_lock_ready = false;
static bool g_anchors_ready = false;
static char g_speed_file[MAX_PATH * 2];
static char g_diag_file[MAX_PATH * 2];
static uint64_t g_speed_file_mtime = 0;
static ULONGLONG g_last_speed_refresh = 0;
static ULONGLONG g_last_diag_write = 0;
static double g_speed = 1.0;
static int g_speed_profile = 0;

static PP_Time g_pp_time_real_anchor = 0;
static PP_Time g_pp_time_virtual_anchor = 0;
static PP_TimeTicks g_pp_ticks_real_anchor = 0;
static PP_TimeTicks g_pp_ticks_virtual_anchor = 0;
static ULONGLONG g_tick_real_anchor = 0;
static double g_tick_virtual_anchor = 0;
static LONGLONG g_qpc_real_anchor = 0;
static double g_qpc_virtual_anchor = 0;

static GetTickCount_Fn real_GetTickCount = NULL;
static GetTickCount64_Fn real_GetTickCount64 = NULL;
static QueryPerformanceCounter_Fn real_QueryPerformanceCounter = NULL;
static Sleep_Fn real_Sleep = NULL;
static SleepEx_Fn real_SleepEx = NULL;
static TimeGetTime_Fn real_timeGetTime = NULL;

static SpeedCounter g_counter_pp_time = {"PPB_Core.GetTime", 0, 0};
static SpeedCounter g_counter_pp_ticks = {"PPB_Core.GetTimeTicks", 0, 0};
static SpeedCounter g_counter_pp_call = {"PPB_Core.CallOnMainThread", 0, 0};
static SpeedCounter g_counter_pp_post = {"PPB_MessageLoop.PostWork", 0, 0};
static SpeedCounter g_counter_tick = {"GetTickCount64/GetTickCount", 0, 0};
static SpeedCounter g_counter_qpc = {"QueryPerformanceCounter", 0, 0};
static SpeedCounter g_counter_timegettime = {"timeGetTime", 0, 0};
static SpeedCounter g_counter_sleep = {"Sleep/SleepEx", 0, 0};

static double clamp_speed(double value) {
  if (!(value > 0.0)) return 1.0;
  if (value < 0.5) return 0.5;
  if (value > 10.0) return 10.0;
  return value;
}

static bool profile_uses_ppapi_time(void) {
  return g_speed_profile == 0 || g_speed_profile == 1;
}

static bool profile_uses_ppapi_schedule(void) {
  return g_speed_profile == 1 || g_speed_profile == 7;
}

static bool profile_uses_tick(void) {
  return g_speed_profile == 2 || g_speed_profile == 4 ||
      g_speed_profile == 5 || g_speed_profile == 6 || g_speed_profile == 7;
}

static bool profile_uses_qpc(void) {
  return g_speed_profile == 3 || g_speed_profile == 4 ||
      g_speed_profile == 5 || g_speed_profile == 6 || g_speed_profile == 7;
}

static bool profile_uses_native_schedule(void) {
  return g_speed_profile == 7;
}

static void count_call(SpeedCounter *counter, bool changed) {
  counter->calls++;
  if (changed) counter->changed++;
}

static ULONGLONG call_real_tick64(void) {
  return real_GetTickCount64 ? real_GetTickCount64() : GetTickCount64();
}

static DWORD call_real_tick32(void) {
  return real_GetTickCount ? real_GetTickCount() : GetTickCount();
}

static BOOL call_real_qpc(LARGE_INTEGER *counter) {
  return real_QueryPerformanceCounter ? real_QueryPerformanceCounter(counter) : QueryPerformanceCounter(counter);
}

static double epoch_seconds_now(void) {
  FILETIME ft;
  ULARGE_INTEGER value;
  GetSystemTimeAsFileTime(&ft);
  value.LowPart = ft.dwLowDateTime;
  value.HighPart = ft.dwHighDateTime;
  return ((double)value.QuadPart / 10000000.0) - 11644473600.0;
}

static uint64_t filetime_to_u64(FILETIME ft) {
  return ((uint64_t)ft.dwHighDateTime << 32) | (uint64_t)ft.dwLowDateTime;
}

static void ensure_paths(void) {
  if (!g_speed_file[0]) {
    const char *configured = getenv("XZFLASH_SPEED_FILE");
    if (configured && *configured) {
      snprintf(g_speed_file, sizeof(g_speed_file), "%s", configured);
    } else {
      char tmp[MAX_PATH];
      DWORD len = GetTempPathA((DWORD)sizeof(tmp), tmp);
      if (len == 0 || len >= sizeof(tmp)) snprintf(tmp, sizeof(tmp), ".\\");
      snprintf(g_speed_file, sizeof(g_speed_file), "%sxzflash-speed-user", tmp);
    }
  }
  if (!g_diag_file[0]) {
    const char *configured = getenv("XZFLASH_SPEED_DIAG_FILE");
    if (configured && *configured) {
      snprintf(g_diag_file, sizeof(g_diag_file), "%s", configured);
    } else {
      char tmp[MAX_PATH];
      DWORD len = GetTempPathA((DWORD)sizeof(tmp), tmp);
      if (len == 0 || len >= sizeof(tmp)) snprintf(tmp, sizeof(tmp), ".\\");
      snprintf(g_diag_file, sizeof(g_diag_file), "%sxzflash-speed-diag-user.json", tmp);
    }
  }
}

static bool speed_from_env(double *out, int *profile) {
  const char *value = getenv("XZFLASH_SPEED_FACTOR");
  if (!value || !*value) return false;
  char *end = NULL;
  double parsed = strtod(value, &end);
  if (end == value) return false;
  *out = clamp_speed(parsed);
  const char *profile_text = getenv("XZFLASH_SPEED_PROFILE");
  if (profile_text && *profile_text) {
    int parsed_profile = atoi(profile_text);
    if (parsed_profile >= 0 && parsed_profile <= SPEED_PROFILE_MAX) *profile = parsed_profile;
  }
  return true;
}

static void init_anchors_locked(void) {
  if (g_anchors_ready) return;
  g_tick_real_anchor = call_real_tick64();
  g_tick_virtual_anchor = (double)g_tick_real_anchor;
  LARGE_INTEGER qpc;
  if (call_real_qpc(&qpc)) {
    g_qpc_real_anchor = qpc.QuadPart;
    g_qpc_virtual_anchor = (double)qpc.QuadPart;
  }
  if (g_real_core && g_real_core->GetTime) {
    g_pp_time_real_anchor = g_real_core->GetTime();
    g_pp_time_virtual_anchor = g_pp_time_real_anchor;
  }
  if (g_real_core && g_real_core->GetTimeTicks) {
    g_pp_ticks_real_anchor = g_real_core->GetTimeTicks();
    g_pp_ticks_virtual_anchor = g_pp_ticks_real_anchor;
  }
  g_anchors_ready = true;
}

static void apply_speed_locked(double next, int profile) {
  next = clamp_speed(next);
  if (profile >= 0 && profile <= SPEED_PROFILE_MAX) g_speed_profile = profile;
  init_anchors_locked();

  if (next != g_speed) {
    ULONGLONG tick_now = call_real_tick64();
    g_tick_virtual_anchor = g_tick_virtual_anchor + (double)(tick_now - g_tick_real_anchor) * g_speed;
    g_tick_real_anchor = tick_now;

    LARGE_INTEGER qpc;
    if (call_real_qpc(&qpc)) {
      g_qpc_virtual_anchor = g_qpc_virtual_anchor + (double)(qpc.QuadPart - g_qpc_real_anchor) * g_speed;
      g_qpc_real_anchor = qpc.QuadPart;
    }

    if (g_real_core && g_real_core->GetTime) {
      PP_Time now = g_real_core->GetTime();
      g_pp_time_virtual_anchor = g_pp_time_virtual_anchor + (now - g_pp_time_real_anchor) * g_speed;
      g_pp_time_real_anchor = now;
    }
    if (g_real_core && g_real_core->GetTimeTicks) {
      PP_TimeTicks now = g_real_core->GetTimeTicks();
      g_pp_ticks_virtual_anchor = g_pp_ticks_virtual_anchor + (now - g_pp_ticks_real_anchor) * g_speed;
      g_pp_ticks_real_anchor = now;
    }
  }
  g_speed = next;
}

static void refresh_speed_locked(void) {
  ensure_paths();
  ULONGLONG now = call_real_tick64();
  if (now - g_last_speed_refresh < SPEED_REFRESH_MS) return;
  g_last_speed_refresh = now;

  WIN32_FILE_ATTRIBUTE_DATA attr;
  if (!GetFileAttributesExA(g_speed_file, GetFileExInfoStandard, &attr)) {
    double env_speed = 1.0;
    int env_profile = g_speed_profile;
    if (speed_from_env(&env_speed, &env_profile)) apply_speed_locked(env_speed, env_profile);
    return;
  }
  uint64_t mtime = filetime_to_u64(attr.ftLastWriteTime);
  if (mtime == g_speed_file_mtime) return;
  g_speed_file_mtime = mtime;

  FILE *f = fopen(g_speed_file, "r");
  if (!f) return;
  double next = 1.0;
  int profile = g_speed_profile;
  int ok = fscanf(f, "%lf %d", &next, &profile);
  fclose(f);
  if (ok >= 1) apply_speed_locked(next, profile);
}

static void write_diag_locked(void) {
  ensure_paths();
  ULONGLONG now = call_real_tick64();
  if (now - g_last_diag_write < 2000) return;
  g_last_diag_write = now;
  FILE *f = fopen(g_diag_file, "w");
  if (!f) return;
  fprintf(f, "{\n");
  fprintf(f, "  \"platform\": \"win32\",\n");
  fprintf(f, "  \"speed\": %.3f,\n", g_speed);
  fprintf(f, "  \"profile\": %d,\n", g_speed_profile);
  fprintf(f, "  \"speed_file\": \"%s\",\n", g_speed_file);
  fprintf(f, "  \"counters\": [\n");
  SpeedCounter *counters[] = {
    &g_counter_pp_time, &g_counter_pp_ticks, &g_counter_pp_call, &g_counter_pp_post,
    &g_counter_tick, &g_counter_qpc, &g_counter_timegettime, &g_counter_sleep
  };
  for (size_t i = 0; i < sizeof(counters) / sizeof(counters[0]); i++) {
    fprintf(f, "    {\"name\":\"%s\",\"calls\":%llu,\"changed\":%llu}%s\n",
        counters[i]->name,
        (unsigned long long)counters[i]->calls,
        (unsigned long long)counters[i]->changed,
        i + 1 == sizeof(counters) / sizeof(counters[0]) ? "" : ",");
  }
  fprintf(f, "  ]\n");
  fprintf(f, "}\n");
  fclose(f);
}

static double virtual_tick64_locked(void) {
  init_anchors_locked();
  ULONGLONG now = call_real_tick64();
  return g_tick_virtual_anchor + (double)(now - g_tick_real_anchor) * g_speed;
}

static double virtual_qpc_locked(void) {
  init_anchors_locked();
  LARGE_INTEGER now;
  if (!call_real_qpc(&now)) return 0.0;
  return g_qpc_virtual_anchor + (double)(now.QuadPart - g_qpc_real_anchor) * g_speed;
}

static DWORD scale_timeout_ms(DWORD value) {
  if (value == 0 || value == INFINITE) return value;
  if (g_speed == 1.0 || !profile_uses_native_schedule()) return value;
  double scaled = (double)value / g_speed;
  if (scaled < 1.0) scaled = 1.0;
  if (scaled > (double)(MAXDWORD - 1)) scaled = (double)(MAXDWORD - 1);
  return (DWORD)scaled;
}

static DWORD WINAPI shim_GetTickCount(void) {
  if (!g_lock_ready) return call_real_tick32();
  EnterCriticalSection(&g_lock);
  refresh_speed_locked();
  bool changed = profile_uses_tick();
  DWORD out = changed ? (DWORD)((ULONGLONG)virtual_tick64_locked()) : call_real_tick32();
  count_call(&g_counter_tick, changed);
  write_diag_locked();
  LeaveCriticalSection(&g_lock);
  return out;
}

static ULONGLONG WINAPI shim_GetTickCount64(void) {
  if (!g_lock_ready) return call_real_tick64();
  EnterCriticalSection(&g_lock);
  refresh_speed_locked();
  bool changed = profile_uses_tick();
  ULONGLONG out = changed ? (ULONGLONG)virtual_tick64_locked() : call_real_tick64();
  count_call(&g_counter_tick, changed);
  write_diag_locked();
  LeaveCriticalSection(&g_lock);
  return out;
}

static BOOL WINAPI shim_QueryPerformanceCounter(LARGE_INTEGER *counter) {
  if (!counter) return FALSE;
  if (!g_lock_ready) return call_real_qpc(counter);
  EnterCriticalSection(&g_lock);
  refresh_speed_locked();
  bool changed = profile_uses_qpc();
  BOOL ok = TRUE;
  if (changed) {
    counter->QuadPart = (LONGLONG)virtual_qpc_locked();
  } else {
    ok = call_real_qpc(counter);
  }
  count_call(&g_counter_qpc, changed);
  write_diag_locked();
  LeaveCriticalSection(&g_lock);
  return ok;
}

static DWORD WINAPI shim_timeGetTime(void) {
  if (!g_lock_ready) return real_timeGetTime ? real_timeGetTime() : call_real_tick32();
  EnterCriticalSection(&g_lock);
  refresh_speed_locked();
  bool changed = profile_uses_tick();
  DWORD out = changed ? (DWORD)((ULONGLONG)virtual_tick64_locked()) : (real_timeGetTime ? real_timeGetTime() : call_real_tick32());
  count_call(&g_counter_timegettime, changed);
  write_diag_locked();
  LeaveCriticalSection(&g_lock);
  return out;
}

static VOID WINAPI shim_Sleep(DWORD milliseconds) {
  DWORD scaled = milliseconds;
  if (g_lock_ready) {
    EnterCriticalSection(&g_lock);
    refresh_speed_locked();
    scaled = scale_timeout_ms(milliseconds);
    count_call(&g_counter_sleep, scaled != milliseconds);
    write_diag_locked();
    LeaveCriticalSection(&g_lock);
  }
  if (real_Sleep) real_Sleep(scaled);
  else Sleep(scaled);
}

static DWORD WINAPI shim_SleepEx(DWORD milliseconds, BOOL alertable) {
  DWORD scaled = milliseconds;
  if (g_lock_ready) {
    EnterCriticalSection(&g_lock);
    refresh_speed_locked();
    scaled = scale_timeout_ms(milliseconds);
    count_call(&g_counter_sleep, scaled != milliseconds);
    write_diag_locked();
    LeaveCriticalSection(&g_lock);
  }
  return real_SleepEx ? real_SleepEx(scaled, alertable) : SleepEx(scaled, alertable);
}

static bool patch_import_by_name(HMODULE module, const char *import_name, void *replacement, void **original) {
  if (!module || !import_name || !replacement) return false;
  BYTE *base = (BYTE *)module;
  IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
  IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
  IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  if (!dir.VirtualAddress || !dir.Size) return false;

  bool patched = false;
  IMAGE_IMPORT_DESCRIPTOR *desc = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir.VirtualAddress);
  for (; desc->Name; desc++) {
    if (!desc->OriginalFirstThunk || !desc->FirstThunk) continue;
    IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(base + desc->OriginalFirstThunk);
    IMAGE_THUNK_DATA *thunks = (IMAGE_THUNK_DATA *)(base + desc->FirstThunk);
    for (; names->u1.AddressOfData; names++, thunks++) {
      if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
      IMAGE_IMPORT_BY_NAME *by_name = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
      if (strcmp((const char *)by_name->Name, import_name) != 0) continue;
      void **slot = (void **)&thunks->u1.Function;
      if (*slot == replacement) continue;
      if (original && !*original) *original = *slot;
      DWORD old_protect = 0;
      if (VirtualProtect(slot, sizeof(void *), PAGE_EXECUTE_READWRITE, &old_protect)) {
        *slot = replacement;
        FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void *));
        VirtualProtect(slot, sizeof(void *), old_protect, &old_protect);
        patched = true;
      }
    }
  }
  return patched;
}

static void install_native_hooks(void) {
  HMODULE kernel32 = GetModuleHandleA("kernel32.dll");
  real_GetTickCount = (GetTickCount_Fn)GetProcAddress(kernel32, "GetTickCount");
  real_GetTickCount64 = (GetTickCount64_Fn)GetProcAddress(kernel32, "GetTickCount64");
  real_QueryPerformanceCounter = (QueryPerformanceCounter_Fn)GetProcAddress(kernel32, "QueryPerformanceCounter");
  real_Sleep = (Sleep_Fn)GetProcAddress(kernel32, "Sleep");
  real_SleepEx = (SleepEx_Fn)GetProcAddress(kernel32, "SleepEx");

  HMODULE winmm = LoadLibraryA("winmm.dll");
  if (winmm) real_timeGetTime = (TimeGetTime_Fn)GetProcAddress(winmm, "timeGetTime");

  patch_import_by_name(g_real, "GetTickCount", (void *)shim_GetTickCount, (void **)&real_GetTickCount);
  patch_import_by_name(g_real, "GetTickCount64", (void *)shim_GetTickCount64, (void **)&real_GetTickCount64);
  patch_import_by_name(g_real, "QueryPerformanceCounter", (void *)shim_QueryPerformanceCounter, (void **)&real_QueryPerformanceCounter);
  patch_import_by_name(g_real, "timeGetTime", (void *)shim_timeGetTime, (void **)&real_timeGetTime);
  patch_import_by_name(g_real, "Sleep", (void *)shim_Sleep, (void **)&real_Sleep);
  patch_import_by_name(g_real, "SleepEx", (void *)shim_SleepEx, (void **)&real_SleepEx);
}

static PP_Time shim_GetTime(void) {
  EnterCriticalSection(&g_lock);
  refresh_speed_locked();
  bool changed = profile_uses_ppapi_time();
  PP_Time out;
  if (!g_real_core || !g_real_core->GetTime) {
    out = epoch_seconds_now();
  } else {
    PP_Time now = g_real_core->GetTime();
    out = changed ? g_pp_time_virtual_anchor + (now - g_pp_time_real_anchor) * g_speed : now;
  }
  count_call(&g_counter_pp_time, changed);
  write_diag_locked();
  LeaveCriticalSection(&g_lock);
  return out;
}

static PP_TimeTicks shim_GetTimeTicks(void) {
  EnterCriticalSection(&g_lock);
  refresh_speed_locked();
  bool changed = profile_uses_ppapi_time();
  PP_TimeTicks out;
  if (!g_real_core || !g_real_core->GetTimeTicks) {
    out = epoch_seconds_now();
  } else {
    PP_TimeTicks now = g_real_core->GetTimeTicks();
    out = changed ? g_pp_ticks_virtual_anchor + (now - g_pp_ticks_real_anchor) * g_speed : now;
  }
  count_call(&g_counter_pp_ticks, changed);
  write_diag_locked();
  LeaveCriticalSection(&g_lock);
  return out;
}

static void shim_CallOnMainThread(int32_t delay, PP_CompletionCallback callback, int32_t result) {
  EnterCriticalSection(&g_lock);
  refresh_speed_locked();
  int32_t original_delay = delay;
  if (delay > 0 && g_speed != 1.0 && profile_uses_ppapi_schedule()) {
    double scaled = (double)delay / g_speed;
    if (scaled < 1.0) scaled = 1.0;
    delay = (int32_t)scaled;
  }
  count_call(&g_counter_pp_call, delay != original_delay);
  write_diag_locked();
  LeaveCriticalSection(&g_lock);
  if (g_real_core && g_real_core->CallOnMainThread) g_real_core->CallOnMainThread(delay, callback, result);
}

static PP_Resource shim_MessageLoop_Create(PP_Instance instance) {
  return g_real_message_loop && g_real_message_loop->Create ? g_real_message_loop->Create(instance) : 0;
}

static PP_Resource shim_MessageLoop_GetForMainThread(void) {
  return g_real_message_loop && g_real_message_loop->GetForMainThread ? g_real_message_loop->GetForMainThread() : 0;
}

static PP_Resource shim_MessageLoop_GetCurrent(void) {
  return g_real_message_loop && g_real_message_loop->GetCurrent ? g_real_message_loop->GetCurrent() : 0;
}

static int32_t shim_MessageLoop_AttachToCurrentThread(PP_Resource message_loop) {
  return g_real_message_loop && g_real_message_loop->AttachToCurrentThread
      ? g_real_message_loop->AttachToCurrentThread(message_loop)
      : -2;
}

static int32_t shim_MessageLoop_Run(PP_Resource message_loop) {
  return g_real_message_loop && g_real_message_loop->Run ? g_real_message_loop->Run(message_loop) : -2;
}

static int32_t shim_MessageLoop_PostWork(PP_Resource message_loop, PP_CompletionCallback callback, int64_t delay_ms) {
  EnterCriticalSection(&g_lock);
  refresh_speed_locked();
  int64_t original_delay = delay_ms;
  if (delay_ms > 0 && g_speed != 1.0 && profile_uses_ppapi_schedule()) {
    double scaled = (double)delay_ms / g_speed;
    if (scaled < 1.0) scaled = 1.0;
    delay_ms = (int64_t)scaled;
  }
  count_call(&g_counter_pp_post, delay_ms != original_delay);
  write_diag_locked();
  LeaveCriticalSection(&g_lock);
  if (!g_real_message_loop || !g_real_message_loop->PostWork) return -2;
  return g_real_message_loop->PostWork(message_loop, callback, delay_ms);
}

static int32_t shim_MessageLoop_PostQuit(PP_Resource message_loop, PP_Bool should_destroy) {
  return g_real_message_loop && g_real_message_loop->PostQuit
      ? g_real_message_loop->PostQuit(message_loop, should_destroy)
      : -2;
}

static const void *shim_get_browser(const char *interface_name) {
  const void *iface = g_real_get_browser ? g_real_get_browser(interface_name) : NULL;
  if (!iface || !interface_name) return iface;
  if (strcmp(interface_name, "PPB_Core;1.0") == 0) {
    g_real_core = (const PPB_Core_1_0 *)iface;
    g_core = *g_real_core;
    g_core.GetTime = shim_GetTime;
    g_core.GetTimeTicks = shim_GetTimeTicks;
    g_core.CallOnMainThread = shim_CallOnMainThread;
    EnterCriticalSection(&g_lock);
    g_anchors_ready = false;
    init_anchors_locked();
    refresh_speed_locked();
    LeaveCriticalSection(&g_lock);
    return &g_core;
  }
  if (strcmp(interface_name, "PPB_MessageLoop;1.0") == 0) {
    g_real_message_loop = (const PPB_MessageLoop_1_0 *)iface;
    g_message_loop = *g_real_message_loop;
    g_message_loop.Create = shim_MessageLoop_Create;
    g_message_loop.GetForMainThread = shim_MessageLoop_GetForMainThread;
    g_message_loop.GetCurrent = shim_MessageLoop_GetCurrent;
    g_message_loop.AttachToCurrentThread = shim_MessageLoop_AttachToCurrentThread;
    g_message_loop.Run = shim_MessageLoop_Run;
    g_message_loop.PostWork = shim_MessageLoop_PostWork;
    g_message_loop.PostQuit = shim_MessageLoop_PostQuit;
    return &g_message_loop;
  }
  return iface;
}

static bool file_exists(const char *path) {
  DWORD attrs = GetFileAttributesA(path);
  return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static bool current_module_dir(char *out, size_t out_len) {
  if (!GetModuleFileNameA(g_self, out, (DWORD)out_len)) return false;
  char *slash = strrchr(out, '\\');
  if (!slash) slash = strrchr(out, '/');
  if (!slash) return false;
  slash[1] = '\0';
  return true;
}

static bool find_real_plugin(char *out, size_t out_len) {
  const char *configured = getenv("XZFLASH_REAL_PLUGIN");
  if (configured && *configured && file_exists(configured)) {
    snprintf(out, out_len, "%s", configured);
    return true;
  }
  char dir[MAX_PATH * 2];
  if (!current_module_dir(dir, sizeof(dir))) return false;
  const char *names[] = {
    "pepflashplayer.real.dll",
    "pepflashplayer64_24_0_0_186.dll",
    "pepflashplayer.dll",
  };
  for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    snprintf(out, out_len, "%s%s", dir, names[i]);
    if (file_exists(out)) return true;
  }
  return false;
}

static bool load_real_plugin(void) {
  if (g_real) return true;
  char real_path[MAX_PATH * 2];
  if (!find_real_plugin(real_path, sizeof(real_path))) return false;
  g_real = LoadLibraryA(real_path);
  if (!g_real) return false;
  g_real_init = (PPP_InitializeModule_Fn)GetProcAddress(g_real, "PPP_InitializeModule");
  g_real_shutdown = (PPP_ShutdownModule_Fn)GetProcAddress(g_real, "PPP_ShutdownModule");
  g_real_get_interface = (PPP_GetInterface_Fn)GetProcAddress(g_real, "PPP_GetInterface");
  if (!g_real_init || !g_real_get_interface) return false;
  install_native_hooks();
  EnterCriticalSection(&g_lock);
  init_anchors_locked();
  refresh_speed_locked();
  LeaveCriticalSection(&g_lock);
  return true;
}

__declspec(dllexport)
int32_t PPP_InitializeModule(PP_Module module, PPB_GetInterface get_browser) {
  if (!load_real_plugin()) return -1;
  g_real_get_browser = get_browser;
  return g_real_init(module, shim_get_browser);
}

__declspec(dllexport)
void PPP_ShutdownModule(void) {
  if (g_real_shutdown) g_real_shutdown();
}

__declspec(dllexport)
const void *PPP_GetInterface(const char *interface_name) {
  if (!load_real_plugin()) return NULL;
  return g_real_get_interface(interface_name);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
  (void)reserved;
  if (reason == DLL_PROCESS_ATTACH) {
    g_self = instance;
    DisableThreadLibraryCalls(instance);
    InitializeCriticalSection(&g_lock);
    g_lock_ready = true;
  } else if (reason == DLL_PROCESS_DETACH) {
    if (g_lock_ready) {
      DeleteCriticalSection(&g_lock);
      g_lock_ready = false;
    }
  }
  return TRUE;
}
