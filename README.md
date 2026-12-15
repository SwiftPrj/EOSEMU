# RESEARCH.md — State of the project and complete reverse-engineering record

Last updated: 2026-12-14
Status: **null-client path exhausted; server-side rejection confirmed; launcher reimplementation identified as next step.**

This document is the full record of what has been established about the EOS anti-cheat client interface, the game's use of it, the wire protocol as observed, and the service layer that sits underneath. It exists so the work is not lost and so anyone continuing has the map rather than re-deriving it.

Nothing here is speculative unless labelled as such.

---

## 1. Summary

The emulator reaches the main menu and completes a full anti-cheat handshake with the server. The server answers three times, echoes the client's final message, then drops the session within ~0.7–3.3 s. The game shows `ANTI-CHEAT CLIENT PROTECTION NOT ACTIVE (NULLCLIENT)` and returns to the menu.

A control run with real EAC installed and no proxy modification **stays in the server indefinitely**. That settles the central question: the server refuses a client that is not backed by the real engine, and no amount of interface-level emulation changes that.

The engine cannot start on this machine, and the reason is now understood: the service does not ship its driver, it decrypts it out of a shared memory section created by the launcher. Started any other way it exits immediately with `ERROR_INVALID_PARAMETER` and no driver ever registers.

---

## 2. What works

| Capability | State |
|---|---|
| Launch without EAC | Yes |
| Reach the main menu | Yes |
| Join a server, load the map, reach team selection | Yes |
| Complete the anti-cheat handshake | Yes — 4 client messages, 4 server responses |
| Survive the post-handshake check | No |
| Run with real EAC | Yes, indefinitely |

---

## 3. Proxy architecture

`EOSSDK-Win64-Shipping.dll` is replaced by a shim that:

1. Loads the original, renamed `EOSSDK_real.dll`, from its own directory.
2. Re-exports every original export by ordinal via a generated `.def`, all as forwarders, except the AC getter.
3. Implements the getter itself.
4. Installs a logging vtable shim on the object the getter returns.

Export forwarding must preserve ordinals exactly. The game imports by ordinal and a missing entry fails module load.

### Getter

```c
void* EOS_Platform_GetAntiCheatClientInterface(void* platform)
{
    obj = *(void**)platform;              /* handle -> platform object */
    real = real_getter(platform);         /* returns &obj->0x250, or NULL   */
    if (real) { install_hooks(*(void**)real); return real; }
    return fake_handle();                 /* fallback chain                 */
}
```

### Vtable shim

The object's vtable pointer lives at `[obj]` and every export re-reads it, so a copy with wrappers is non-invasive and reversible. Slots `0x00`, `0x50`, `0x58`, `0x60`, `0x78`, `0x80`, `0x88`, `0x90` are wrapped; each wrapper logs and forwards to the saved original.

### Fallback chain

`handle -> *handle = obj -> *obj = table -> table[slot]`, with the handle being a pointer to a slot that holds the object. Every prior attempt that put a table where the object belongs faulted at the export prologue, which is:

```
MOV RCX,[RCX]
MOV RAX,[RCX]
JMP [RAX+slot]
```

---

## 4. Interface layout (EOSSDK 1.17.0.0)

The AC interface pointer is stored at `platform + 0x250`.

