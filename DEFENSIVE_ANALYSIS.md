# Defensive Analysis: `ntos_bot` Sample

Date: 2026-12-14
Scope: static review of all source in this folder (6 files, 1,777 lines). Nothing was compiled or executed.

## 1. Purpose and limits of this report

This report reads the sample from the defender's side: which technique classes it represents, why each one is a risk to a protected game client, and what the protection side must fix or redesign.

It deliberately does **not** contain corrections to the sample's evasion logic. Defects in the sample are described only as far as they matter for judging its threat value.

Two caveats apply to everything below:

- The claims about the anti-cheat's behaviour come from comments inside the sample ([ntos_bypass.c:1-24](ntos_bypass/src/ntos_bypass.c)). They were not verified against the real product.
- The sample is a low-fidelity specimen (section 5). Treat it as an illustration of technique classes, not as a faithful copy of a tool in circulation.

## 2. What the sample is

| Component | State | Role |
|---|---|---|
| `common/` | Implemented | Process lookup, module lookup, cross-process read/write, DLL injection |
| `ko_injector/` | Implemented | Console launcher: waits for the game, injects two DLLs, re-injects on restart |
| `ntos_bypass/` | Implemented, non-building | In-process DLL that tries to blind the anti-cheat |
| `ntos_bot/` | Empty | Intended automation logic (not present) |
| `ntos_engine/` | Empty | Intended engine layer (not present) |
| `scripts/` | Empty | — |

There is no build system, no configuration file, and no tests. The configuration struct ([ntos_common.h:165](common/ntos_common.h:165)) declares intended features that are never implemented: randomized movement, keystroke timing jitter, an "anti-ban" mode. These show intent, not capability.

## 3. Technique chain and why each step is a risk

Severity assumes a competent implementation of the same technique, not this sample.

### 3.1 Remote-thread DLL injection — severity: critical

Location: [ntos_common.c:122](common/ntos_common.c:122), driven by [ko_injector.c:112](ko_injector/src/ko_injector.c:112).

The injector opens the game process with write and thread-creation rights, writes a DLL path into it, and starts a remote thread at `LoadLibraryW`.

Why it is a risk: this is the entry point for everything else. Once foreign code runs inside the game process, it shares the address space with the anti-cheat's user-mode component and can read or alter anything that component does. Every later layer depends on this step succeeding.

What the defense must do:

- Deny the handle. A kernel driver registering object callbacks (`ObRegisterCallbacks`) can strip `PROCESS_VM_WRITE`, `PROCESS_VM_OPERATION` and `PROCESS_CREATE_THREAD` from handles that other processes open to the game. This is the single highest-value control against this sample.
- Observe thread creation. A thread-creation callback sees threads whose creator is a different process; a start address equal to `LoadLibraryW` / `LoadLibraryA` / `LdrLoadDll` is a strong signal.
- Observe image loads. An image-load callback (kernel) or `LdrRegisterDllNotification` (user mode) reports every DLL mapped into the process. Compare against an allowlist of expected, signed modules.
- Close the startup window. The sample waits five seconds after the process appears ([ko_injector.c:298](ko_injector/src/ko_injector.c:298) defaults). Protection must be active before the game process is reachable, not after initialization finishes.

### 3.2 Module hiding by API hook — severity: high

Location: [ntos_bypass.c:209](ntos_bypass/src/ntos_bypass.c:209) (filter), [ntos_bypass.c:249](ntos_bypass/src/ntos_bypass.c:249) (hook install).

The DLL overwrites the entry of a module-enumeration API with a jump to its own filter, which removes its DLL names from the result.

Why it is a risk: any check that asks the operating system "what is loaded here?" through that one API receives a falsified answer. A defense built on a single enumeration path is blind after this step.

What the defense must do:

- Stop trusting one view. Enumerate through independent sources and compare them: the loader's module lists in the PEB, the virtual-memory map (`NtQueryVirtualMemory`, image-backed regions and their section names), and the kernel's view of the process. A module present in one view and absent in another is a detection in itself.
- Verify the APIs before using them. Compare the first bytes of the system functions the anti-cheat depends on against the on-disk image. A jump at a function entry that lands outside any known module is a direct indicator.
- Prefer direct system calls or kernel-side queries for security-relevant questions, so user-mode hooks have nothing to intercept.

