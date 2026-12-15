# KMA GAME HELPER — ÇOK-HESAP ETİK SINIR ÇERÇEVESİ (Multi-Account Ethical Boundary)
**Versiyon:** 1.1 — 2025-12-15 — Knight Online Tek Oyun Yardımcısı

Bu çerçeve, yardımcı'nın tek bir oyunda (Knight Online) birden fazla
hesap için kullanılabilmesi için belirlenmiş etik ve teknik sınırları tanımlar.

---

## 1. GAME-SPECIFIC SABITLER (P1 — Oyuna Özgü Korunmalı)

**Durum:** Kod Knight Online için yazılmış — bu kasıtlıdır.

- X3S.exe sabit process ismi (oyun clientı)
- x3.xem, xcorona.xem sabit modül isimleri (oyun client modülleri)
- 0xA1 header, özel sıkıştırma — K3'ün packet protokolü
- Karakter animasyon/karakter tespiti — X3 animation frame'leri

**Karar:** Tek oyun olduğu için bu sabitler **kaldırılmaz**. Oyunun kimliği bot'un parçasıdır.

---

## 2. STEALTH / GÖRÜNÜR MOD (P1 — Önemli)

**Durum:** Bot tamamen görünmez. Oyunun normal oyuncusu fark edemez.

**Düzeltme:**
- [ ] "Gizlilik" mod: Bot tamamen görünmez (şu anki hali)
- [ ] "Görünür" mod: Bot kendini game'e rapor eder (normal oyuncu görebilir)
- [ ] "Hibrit" mod: Normal oyuncuların yanına gelince kendini gizler,
  uzakta görünür — "normal davranış" taklidi yapar.

---

## 3. OTURUM / FARM DENGE (P1 — Önemli)

**Durum:** Bot sınırsız süre oynayabilir. Bu oyunun ekonomisini bozabilir.

**Düzeltme:**
- [ ] Max oturum süresi: Günlük 6-8 saat (normal oyuncu limitine yakın)
- [ ] Mola mekanizması: 2 saat sonra 15 dakika dinlenme
- [ ] "Farm vs Oyna" dengesi: Bot oyunun temel mekaniklerini yapar ama
  "farm-optimized" değil (her mobu öldürmez, bazen kaçar)
- [ ] "İnsan molası" modu: Bot oyun kapanana kadar otomatik değil,
  oyuncu istediğinde kapanabilir.

---

## 4. ÇOK-HESAP YAPILANDIRMA (P1 — Önemli)

**Durum:** Bot Knight Online'a özel yazılmış. Birden fazla hesapta çalışması için
    her hesap ayrı enjeksiyon noktası gerekir.

**Düzeltme:**
- [ ] Core engine (packet send/receive, memory read/write) oyun-agnostic kalmalı
- [ ] Oyun-sözelle katman (offset'ler, imzalar, animasyonlar) ayrı config/plugin olmalı
- [ ] "Uyarlama" eşleme: Her oyun için basit bir config dosyası yeterli olmalı
- [ ] "Yedek mod": Offset bulunamazsa, bot temel enjeksiyon yapar

---

## 5. VERİ TOPLAMA POLİTİKASI (P2 — Sonraki)

**Durum:** Bot oyunun memory'sini okuyor, packet'ları yakalıyor. Bu veri ne
      için kullanılıyor? (Sadece bot'un çalışması için mi, yoksa veri satmak için mi?)

**Düzeltme:**
- [ ] Memory scan / packet capture "veri toplama" modu opsiyonel
- [ ] "Sızdırmama politikası": Bot topladığı veriyi üçüncü şahıslara satmaz
- [ ] "Şeffaflık": Verinin kullanımı oyun'a karşı şeffaf olmalı
- [ ] "Kapsam sınırı": Sadece bot'un çalışması için gerekli veri alınır

---

## 6. ÇOK-HESAP ADALETLİĞİ (P2 — Sonraki)

**Durum:** Aynı kullanıcının birden fazla hesapla bot çalıştırması
      oyunun "çoklu hesap" kuralını ihlal edebilir.

**Düzeltme:**
- [ ] "Kişilik farklılaşması": Her bot instance'ı farklı davranır (aynı kişi
  birden fazla hesapta bot kullanıyorsa bot'lar birbirinden farklı
  davranmalı — aynı bot signature'ı tüm hesapları tespit eder)
- [ ] "Oturum rastgelelemesi": Her seferinde farklı time offset,
  farklı hareket kalıbı.

---

## 7. ŞEFFAFLIK / AÇIKLAMA (P2 — Sonraki)

**Durum:** Oyun şirketi bot'un ne yaptığını bilmiyor. "Bot her şeyi yapabilir"
      şüphesi doğuyor.

**Düzeltme:**
- [ ] "Bot açıklama" modu: Oyun şirketi istediğinde bot'un ne yaptığını
  anlatabilir (log olarak)
- [ ] "İyi niyet" maddesi: Bot temel oyun mekaniklerini yapar (savaş, hareket)
  ama oyun'un sır'larını (animasyon frame'leri, formüller) dışa açmaz
- [ ] "Tersine mühendislik yok": Bot oyun'un kendi verilerini (server tick rate,
   animasyon zamanlaması) analiz edip başkalarına satmaz

---

## YAPILACAKLAR LİSTESİ — ÖNCELİK SIRASI

  P0  [ACİL] Oyun-sözelle sabit tanımlarını koru (tek oyun)
  P1  [ÖNEMLİ] Gizlilik/Görünür mod ekle
  P1  [ÖNEMLİ] Oturum limitleri / farm-denge mekanizması
  P1  [ÖNEMLİ] Çoklu hesap yapılandırması (config-driven offset'ler)
  P2  [SONRAKI] Veri toplama politikası & sızdırmama garantisi
  P2  [SONRAKI] Çoklu hesap kişilik farklılaşması
  P2  [SONRAKI] Şeffaflık / açıklama modu

> **Not:** Bu liste bot'un etik kullanımını garanti etmez; oyun'un ToS'una göre
> değişir. "Adil oyun" oyun'a göre tanımlanır. Bot'un "ne yaptığını"
> değil, "nasıl yaptığını" değiştirmek çoklu-hesap uyumluluğu sağlar.
