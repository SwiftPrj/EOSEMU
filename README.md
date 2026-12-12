<div align="center">

# eacemu

**An EasyAntiCheat (EOS) interface emulator for Hell Let Loose.**

Bypasses the null anti-cheat client that kills login when EAC is absent, restoring the main menu and server join.

![Platform](https://img.shields.io/badge/platform-Windows%20x64-0078D4?style=flat-square)
![Language](https://img.shields.io/badge/language-C-555?style=flat-square)
![EOSSDK](https://img.shields.io/badge/EOSSDK-1.17.0.0-2E2E2E?style=flat-square)
![Status](https://img.shields.io/badge/status-experimental-orange?style=flat-square)

</div>

---

## Contents

- [Status](#status)
- [How it works](#how-it-works)
- [Requirements](#requirements)
- [Build](#build)
- [Install](#install)
- [Logs](#logs)
- [Troubleshooting](#troubleshooting)
- [Reverse-engineering notes](#reverse-engineering-notes)
- [Roadmap](#roadmap)
- [Legal](#legal)

---

## Status

| Capability | State |
|---|---|
| Launch without EAC | Yes |
| Reach the main menu | Yes |
| Join a server | Yes |
| Complete EAC authentication | No |
| Survive past ~2 minutes in a match | No |

> **The server kicks you with `AUTHENTICATION TIMED OUT` after 1–2 minutes.** The server retransmits a 24-byte challenge and nothing answers it. The auth ticket is signed by EAC's service and a stub cannot mint one — this is the current ceiling of the project, not a bug.

---

## How it works

Hell Let Loose calls `EOS_Platform_GetAntiCheatClientInterface` during login. When EAC is not installed, the interface is `NULL`, `BeginSession` fails, and login aborts with *"A network error has occurred."*

This project replaces `EOSSDK-Win64-Shipping.dll` with a proxy that:

1. Re-exports **all 679 original exports by ordinal**, forwarding them to the untouched `EOSSDK_real.dll`.
2. Overrides two of them — `EOS_Platform_Create` and the AC getter — with hooks.
3. Returns a fabricated `EOS_AntiCheatClient` whose 22 vtable slots all report success.

### Handle indirection

EOS uses a two-level handle: the caller receives a pointer to a slot, dereferences it to reach an object, then reads that object's vtable. Both hops must be reproduced exactly or the game faults on the first call.

```mermaid
flowchart LR
    A[game code] -->|BeginSession| B[EOSSDK trampoline]
    B --> C["handle → *handle"]
    C --> D["object → vtable"]
    D --> E["vtable + slot offset"]
    E --> F[emulator stub]
    F -.->|EOS_Success| A
```

`EOS_Platform_Create` also writes the object into `platform + 0x250` directly. The getter alone is insufficient: EOS internals dereference that field during `Tick`, so a getter-only hook crashes with an access violation at `0x9`.

### Vtable layout

| Offset | Method | Offset | Method |
|---|---|---|---|
| `0x00` | AddNotifyMessageToServer | `0x58` | EndSession |
| `0x08` | RemoveNotifyMessageToServer | `0x60` | PollStatus |
| `0x10` | AddNotifyMessageToPeer | `0x68` | Reserved |
| `0x18` | RemoveNotifyMessageToPeer | `0x70` | AddExternalIntegrityCatalog |
| `0x20` | AddNotifyPeerActionRequired | `0x78` | ReceiveMessageFromServer |
| `0x28` | RemoveNotifyPeerActionRequired | `0x80` | GetProtectMessageOutputLength |
| `0x30` | AddNotifyPeerAuthStatusChanged | `0x88` | ProtectMessage |
| `0x38` | RemoveNotifyPeerAuthStatusChanged | `0x90` | UnprotectMessage |
| `0x40` | AddNotifyExternalIntegrityCatalog | `0x98` | RegisterPeer |
| `0x48` | RemoveNotifyExternalIntegrityCatalog | `0xA0` | UnregisterPeer |
| `0x50` | BeginSession | `0xA8` | ReceiveMessageFromPeer |

---

## Requirements

- Windows 10/11 x64
- Visual Studio 2022 (MSVC x64 toolchain)
- Hell Let Loose with EOSSDK **1.17.0.0**
- The original `EOSSDK-Win64-Shipping.dll` retained (renamed, never overwritten)

---

## Build

Generate the forwarder definitions from the real DLL:

```bat
gen_def.ps1
```

Then compile:

```bat
build.bat
```

Output is `EOSSDK-Win64-Shipping.dll` in the repo root.

> The `.def` is generated, not committed — ordinals shift between SDK builds.

---

## Install

1. Locate the game's `Binaries\Win64` directory.
2. Rename the existing DLL:

   ```
   EOSSDK-Win64-Shipping.dll  →  EOSSDK_real.dll
   ```

3. Copy the built `EOSSDK-Win64-Shipping.dll` into the same directory.
4. Launch `HLL-Win64-Shipping.exe` **directly**.

> Launching through Steam will fail at the launcher with `Unknown file version (EOSSDK-Win64-Shipping.dll)`. That is EAC's file-hash check, not a version check — spoofing the version resource to match exactly (`1.17.0.0`) does not satisfy it. Direct launch sidesteps the launcher.

### Uninstall

Delete the proxy and rename `EOSSDK_real.dll` back.

---

## Logs

The proxy writes a trace to:

```
C:\Users\<you>\Desktop\Programming\eacemu\eacemu.log
```

The path is hardcoded in `proxy.c` — change `logf_` if your layout differs. Delete the file between runs.

---

## Troubleshooting

| Symptom | Cause |
|---|---|
| `Create FAILED` | `EOSSDK_real.dll` missing or not beside the binary |
| Crash at address `0x9` | Getter hooked but `platform + 0x250` not populated |
| `A network error has occurred` | Proxy not loaded at all — check the filename |
| `Unknown file version` | Launched via Steam instead of the shipping exe |
| Immediate crash, no log | Architecture mismatch; rebuild as x64 |

---

## Reverse-engineering notes

Verified against the shipping 1.17.0.0 binary:

| Finding | Value |
|---|---|
| Getter dispatch | platform vtable `+0xE0` |
| Client instance | `platform + 0x250` (lazily created, zeroed at init) |
| Handle form | `&platform[0x250]` |
| Vtable size | 22 slots, `0x00`–`0xA8` |
| Calling convention | `EOS_CALL` = `__cdecl` |
| Auth status enum | `EOS_ACCCAS_LocalAuthComplete = 1` |
| Factory | `*(platform + 0x90) + 0x120` (EAC module create method) |

Struct layouts are taken from the public EOS 1.17 header, not the binary:

```c
ProtectMessageOptions   { int32_t ApiVersion; uint32_t DataLengthBytes; void* Data; uint32_t OutBufferSizeBytes; }
RegisterPeerOptions     { int32_t ApiVersion; void* PeerHandle; ... }
AddNotify*Options       { int32_t ApiVersion; }          /* ClientData and cb are separate params */
ClientAuthStatusChanged { void* ClientData; void* ClientHandle; int32_t ClientAuthStatus; }
```

Two findings are worth recording because they cost time:

- `AddNotifyMessageToServer`'s `outId` arrives as a garbage pointer (`0x7FF700000009`). The stub validates it with `VirtualQuery` and skips the write when it is not committed — writing unconditionally faults immediately.
- The AC message stream is bit-packed inside RakNet. `02 00 0B 00` never appears literally on the wire; a 2000-packet capture matched zero. Socket-level capture of the handshake is a dead end.

---

## Roadmap

- [ ] Answer the server challenge with a real EAC ticket
- [ ] Defeat the launcher hash check so Steam launch works
- [ ] Prefer a live EAC object when one exists, falling back to the emulator
- [ ] Remove the hardcoded log path
- [ ] Auto-detect the platform offset across SDK versions

---

## Legal

Unaffiliated with Epic Games, EasyAntiCheat, or Team17. No game files are redistributed. Use at your own risk — this modifies a signed component, so treat anti-cheat status as unverified.