### 3.3 Patching the anti-cheat's own code — severity: critical

Location: [ntos_bypass.c:389](ntos_bypass/src/ntos_bypass.c:389), [ntos_bypass.c:650](ntos_bypass/src/ntos_bypass.c:650).

The DLL searches the anti-cheat module for short byte sequences and overwrites what it finds with no-op instructions, aiming at process checks, integrity checks and name checks.

Why it is a risk: it targets the classic weak point of client-side protection, a check whose result is consumed by one conditional branch. Remove that branch and the check still runs but nothing acts on it.

What the defense must do:

- Verify code integrity continuously, from several independent places, at unpredictable times. One checksum routine is one more thing to patch.
- Bind the result to the server. A server-issued challenge that requires hashing a server-chosen range of the client's code cannot be answered correctly from patched memory without significantly more work.
- Remove single points of failure. Check results should feed later computations (keys, session tokens, heartbeat content) instead of ending in a lone `test` / conditional jump.
- Check from the kernel as well, where an in-process DLL cannot reach.

### 3.4 Silencing driver communication — severity: high

Location: [ntos_bypass.c:475](ntos_bypass/src/ntos_bypass.c:475).

The DLL tries to remove the call the user-mode component uses to talk to the kernel driver.

Why it is a risk: if the driver's findings travel through a user-mode call, silencing that call silences the driver. If silence is treated as "nothing to report", the attack succeeds without touching the kernel at all.

What the defense must do:

- Make silence a failure. The driver should produce periodic tokens that the game server validates. Missing, stale or replayed tokens end the session.
- Authenticate and sequence the channel, so the user-mode side cannot fabricate driver responses.

### 3.5 Tampering with the packet send path — severity: medium

Location: [ntos_bypass.c:515](ntos_bypass/src/ntos_bypass.c:515), [ntos_bypass.c:552](ntos_bypass/src/ntos_bypass.c:552).

The DLL looks for the network send routine and writes bytes into it, with the stated goal of disturbing packet-timing analysis.

Why it is a risk: locating the send routine is the first step toward sending game actions without user input. The declared configuration fields (randomized delays, movement wander) show the intent to make automated play look human.

What the defense must do:

- Keep the authority on the server: validate rates, ranges, cooldowns and movement server-side regardless of what the client claims.
- Detect automation by behaviour over long windows (session length, reaction-time distributions, path repetition), not by fixed inter-packet timing alone. Simple jitter defeats fixed-timing rules.
- Cover the send routine with the same integrity checks as the anti-cheat code.

### 3.6 Memory disguise and maintenance thread — severity: medium

Location: [ntos_bypass.c:677](ntos_bypass/src/ntos_bypass.c:677), [ntos_bypass.c:828](ntos_bypass/src/ntos_bypass.c:828).

The DLL changes its own page protections to resemble an ordinary module, and starts a thread that re-applies patches every 30 seconds.

What the defense must do:

- Reconcile executable memory with the module list. Every executable region should map to an expected, signed image.
- Enumerate threads and resolve start addresses and call stacks. A thread that starts or runs outside the allowlisted modules is a strong signal.
- Expect re-patching. A defense that restores its code once is defeated by a loop; detection has to be reported, not only repaired.

## 4. Where the defensive approach must change

These are the structural lessons, in priority order.

1. **From user-mode trust to kernel-enforced boundaries.** Every technique in the sample operates from user mode and needs a writable handle or in-process execution. Handle stripping and image-load control in the kernel remove the foundation of the whole chain.
2. **From single-view checks to cross-view comparison.** Any question answered by one API can be answered falsely by one hook.
3. **From local verdicts to server-bound evidence.** A check that decides locally can be patched locally. Evidence the server validates cannot be faked by removing a branch.
4. **From "no report means clean" to "no report means failure".** Heartbeats with freshness guarantees turn silencing into a detectable event.
5. **From name and signature matching to behaviour.** File names, strings and window titles change with one rebuild. Handle rights, remote threads, modified code and unbacked executable memory do not.
6. **From client-side judgement of gameplay to server authority.** Automation is ultimately a gameplay-pattern problem and has to be judged where the client has no influence.