| Offset | Method | Implementation (null client) |
|---|---|---|
| `0x00` | AddNotifyMessageToServer | `0x1803AEE10` |
| `0x08` | RemoveNotifyMessageToServer | |
| `0x10` | AddNotifyMessageToPeer | |
| `0x20` | AddNotifyPeerActionRequired | |
| `0x30` | AddNotifyPeerAuthStatusChanged | |
| `0x40` | AddNotifyClientIntegrityViolated | |
| `0x50` | BeginSession | `0x1803B0940` |
| `0x58` | EndSession | `0x1803B1B30` |
| `0x60` | PollStatus | `0x1803B1DB0` |
| `0x68` | unaccounted | `0x1803B22A0` |
| `0x70` | AddExternalIntegrityCatalog | |
| `0x78` | ReceiveMessageFromServer | `0x1803B26A0` |
| `0x80` | GetProtectMessageOutputLength | `0x1803B2B10` |
| `0x88` | ProtectMessage | `0x1803B2C40` |
| `0x90` | UnprotectMessage | `0x1803B2E30` |
| `0x98` | RegisterPeer | `0x1803B2FF0` |
| `0xA0` | UnregisterPeer | `0x1803B33E0` |
| `0xA8` | ReceiveMessageFromPeer | `0x1803B34B0` |

Slot `0x68` is never called by HLL.

### Argument conventions

- `BeginSessionOptions { ApiVersion@0, LocalUserId@8, Mode@0x10 }` — ApiVersion 3, Mode 1 for this game.
- `PollStatusOptions { ApiVersion@0, MessageBufferSize@4 }`, then out-status dword, then a 512-byte ANSI buffer as the fourth argument.
- `ReceiveMessageFromServerOptions { ApiVersion@1, DataLengthBytes@4, Data@8 }`.
- `MsgToServerInfo { ClientData@0, MessageData@8, LengthBytes@0x10 }`. The game copies from `MessageData+1` with `len-1`.

---

## 5. Platform integration

`EOS_Platform_Create` runs a subsystem init chain. Every slot from `+0x1F` to `+0x50` is NULL-checked and logs `<Name>Ptr` on failure. The AC subsystem is the one exception: `FUN_18055d6f0(platform, platform+0x4A)` is called at init line 1392 and its result is **never checked**.

`FUN_18055d6f0` has two silent gates that write NULL into `+0x250` with no log and no error:

1. The registry provider at `*(platform+0x90) + 0x120` returns false.
2. The stage-2 creation method returns false.

Nothing later requires `+0x250` to be non-NULL. The post-init orchestrator skips it when NULL; teardown never touches it; the getter returns NULL safely. A NULL here means only "subsystem absent".

---

## 6. The subsystem gate

`FAntiCheatClient::Init` (`0x1803B3700`–`0x1803B3D28`) calls `StartClientEngine`. On `0x2EE0` it checks the environment variable `EOS_USE_ANTICHEATCLIENTNULL`:

- Read through `FUN_1803B3EE0` → `FUN_1803A86D60`, a `GetEnvironmentVariableW` wrapper (IAT `0x180D993A8`, 128-wchar grow-and-retry buffer).
- Wide string. Compared case-insensitively against `L"1"` at `0x180E9A8F8`.
- Missing, empty, `"0"` or `"true"` all evaluate false.

**False:** the handle is detached (`vt+0x1A0`), an optional severity-5 log is emitted, `[this+0x2C8]` stays NULL, Init returns false, and `+0x250` is zeroed.

**True:** 0x358 bytes are allocated, the null client is constructed (`FUN_1803B8E90`, vtable `0x180E93FD0`) and stored at `[this+0x2C8]`.

The null client's own stubs: BeginSession returns `0x2EE0`, EndSession returns 0, AddNotify returns `0x12`, PollStatus returns `0x10`.

### Why the engine never starts here

`StartClientEngine` fails because the service cannot start. See section 10.

---

## 7. Status reporting and the notice

The game's only gate is the poll tick (`HLL+8AB370`, call at `HLL+8AB3DD`):

- `Options = {ApiVersion=1, MessageBufferSize=0x200}`
- out-status dword at `[rsp+0x238]`, 512-byte buffer at `[rsp+0x210]`
- **only** `TEST EAX,EAX / JNE skip` — the return must be 0
- the out-status dword is never read by the game
- "active" = `ret == 0` **and** `buffer[0] == '\0'`

With the engine absent the DLL early-outs at `[this+0x300]` with `0x12` and never fills the buffer, so the game can never see an active state.

