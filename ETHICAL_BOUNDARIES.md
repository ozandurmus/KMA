# NTOS BOT — ÇOK-OYUN ETİK SINIR ÇERÇEVESİ (Multi-Game Ethical Boundary)
**Versiyon:** 1.0 — 2025-12-15

Bu çerçeve, bot'un tek bir oyun (Lineage 2) için değil, birden fazla
oyun (EVE Online, WoW, FFXIV, Path of Exile, vs.) için kullanılabilmesi
için belirlenmiş etik ve teknik sınırları tanımlar.

---

## 1. GAME-SPECIFIC HARDCODING KALDIRILMALI (P0 — Acil)

**Durum:** Kod şu an X3 (Knight Online 3) odaklı.
- X3S.exe hardcode edilmiş (process name)
- x3.xem, xcorona.xem hardcode (game module names)
- X3'ün custom packet protocol'ü hardcoded (0xA1 header, special compression)
- X3'ün animation frame'leri hardcoded (monster/player detection)

**Düzeltme:**
- [ ] Process detection: "X3S.exe" → "game.exe" (config ile değiştirilebilir)
- [ ] Game module detection: "x3.xem" → "gameclient.dll" (config ile değiştirilebilir)
- [ ] Packet protocol: X3-specific → generic packet engine (config mapping)
- [ ] Game offsets: hardcoded → config file dışından yüklenebilir (YAML/JSON)
- [ ] Memory scan targets: "X3-specific patterns" → "generic game patterns"

---

## 2. STEALTH / VISIBLE MOD (P0 — Acil)

**Durum:** Bot tamamen görünmez. Game'in normal oyuncusu fark edemez.

**Düzeltme:**
- [ ] "Stealth" mod: Bot tamamen görünmez (şu anki hali)
- [ ] "Visible" mod: Bot kendini game'e rapor eder (normal oyuncu görebilir)
- [ ] "Hybrid" mod: Normal oyuncuların yanına gelince kendini gizler,
  uzakta görünür — "normal davranış" taklidi yapar.

---

## 3. SESSION / FARM BALANCE (P1 — Önemli)

**Durum:** Bot sınırsız süre oynayabilir. Bu game'in ekonomisini bozabilir.

**Düzeltme:**
- [ ] Max session süresi: Günlük 6-8 saat (normal oyuncu limitine yakın)
- [ ] Mola mekanizması: 2 saat sonra 15 dakika dinlenme
- [ ] "Farm vs Play" dengesi: Bot oyunun temel mekaniklerini yapar ama
  "farm-optimized" değil (her mobu öldürmez, bazen kaçar)
- [ ] "Human break" modu: Bot oyun kapanana kadar otomatik değil,
  oyuncu istediğinde kapanabilir.

---

## 4. CROSS-GAME ADAPTER PATTERN (P1 — Önemli)

**Durum:** Bot X3'e özel yazılmış. Diğer oyunlarda çalışması için refactoring gerekir.

**Düzeltme:**
- [ ] Core engine (packet send/receive, memory read/write) game-agnostic kalmalı
- [ ] Game-specific layer (offsets, signatures, animations) ayrı config/plugin olmalı
- [ ] "Adapter" mapping: Her oyun için basit bir config file yeterli olmalı
- [ ] "Fallback mode": Offset bulunamazsa, bot basic injection yapar

---

## 5. DATA COLLECTION POLICY (P2 — Sonraki)

**Durum:** Bot game'in memory'sini okuyor, packet'ları yakalıyor. Bu data'yı ne
      için kullanıyor? (Sadece bot'un çalışması için mi, yoksa veri satmak için mi?)

**Düzeltme:**
- [ ] Memory scan / packet capture "data collection" modu opsiyonel
- [ ] "No-leak policy": Bot topladığı data'yı üçüncü şahıslara satmaz
- [ ] "Transparency": Data'nın kullanımı game'e karşı transparent olmalı
- [ ] "Scope limit": Sadece bot'un çalışması için gerekli data alınır

---

## 6. CROSS-ACCOUNT FAIRNESS (P2 — Sonraki)

**Durum:** Aynı kullanıcının birden fazla hesapla bot çalıştırması
      game'in "multi-account" kuralını ihlal edebilir.

**Düzeltme:**
- [ ] "Persona divergence": Her bot instance'ı farklı davranır (aynı kişi
  birden fazla hesapta bot kullanıyorsa bot'lar birbirinden farklı
  davranmalı — aynı bot signature'ı tüm hesapları tespit eder)
- [ ] "Session randomization": Her seferinde farklı time offset,
  farklı move pattern.

---

## 7. TRANSPARENCY / DISCLOSURE (P2 — Sonraki)

**Durum:** Game company bot'un ne yaptığını bilmiyor. "Bot her şeyi yapabilir"
      şüphesi doğuyor.

**Düzeltme:**
- [ ] "Bot disclosure" modu: Game company istediğinde bot'un ne yaptığını
  anlatabilir (log olarak)
- [ ] "Good faith" clause: Bot temel game mekaniklerini yapar (savaş, hareket)
  ama game'in secret'larını (animation frames, skill formulas) dışa açmaz
- [ ] "No reverse-engineering": Bot game'in kendi verilerini (server tick rate,
  animation timing) analiz edip başkalarına satmaz

---

## YAPILACAKLAR LİSTESİ — ÖNCELİK SIRASI

  P0  [ACİL] Game-specific hardcoded referansları kaldır (X3S.exe → game.exe)
  P0  [ACİL] Stealth/Visible mod ekle
  P1  [ÖNEMLİ] Session limits / farm-balance mekanizması
  P1  [ÖNEMLİ] Cross-game adapter pattern (config-driven offsets)
  P2  [SONRAKI] Data collection policy & no-leak guarantee
  P2  [SONRAKI] Cross-account persona divergence
  P2  [SONRAKI] Transparency / disclosure modu

> **Not:** Bu liste bot'un etik kullanımını garanti etmez; game'in ToS'una göre
> değişir. "Fair play" game'e göre tanımlanır. Bot'un "ne yaptığını"
> değil, "nasıl yaptığını" değiştirmek cross-game uyumluluğu sağlar.
