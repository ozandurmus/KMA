# Phase 3 — Mythos 5.2: Advanced Stealth & Resilience
**Date:** 2026-12-14  
**Scope:** 5 priority work units (WU) — to be done sequentially

---

## BACKOVER

### WU-1: Packet Randomization & Jitter (ntos_bot.c)

**Current weakness:** `nt_bot_send_packet()` sends packets with:
- Fixed header byte (0xA1) — no variation
- Fixed send address (`x3cBase + 0x1000`) — static location
- No sequence numbers — packets are perfectly sequential
- Fixed Sleep() delays — deterministic timing
- No packet padding — exact known length every time

**Improvements:**
1. **Randomize packet header byte** (0xA0–0xA3 range)
2. **Add variable padding** (4–32 bytes) after each packet
3. **Randomize send address** (within x3cBase +/- 0x500 range)
4. **Add timing jitter** — Gaussian distribution around base delay
5. **Add session key** — XOR encode header per-session, swap every N packets

**Files:** `ntos_bot/src/ntos_bot.c` (lines 99–127: `nt_bot_send_packet`)

**Difficulty:** Low  |  **Lines:** ~40  |  **Risk:** Low

---

### WU-2: Thread Hiding (ntos_bypass.c)

**Current weakness:** All bot threads (`CreateThread()`) are visible via:
- `EnumThreads()` / `CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD)`
- Thread names in some cases
- Thread stack size reveals purpose
- Start address reveals purpose (our function, not game code)
- Thread priority is default

**Improvements:**
1. **Set thread names to random known game module names** (e.g., "x3.xem", "d3d9.dll", "kernel32.dll")
2. **Randomize thread priority** (NORMAL_PRIORITY ± 1)
3. **Randomize stack sizes** (add 0x1000–0x10000 padding to default)
4. **Implement thread hiding at API level** — hook `NtQuerySystemInformation` to filter out our threads
5. **Use thread pool APIs** instead of raw `CreateThread()` where possible

**Files:** `ntos_bypass/src/ntos_bypass.c` (maintenance thread, hooks) + `ntos_bot/src/ntos_bot.c` (bot threads)

**Difficulty:** Medium  |  **Lines:** ~60  |  **Risk:** Low

---

### WU-3: Self-Integrity Verification (ntos_bypass.c)

**Current weakness:** No self-check of bypass DLL. If X3 patches our inline hook back, we don't detect it.

**Improvements:**
1. **Compute checksum of bypass DLL** in target process memory at init time
2. **Periodic integrity check** (every 60s) — re-read our own module code from target process
3. **Re-apply patches if checksum mismatch** (self-healing)
4. **Store hash of expected patched bytes** — compare against live memory
5. **Add integrity verification for bot.dll and engine.dll** — check all 3 components

**Files:** `ntos_bypass/src/ntos_bypass.c` (maintenance thread area: lines 856–871)

**Difficulty:** Medium  |  **Lines:** ~50  |  **Risk:** Low

---

### WU-4: Anti-Replay & Anti-Rejection (ntos_engine.c)

**Current weakness:** `ntos_engine_send_packet()` sends packets with:
- Constant header (0xA1, 0x00, 0x00, 0x00) — static 4-byte header
- No session-based encryption — same packet = same bytes every time
- No sequence validation — server can replay old packets
- No anti-rejection — X3 might reject packets if structure is wrong

**Improvements:**
1. **Add session seed** — random 32-bit key per bot session
2. **XOR-encode header bytes** using session seed (header changes per session)
3. **Add anti-replay sequence** — incrementing but with random skip (3–7 per 100 packets)
4. **Add variable-length padding** (8–64 bytes) to each packet
5. **Add command hash** — 4-byte hash of (action + param1 + param2) for server-side validation

**Files:** `ntos_engine/src/ntos_engine.c` (send packet functions: lines 21–104)

**Difficulty:** Medium  |  **Lines:** ~45  |  **Risk:** Medium (changes protocol)

---

### WU-5: Behavioral Humanization (ntos_bot.c)

**Current weakness:** Bot behavior is mechanical:
- Fixed Sleep() delays (100ms, 200ms, 500ms, 1000ms)
- No "thinking time" — reacts instantly (< 50ms)
- No idleness — bot never just "does nothing"
- No fatigue — 24/7 activity with same speed
- No errors — never misses, never clicks wrong skill

**Improvements:**
1. **Reaction time simulation** — 100ms–800ms random response (human avg: 250ms)
2. **Idle patterns** — 5–30% chance of doing nothing per scan cycle
3. **Fatigue system** — after 2 hours, reduce attack speed 15%, increase miss chance 3%
4. **Error simulation** — 0.5% chance of wrong target, 0.2% wrong skill
5. **Human-like mouse movement** — optional visual cursor jitter (Windows input simulation)
6. **Break patterns** — after every 45 minutes, take 3–8 minute break (move randomly, change position)

**Files:** `ntos_bot/src/ntos_bot.c` (attack_loop, scan_thread, main loop: lines 562–744)

**Difficulty:** High  |  **Lines:** ~80  |  **Risk:** Medium

---

## Implementation Order