The `NullClient` notice is produced by the status→notification mapper (`0x1804074EC`–`0x1804081ED`), a 13-entry jump table at `0x1804083A4` (`CMP EAX,0xC / JA default`). Status 12 builds `"Anti-cheat client protection not active (NullClient)"` (`0x180EA1908`) with client-message type 4 and enqueues via `FUN_180410B20`. The sibling `"(dummy client)"` string (`0x180E9B188`) is enqueued unconditionally by `FAntiCheatClientNull::Init`.

`EOS_EResult` names live near `0x180EC7DB8`; `0x2EE0` is `EOS_AntiCheat_ClientProtectionNotAvailable`.

---

## 8. Wire protocol as observed

Envelope, 24 bytes:

```
02 00 <type> 00 <seq lo> <seq hi> <14 zero bytes> <4 random bytes>
```

| Dir | Type | Length | Notes |
|---|---|---|---|
| S→C | `0B` | 24 | challenge, retransmitted |
| C→S | `13` | 24 | answer to `0B`; bytes 12–13 client-chosen |
| S→C | `23` | 24 | mirrors the client's bytes 12–13 |
| C→S | `47` | 24 | |
| S→C | `03` | 48 | body `18 00 00 00 01 00 00 00 B7 4C AC 05 06 00 00 00 0A 00 00 00 00 00 00 00` |
| C→S | `03` | 116 | integrity report |
| C→S | `07` | 24 | |
| S→C | `07` | 24 | byte-identical echo of the client's |
| — | — | — | silence, then teardown |

The null client's 116-byte report is mostly constant: `5C 00 00 00 01 00 00 00 3C 6C C9 FE 05 00 00 00 08 00 00 00 01 00 00 00` followed by zeros.

`ReceiveMessageFromServer` returns `12001` (`0x2EE1`) before BeginSession and 0 after.

The engine-side `0C` message uses a different 22-byte envelope: `0C 60 09 4C 10 60 AA 07 0E` + 12 bytes + `80 01`, built around the qword constant `0xAA60094C10600960`. The 12-byte body is engine output and high-entropy; the null client substitutes the static block `06 00 00 00 0A 00 00 00 00 00 00 00`.

---

## 9. Game-side contract (HLL)

| Site | Address |
|---|---|
| Begin driver | `HLL+8AB260`, `BeginSession({3, id, 1})` at `+8AB2DA` |
| End driver | `HLL+8AB320`, `EndSession({1})` at `+8AB359` |
| Poll tick | `HLL+8AB370` |
| Manager | `HLL+8BB6B0` |

The BeginSession return value is ignored. No timer exists anywhere in the static AC path — the only timeout-like constant is `0x7FFFFFFF` in the notification dequeue. Nothing resets a grace period because none is implemented.

A `noeac` command-line flag skips the whole cluster.

---

## 10. Service layer

Installed at `C:\Program Files (x86)\EasyAntiCheat_EOS\`:

| File | Size | Note |
|---|---|---|
| `EasyAntiCheat_EOS.exe` | 1,043,896 | service binary, also the setup utility |
| `EasyAntiCheat_EOS.exe.bak` | 1,041,336 | earlier build |
| `EasyAntiCheat_EOS.sys` | 43,858,080 | kernel driver |

No `FileVersion` resource on any of the three.

Service is `WIN32_OWN_PROCESS`, `DEMAND_START`, `LocalSystem`.

Observed behaviour:

```
sc start EasyAntiCheat_EOS
  STATE: 3 STOP_PENDING, WIN32_EXIT_CODE 87 (ERROR_INVALID_PARAMETER)
  -> STOPPED within 5 s