## 5. Threat value of this specific sample

Low. Reasons, stated without repair guidance:

- It does not build as written (mixed language constructs, incorrect types and constants).
- The byte sequences it searches for are generic compiler output rather than signatures derived from the real target, so they would not reliably locate the intended code.
- Several layers are stubs: the module "hiding" pass ([ntos_bypass.c:598](ntos_bypass/src/ntos_bypass.c:598)), configuration parsing ([ntos_bypass.c:714](ntos_bypass/src/ntos_bypass.c:714)) and cleanup ([ntos_bypass.c:800](ntos_bypass/src/ntos_bypass.c:800)) do nothing.
- The automation component, the part that would actually play the game, does not exist.
- Nothing touches the kernel. A working driver-side control sees the entire chain.

Consequence for the defender: do not tune detections to this sample's bytes or names. Use it to confirm that each technique class in section 3 is covered.

## 6. Detection content

### 6.1 Behavioural signals (durable)

| Signal | Source |
|---|---|
| Foreign process opens the game with write / thread-creation rights | Kernel object callback |
| Thread created in the game by another process | Kernel thread-creation callback |
| Thread start address at a library-loading function | Thread enumeration |
| Image mapped into the game that is not on the allowlist or not signed | Image-load notification |
| Entry bytes of a system function differ from the on-disk image | In-process and kernel integrity scan |
| Anti-cheat or game code section differs from its reference hash | Integrity scan, server challenge |
| Module visible in the memory map but absent from loader lists, or the reverse | Cross-view comparison |
| Thread executing outside allowlisted modules | Stack walk |
| Game process opens a write-capable handle to itself | Handle telemetry |
| Driver heartbeat missing or stale while the session stays active | Server |

### 6.2 Static indicators (weak, trivially changed)

- File names: `ko_injector.exe`, `ntos_bypass.dll`, `ntos_bot.dll`, `ko_bot.ini`
- Strings: `KO Bot Injector v1.0`, `by Botum`, `[*] Searching for X3S.exe...`, `[+] Bypass DLL injected successfully.`
- Command-line switches: `--game=`, `--root=`, `--bypass=`, `--bot=`, `--once`, `--quiet`, `--delay=`

Use these for triage and hunting only.

## 7. Risks of handling the sample

- Building and running it against a live service breaches that service's terms and can lead to account and hardware bans.
- A build that did run would modify system-library code inside the target process and write to arbitrary addresses, which makes crashes and data corruption in that process likely.
- Tools of this category are frequently redistributed with added malware. Any binary obtained elsewhere under these names should be treated as hostile.

For lab work: isolated virtual machine, no real accounts, a test or private environment you are authorized to use, and snapshots before each run.

## 8. Prioritized actions for the protection side

| # | Action | Addresses |
|---|---|---|
| 1 | Strip dangerous access rights from handles to the game process (kernel) | 3.1, and through it 3.2–3.6 |
| 2 | Allowlist and report image loads and remote thread creation | 3.1 |
| 3 | Driver heartbeat validated by the server; missing heartbeat ends the session | 3.4 |
| 4 | Multi-site, randomized, server-challenged code integrity for anti-cheat and send path | 3.3, 3.5 |
| 5 | Cross-view module and executable-memory reconciliation | 3.2, 3.6 |
| 6 | Entry-point integrity of system functions the anti-cheat relies on | 3.2 |
| 7 | Server-side behavioural detection of automation | 3.5 |
| 8 | Activate protection before the game process becomes reachable | 3.1 |

## 9. Not verified

- Whether the real anti-cheat performs the checks the sample's comments attribute to it.
- Which of the controls in section 8 the real product already has.
- Runtime behaviour of any kind; this review was static only.
