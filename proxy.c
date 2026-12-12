#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdio.h>
#include <string.h>

extern void* GetFakeHandle(void);
extern void* GetFakeObj(void);

static void logf_(const char* s){
    FILE* f = fopen("C:\\Users\\user\\Desktop\\Programming\\eacemu\\eacemu.log", "a"); // TODO: Change this
    if (f){ fputs(s, f); fputc('\n', f); fclose(f); }
}
void LogLine(const char* s){ logf_(s); }

typedef void* (__cdecl *CreateFn)(void*);
static CreateFn realCreate;
static HMODULE Real(void){ static HMODULE m; if (!m) m = GetModuleHandleA("EOSSDK_real.dll"); return m; }

/* EOS internals dereference platform+0x250 directly on Tick, so the field must
   be populated, not just the getter hooked. */
void* __cdecl EOS_Platform_Create(void* opts){
    if (!realCreate){ HMODULE m = Real(); realCreate = (CreateFn)GetProcAddress(m, "EOS_Platform_Create"); }
    void* h = realCreate ? realCreate(opts) : 0;
    logf_(h ? "proxy: Create ok" : "proxy: Create FAILED");
    if (h){
        void* inner = *(void**)h;
        if (inner){
            *(void**)((char*)inner + 0x250) = GetFakeObj();
            logf_("proxy: patched platform+0x250");
        }
    }
    return h;
}

void* __cdecl EOS_Platform_GetAntiCheatClientInterface(void* platform){
    if (!platform) return 0;
    logf_("proxy: GetAntiCheatClientInterface -> fake");
    return GetFakeHandle();
}