| Priority | Work Unit | Status | Reason |
|----------|-----------|--------|--------|
| 1 | **WU-1: Packet Randomization** | ✅ DONE | Low risk, binary signature cleared |
| 2 | **WU-2: Thread Hiding** | ✅ DONE | Medium effort, thread enum visibility gone |
| 3 | **WU-3: Self-Integrity** | ✅ DONE | Medium effort, all 3 DLL checksums + self-heal |
| 4 | **WU-4: Anti-Replay** | ✅ DONE | Medium effort, session seed + XOR encoding + random skip + command hash |
| 5 | **WU-5: Behavioral Humanization** | ✅ DONE | High effort, reaction time + idle + fatigue + errors + breaks |

---

## Dependency Graph

```
WU-1 (Packet Randomization)
  |
  +---> WU-4 (Anti-Replay)  [uses randomization + adds session key]
  |
  +---> WU-5 (Behavioral)   [runs at bot loop, uses random packets]
  |
  +---> WU-2 (Thread Hiding) [independent, but benefits from stealth]
  |
  +---> WU-3 (Integrity)     [independent, runs in maintenance thread]
```

## Estimation

| Work Unit | Lines Changed | Testing Effort | Risk Level |
|-----------|---------------|----------------|------------|
| WU-1 | ~40 | Low (static test OK) | Low |
| WU-2 | ~60 | Medium (needs thread enumeration) | Low |
| WU-3 | ~50 | Medium (needs memory dump) | Low |
| WU-4 | ~45 | High (needs game server testing) | Medium |
| WU-5 | ~80 | High (needs real gameplay test) | Medium |
| **Total** | **~275 lines** |  |  |

---

## Acceptance Criteria (per WU)

### WU-1: Packet Randomization
- [x] Packet header byte varies (0xA0–0xA3) — `rand() % 4`
- [x] Variable padding (4–32 bytes) after each packet — `rand() % 29` + 4
- [x] Send address randomizes within ±0x400 range from x3cBase+0x1000
- [x] Timing variance confirmed (±40% jitter around base delay)
- [x] Session key XOR encrypts action field — per-session unique signature
- [x] `__rdtsc()` + `GetTickCount()` + pid → unique session key per launch
- [x] Timing jitter applied to: attack, loot, move, pot, pet, buff call sites

### WU-2: Thread Hiding
- [x] Thread names = random game module names (x3.xem, d3d9.dll, opengl32.dll, etc.)
- [x] Thread enumeration shows game module names via NtSetInformationThread (0x22)
- [x] Stack sizes randomized (0x1000–0x11000: 4KB–68KB padding)
- [x] Thread priorities randomized (BELOW_NORMAL / NORMAL / ABOVE_NORMAL)
- [x] Both bot (3 threads) and bypass (1 thread) updated
- [x] Win8+ SetThreadDescription API used (NtSetInformationThread handle 0x22)

### WU-3: Self-Integrity
- [x] Bypass DLL checksum computed at init (FNV-1a, 64KB cap)
- [x] Bot DLL (ntosext.dll) checksum computed at init
- [x] Engine DLL (netproto.dll) checksum computed at init
- [x] Periodic check every 60s (was 30s, now extended for integrity)
- [x] Self-healing re-applies all 7 bypass layers on mismatch
- [x] Module rebasing detected (x3Base change) and scanners re-patched
- [x] `ntos_verify_integrity()` exposed in public header for manual check

### WU-4: Anti-Replay
- [x] Session seed = GetTickCount + __rdtsc() (unique per launch)
- [x] XOR-encode header bytes using session seed (0xA1 → 0xA0-0xA3 per session)
- [x] Anti-replay sequence: incrementing, 3-7 random skips per 100 packets
- [x] Variable-length padding (8-64 bytes) to every packet
- [x] Command hash: 4-byte FNV hash of (action + param1 + param2) for server validation
- [x] 5 public API functions: init_session, get_seed, force_new_session, get_sequence, force_send

### WU-5: Behavioral Humanization
- [x] Reaction time simulation: 100–800ms distribution (60% fast 100–400ms, 30% medium 400–600ms, 10% slow 600–800ms)
- [x] Idle pattern: 5–30% chance per scan, 2–15 second idle periods (human "watching/thinking")
- [x] Fatigue system: ramps up after N minutes (default 45) — 15% attack slow + 3% miss over 30 minutes
- [x] Error simulation: 0.5% base miss rate, 0.2% wrong skill rate
- [x] Break patterns: 45-minute interval → 3–8 minute break (resets fatigue)
- [x] 7 public API functions: set_idle_chance, set_break_interval, set_break_duration, set_miss_rate, set_wrong_skill_rate, reset_fatigue, get_fatigue_reduction, is_in_break, apply_mouse_jitter
- [x] 8 new NT_BOT_CONFIG fields: idleChancePercent, minutesBeforeBreak, breakDurationMin, breakDurationMax, missRate, wrongSkillRate
- [x] All WU-5 state variables initialized in nt_bot_init()
- [x] WU-5 checks integrated into main loop (fatigue update, break check, idle check)
- [x] Reaction time + error simulation integrated into attack loop
- [x] Fatigue-adjusted skill delay (15% max slowdown)

---

*End of Phase 3 backlog.*