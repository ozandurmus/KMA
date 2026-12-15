# KMA — Knight Online DLL Enjeksiyonlu Otomasyon Botu

Knight Online oyun istemcisine DLL enjekte ederek otomatik oynayan bir bot.
Anti-cheat (Xigncode3 / xhunter1.sys) atlatma bileşenleri içerir.

## 📁 Proje Yapısı

```
ntos_bot/
├── common/                      — Paylaşılan API
│   ├── ntos_common.h            — Türler, sabitler, enum'lar
│   └── ntos_common.c            — Process bul, bellek oku/yaz, DLL inject
├── ko_injector/                 — Injector (EXE)
│   ├── include/ko_injector.h
│   ├── src/ko_injector.c
│   └── ko_injector.vcxproj
├── ntos_bypass/                 — Anti-cheat Bypass (DLL)
│   ├── include/ntos_bypass.h
│   ├── src/ntos_bypass.c
│   └── ntos_bypass.vcxproj
├── ntos_engine/                 — Motor API (YENİ!)
│   ├── include/ntos_engine.h    — Protocol, compression, XOR
│   ├── src/ntos_engine.c        — SendPacket, state, checksum
│   └── ntos_engine.vcxproj
├── ntos_bot/                    — Bot Motoru (DLL)
│   ├── include/ntos_bot.h       — Bot yapılandırma, genel API
│   ├── src/ntos_bot.c           — Tek birleşik dosya (3 part → 1)
│   └── ntos_bot.vcxproj
├── ntos_auto_launcher/          — Otomatik Başlatıcı (EXE)
│   ├── src/ntos_auto_launcher.c
│   └── ntos_auto_launcher.vcxproj
├── scripts/                     — Yardımcı scriptler
│   ├── inject.bat               — Manuel enjeksiyon
│   └── config_check.bat         — Yapılandırma kontrolü
├── ntos_bot.sln                 — Visual Studio Solution
├── build.bat                    — Tek tıkla derleme (v2.0)
├── system.cfg                   — Bot yapılandırma
└── README.md
```

## 🔧 Yenilikler (v2.0)

### ntos_engine.dll — Yeni Modül
- **Protocol Header:** Oyun paket protokolü yapısı
- **SendPacket:** Oyunun kendi gönderme fonksiyonunu kullanarak packet gönderim
- **Engine Info:** SendFunc, RecvFunc, sequence number otomatik bulma
- **Compression:** Oyun LZSS-benzeri packet sıkıştırma
- **XOR Encryption:** Basit XOR packet şifreleme
- **Checksum:** Oyun custom hash hesabı
- **Game State:** Oyuncu pozisyon, HP, MP, isim okuma

### ntos_bot.c — Birleştirildi
- 3 parça → 1 dosya (kopya değişken yok)
- C++ lambda → static fonksiyon (C'de derlenir)
- Config alanları common.h ile uyumlu:
  - `hotkeys` → `skillHotkeys`
  - `aggroRange` → `minAggroRange`
  - `hpPotPercent` → `potHPPercent`
  - `mpPotPercent` → `potMPPercent`
- `extern static` hataları düzeltildi
- Buffer overflow kontrolleri eklendi

### Auto-Launcher
- Oyun başlat → bekle → bypass inject → bot inject → izle → yeniden başlat

## 🎯 Anti-cheat Bypass (7 Katman)
1. EnumProcessModules hook — DLL gizleme
2. X3 Memory Scanner NOP — imza taramaları pas geçme
3. xhunter1.sys patch — kernel driver kontrolleri devre dışı
4. SendPacket masking — bot packet'ları gizle
5. Process enumeration hide — görünmezlik
6. Process name hijack — X3S.exe adını koru
7. Memory protection — bellek koruma

## 🎮 Bot Özellikleri
- **Inline Hook:** X3 fonksiyonlarına gizli hook
- **Pot System:** Otomatik HP/MP pot kullanımı
- **Attack System:** Mob seçme, skill atma, otomatik savaş
- **Loot System:** Düşen eşyaları otomatik toplama
- **Party System:** Party yönetimi, buff paylaşımı
- **Pet System:** Pet çağırma, takip, komutlar
- **Hotkey System:** F1-F12 ile skill kontrolü
- **Movement:** Wander, hedefe hareket
- **Engine Integration:** X3 protokol okuma/yazma

## 🔨 Derleme

### Gereksinimler
- Visual Studio 2019 veya 2022
- Windows SDK
- Win32 API

### Derle
```batch
build.bat
```

### Manuel Derle
```
1. ntos_bot.sln'i Visual Studio'da aç
2. Configuration: Release, Platform: Win32 seç
3. Build → Build Solution
```

## 📦 Çıktı (5 Modül)
- `ko_injector\Release\ko_injector.exe`
- `ntos_bypass\Release\ntoskrnl-ext.dll`
- `ntos_engine\Release\netproto.dll`
- `ntos_bot\Release\ntosext.dll`
- `ntos_auto_launcher\Release\auto_launcher.exe`

## 🚀 Kullanım

### Yöntem 1: Auto-Launcher (Önerilen)
```batch
ntos_auto_launcher.exe --game="C:\NTTGame\KnightOnlineEn\X3S.exe"
```

### Yöntem 2: Enjeksiyon Scripti
```batch
scripts\inject.bat
```

### Yöntem 3: Enjectordan El ile
1. X3S.exe'yi başlat
2. ko_injector.exe'yi çalıştır
3. DLL'leri seç ve enjekte et

## ⚙️ Yapılandırma (system.cfg)

```ini
[General]
enabled=1
stealth=1
scanInterval=500
actionDelay=150

[Combat]
autoAttack=1
dualWield=0
autoMount=0
minAggroRange=3.0
maxTargetLevelDiff=5

[Loot]
autoLoot=1
lootRange=2.0
warpToTown=1

[Pot]
autoPot=1
potHPPercent=50
potMPPercent=30

[Party]
autoParty=1
autoBuff=1
autoPet=1

[Movement]
randomMovement=1
wanderAngle=30.0
```

## 🐛 Sorun Giderme

| Sorun | Çözüm |
|-------|-------|
| X3S.exe bulunamadı | Oyun açık mı kontrol et |
| DLL enjeksiyonu başarısız | Admin olarak çalıştır |
| Bot çalışmıyor | system.cfg'yi kontrol et |
| X3 banladı | Stealth modu + engine.dll ekle |
| Oyun çöktü | X3 güncellendi, offset'leri güncelle |
| Build hatası | VS 2019/2022 + Win32 platform seç |

## 📜 Versiyon Geçmişi

- **v2.0** — ntos_engine modülü, birleşik ntos_bot.c, yapılandırma fix'leri
- **v1.0** — İlk sürüm: 7 katlı bypass, bot motoru, auto-launcher

---
**by Botum — 2024**
