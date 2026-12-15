# KMA — Knight Online Game Helper

A C-based DLL injection tool for the game Knight Online. Reads game memory (player position, HP, status) and sends game packets using the game's own functions.

## What it does

- **Memory scanning:** Reads player position, HP/MP, target, inventory, party members, and pet data from the game client process.
- **Auto-battle:** Finds nearby monsters, attacks them, and casts skills based on hotkey configuration (F1–F12).
- **Auto-pot:** Consumes HP/MP potions when stats fall below configured thresholds.
- **Auto-loot:** Picks up dropped items when loot is available.
- **Party management:** Shares buffs with party members when acting as party leader.
- **Pet control:** Calls and follows the pet, manages pet commands.
- **Movement:** Wandering mode and targeted movement.

## Project Structure

```
ntos_bot/
├── common/                       — Shared utilities (process lookup, memory read/write, DLL injection)
│   ├── ntos_common.h             — Types, constants, enums
│   └── ntos_common.c
├── ko_injector/                  — Standalone injector (EXE)
│   ├── include/ko_injector.h
│   ├── src/ko_injector.c
│   └── ko_injector.vcxproj
├── ntos_engine/                  — Network protocol handler (DLL)
│   ├── include/netproto.h
│   ├── src/netproto.c
│   └── ntos_engine.vcxproj
├── ntos_bot/                     — Bot engine (DLL)
│   ├── include/ntos_bot.h
│   ├── src/ntos_bot.c
│   └── ntos_bot.vcxproj
├── ntos_auto_launcher/           — Auto game launcher (EXE)
│   ├── src/auto_launcher.c
│   └── ntos_auto_launcher.vcxproj
├── ntos_bypass/                  — Anti-cheat bypass (archive, not built by default)
│   ├── include/ntos_bypass.h
│   ├── src/ntos_bypass.c
│   └── ntos_bypass.vcxproj
├── scripts/                      — Helper scripts
│   ├── inject.bat                — Manual deployment
│   └── config_check.bat
├── ntos_bot.sln                  — Visual Studio Solution
├── build.bat                     — Build script
├── system.cfg                    — Bot configuration
└── README.md
```

## Build

Requires Visual Studio 2019 or 2022 with Win32 platform.

```batch
build.bat
```

Or open `ntos_bot.sln` in Visual Studio, select **Release | Win32**, and **Build → Build Solution**.

## Output

- `ko_injector\Release\launcher.exe` — Standalone injector
- `ntos_engine\Release\netproto.dll` — Network protocol handler
- `ntos_bot\Release\ntosext.dll` — Bot engine
- `ntos_auto_launcher\Release\auto_launcher.exe` — Auto game launcher

## Usage

### Auto-Launcher (recommended)
```batch
ntos_auto_launcher.exe --game="C:\NTTGame\KnightOnlineEn\X3S.exe"
```

### Manual deployment
```batch
scripts\inject.bat
```

### Manual injection
1. Start the game (X3S.exe)
2. Run `ko_injector.exe`
3. Select DLLs and inject

## Configuration (system.cfg)

```ini
[General]
enabled=1
gamePath=C:\NTTGame\KnightOnlineEn\X3S.exe
gameRoot=C:\NTTGame\KnightOnlineEn
scanInterval=500
actionDelay=150

[Combat]
autoAttack=1
autoSkill=1
autoDoubleAttack=0
meleeMode=1
aggroRange=3.0
skillRange=5.0
maxLevelDiff=5

[Loot]
autoLoot=1
lootRange=2.0

[Pot]
autoPot=1
hpPotPercent=50
mpPotPercent=30
hpPotId=1001
mpPotId=1002

[Pet]
autoPet=1
petFollowing=1

[Party]
autoParty=1
buffShare=1

[Movement]
autoMove=1
wanderMode=0

[Hotkeys]
; F1-F12 assigned to skill IDs
hotkeyF1=1
hotkeyF2=2
; ... F3-F12
```

## Troubleshooting

| Problem | Solution |
|---------|----------|
| X3S.exe not found | Make sure the game is running |
| DLL injection fails | Run as administrator |
| Bot not working | Check system.cfg settings |
| Game crashed | Game updated, offsets may need updating |
| Build error | Use VS 2019/2022 with Win32 platform |
