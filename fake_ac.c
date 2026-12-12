#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
extern void LogLine(const char*);
#ifndef EOS_CALL
#define EOS_CALL __cdecl
#endif

typedef int32_t EOS_EResult;
#define EOS_Success            0
#define EOS_LimitExceeded      6
#define EOS_InvalidParameters 10
#define EOS_ACCCAS_LocalAuthComplete 1

/* Two-level handle: handle -> object -> vtable */
typedef void (*fn_t)(void);
static fn_t g_vt[22];
typedef struct { void* vt; } Obj;
static Obj  g_obj;
static void* g_slot;

typedef void (EOS_CALL *cbMsg)(const void*);
typedef void (EOS_CALL *cbAuth)(const void*);
typedef void (EOS_CALL *cbAny)(const void*);
static cbMsg g_cbMsgToServer, g_cbMsgToPeer, g_cbPeerAction;
static cbAuth g_cbPeerAuth;
static cbAny g_cbIntegrity;
static void *g_cdMsg, *g_cdPeer, *g_cdAction, *g_cdAuth, *g_cdInt;
static uint64_t g_id = 1;
static uint32_t g_pollN = 0;

/* AddNotify*: (h, options, ClientData, cb, outId) - outId arrives as garbage
   from this caller, so validate it before writing. */
#define ADDFN(name,cbvar,cdvar) \
  static EOS_EResult EOS_CALL name(void* h,const void* o,void* cd,void* cb,uint64_t* outId){ \
    char b[160]; snprintf(b,sizeof b,"stub %s out=%p h=%p",#name,outId,h); LogLine(b); \
    (void)h; (void)o; cdvar=cd; cbvar=cb; \
    MEMORY_BASIC_INFORMATION mbi; \
    if(outId && VirtualQuery(outId,&mbi,sizeof mbi) && mbi.State==MEM_COMMIT && !(mbi.Protect & PAGE_NOACCESS)){ *outId=g_id++; LogLine("add wrote"); } \
    else LogLine("add skipped"); \
    return EOS_Success; }
static void EOS_CALL rem(void* h,uint64_t id){ LogLine("stub rem"); (void)h;(void)id; }

ADDFN(s_addMsgToServer,g_cbMsgToServer,g_cdMsg)
ADDFN(s_addMsgToPeer,g_cbMsgToPeer,g_cdPeer)
ADDFN(s_addPeerAction,g_cbPeerAction,g_cdAction)
ADDFN(s_addPeerAuth,g_cbPeerAuth,g_cdAuth)
ADDFN(s_addIntegrity,g_cbIntegrity,g_cdInt)

static EOS_EResult EOS_CALL s_begin(void* h,const void* o){
  LogLine("stub begin"); (void)h;(void)o;
  LogLine(g_cbMsgToServer ? "begin: cb PRESENT" : "begin: cb NULL");
  if(g_cbMsgToServer){ struct{void*cd;const void*m;uint32_t l;}ci={g_cdMsg,"EACEMU",6}; g_cbMsgToServer(&ci); LogLine("begin fired"); }
  return EOS_Success;
}
static EOS_EResult EOS_CALL s_end(void* h,const void* o){ LogLine("stub end"); (void)h;(void)o; return EOS_Success; }
static EOS_EResult EOS_CALL s_poll(void* h,const void* o,void* outMsg,uint32_t* outLen){
  if((g_pollN++ % 200)==0) LogLine("stub poll"); (void)h;(void)o;(void)outMsg; if(outLen)*outLen=0; return EOS_Success; }
static EOS_EResult EOS_CALL s_reserved(void* h,const void* o,void* a){ LogLine("stub reserved"); (void)h;(void)o;(void)a; return EOS_Success; }
static EOS_EResult EOS_CALL s_addExt(void* h,const void* o){ LogLine("stub addExt"); (void)h;(void)o; return EOS_Success; }

/* ReceiveMessageFromServer: {ApiVersion@0, DataLengthBytes@4, Data@8} */
static EOS_EResult EOS_CALL s_recvServer(void* h,const void* o){
  (void)h; const uint8_t* d=*(uint8_t**)((char*)o+8); uint32_t l=*(uint32_t*)((char*)o+4);
  char b[220]; int n=snprintf(b,sizeof b,"recvServer len=%u data=",l);
  for(uint32_t i=0;i<l && i<40;i++) n+=snprintf(b+n,sizeof b-n,"%02X",d[i]);
  LogLine(b); return EOS_Success;
}
static uint32_t EOS_CALL s_getProtLen(void* h,const void* o){ LogLine("stub getProtLen"); (void)h; return *(uint32_t*)((char*)o+4); }

/* Protect/Unprotect: {ApiVersion@0, DataLengthBytes@4, Data@8, OutBufferSizeBytes@16} */
static EOS_EResult EOS_CALL s_protect(void* h,const void* o,void* out,uint32_t* written){
  (void)h; const void* d=*(void**)((char*)o+8); uint32_t l=*(uint32_t*)((char*)o+4);
  uint32_t cap=*(uint32_t*)((char*)o+16);
  char b[96]; snprintf(b,sizeof b,"protect len=%u cap=%u",l,cap); LogLine(b);
  if(cap<l) return EOS_LimitExceeded; if(l) memcpy(out,d,l); if(written)*written=l; return EOS_Success;
}
static EOS_EResult EOS_CALL s_unprotect(void* h,const void* o,void* out,uint32_t* written){
  char b[96]; snprintf(b,sizeof b,"unprotect len=%u",*(uint32_t*)((char*)o+4)); LogLine(b);
  return s_protect(h,o,out,written);
}
/* RegisterPeer: {ApiVersion@0, PeerHandle@8} -> fire auth {ClientData@0, ClientHandle@8, status@16} */
static EOS_EResult EOS_CALL s_registerPeer(void* h,const void* o){
  LogLine("stub registerPeer"); (void)h;
  if(g_cbPeerAuth){ struct{void*cd;void*ch;int32_t st;}ci={g_cdAuth,*(void**)((char*)o+8),EOS_ACCCAS_LocalAuthComplete}; g_cbPeerAuth(&ci); LogLine("peer fired"); }
  return EOS_Success;
}
static EOS_EResult EOS_CALL s_unregisterPeer(void* h,const void* o){ LogLine("stub unregisterPeer"); (void)h;(void)o; return EOS_Success; }
static EOS_EResult EOS_CALL s_recvPeer(void* h,const void* o){ LogLine("stub recvPeer"); (void)h;(void)o; return EOS_Success; }

void* GetFakeHandle(void){
  if(!g_vt[10]){
    g_vt[0]=s_addMsgToServer; g_vt[1]=rem; g_vt[2]=s_addMsgToPeer; g_vt[3]=rem;
    g_vt[4]=s_addPeerAction;  g_vt[5]=rem; g_vt[6]=s_addPeerAuth; g_vt[7]=rem;
    g_vt[8]=s_addIntegrity;   g_vt[9]=rem; g_vt[10]=s_begin; g_vt[11]=s_end;
    g_vt[12]=s_poll; g_vt[13]=s_reserved; g_vt[14]=s_addExt; g_vt[15]=s_recvServer;
    g_vt[16]=s_getProtLen; g_vt[17]=s_protect; g_vt[18]=s_unprotect;
    g_vt[19]=s_registerPeer; g_vt[20]=s_unregisterPeer; g_vt[21]=s_recvPeer;
    g_obj.vt=g_vt; g_slot=&g_obj;
  }
  return &g_slot;
}
void* GetFakeObj(void){ LogLine("GetFakeObj"); GetFakeHandle(); return &g_obj; }