driverquery | findstr /i easy      -> no match
sc query type= driver              -> no match
```

No driver is ever registered, so the payload is never mapped.

**Why:** the service does not ship the driver. It decrypts it out of a shared memory section that the launcher creates. Started any other way, the section is absent and it dies before reaching driver creation.

Documented launcher mechanism (external writeup, Apex-era, unverified here):

- Shared section `Global\EasyAntiCheat_EOSBin`, 96 MB, header magic 1, `section_size 0x6000000`, `buffer_capacity 0x80000`, protocol `0x10005`, then game PID, ack status, flags.
- Named events `EventModule`, `EventDriver`, `EventGame` driving a three-phase handshake.
- Driver image arrives in the section; `.eac` decryption uses CNG `BCryptDecrypt` with a chain transform applied backwards from `shared_mem+28`.
- Injection chain `KeStackAttachProcess` → `NtAllocateVirtualMemory` → `NtMapViewOfSection` → `NtProtectVirtualMemory` → `RtlCreateUserThread`.
- Driver is 41 MB VMProtect; the payload (`b.dll`) is manually mapped and never appears as a load event.
- Client/server traffic is AES-256-GCM with a session key and a **hardcoded 32-byte fallback** when the KDF fails. Cerberus validation is server-side only.

---

## 11. Why the emulator cannot finish

The handshake is answered and the server progresses it, so the protocol is compatible. What the null client cannot supply is what comes after: real ciphertext, a real integrity report, and attestation. The server echoes `07` — an acknowledgement of the last message it will accept — and then drops.

Additional evidence that content, not liveness, is the blocker: sending a synthetic `07` heartbeat every second produced no reply and did not extend the session.

---

## 12. Paths forward, ranked

**A. Reimplement the launcher.** Create `Global\EasyAntiCheat_EOSBin`, write the `.eac` payload, signal `EventModule`. Real service, driver and payload then run without `Launch_HLL.exe`, so the on-disk DLL hash check is bypassed and the proxy can stay installed. Needs the `.eac` format and the chain cipher, both documented above. Highest value, unblocks everything.

**B. Capture a real session with hooks installed.** Once A works, the engine provides ground truth: full message sequence, real ciphertext, real integrity report. Everything needed to finish the emulator.

**C. Implement GCM in the shim.** With the fallback key and the envelope layout, server messages become decryptable and replies encryptable. Requires A or B for verification.

**D. Fake the service.** Only worth it if A proves impossible: you inherit the IPC and still write the crypto.

---

## 13. Tooling

- Static: Ghidra on `EOSSDK_real.dll` (clean, no packing) and on `EasyAntiCheat_EOS.exe` (clean, x86). Driver is VMProtect — static alone is insufficient.
- Dynamic: x64dbg for IPC phase tracing; runtime dump of the mapped payload with headers rebuilt; Wireshark for ground truth.
- `EOS_Platform_Create` and the AC getter are the only two exports hooked. All others forward.

---

## 14. Reproduction

1. `EOSSDK-Win64-Shipping.dll` → `EOSSDK_real.dll`.
2. Build and place the proxy as `EOSSDK-Win64-Shipping.dll`.
3. `setx EOS_USE_ANTICHEATCLIENTNULL 1`, then a fresh shell.
4. `echo 686810 > steam_appid.txt` (bypass mode) and launch `HLL-Win64-Shipping.exe` directly.
5. Join a server.

Without the environment variable the subsystem is absent and the game aborts at login with "A network error has occurred."

---

## 15. Open questions

- Does the driver integrity-check `EOSSDK-Win64-Shipping.dll`, and does a mismatch produce a report or a kick?
- Exact `.eac` layout and where the launcher obtains it.
- Whether the payload's function pointers can be supplied without the real loader.
- Whether the 32-byte fallback key is present in this build and what selects it.
- Whether Cerberus rejects purely on attestation absence or on content mismatch.

---

## 16. Legal

Unaffiliated with Epic Games, EasyAntiCheat or Team17. No game files redistributed. Modifies a signed component; anti-cheat status is unverified.
