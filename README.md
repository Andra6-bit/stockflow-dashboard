# StockFlow — Dashboard IoT Konveyor Pintar & Optimasi Performa Web/API

**Live Production URL:** [https://stockflow.my.id/login.html](https://stockflow.my.id/login.html)  
**Repository:** [https://github.com/Andra6-bit/stockflow-dashboard](https://github.com/Andra6-bit/stockflow-dashboard)

StockFlow adalah sistem pemantauan dan kendali konveyor sortir otomatis berbasis **NodeMCU ESP8266**, **RFID RC522**, **Load Cell HX711**, **Servo SG90 Diverter**, dan **Edge AI K-Nearest Neighbors (KNN)** yang tersinkronisasi dua arah dengan **Firebase Realtime Database (RTDB)** serta antarmuka web modern (*Warm Tactile Bento Neumorphism*).

---

## Ringkasan Optimasi Performa (`baseline` vs `optimized`)

Repositori ini mendokumentasikan proses optimasi terukur dengan dua branch pembanding utama:
- **`baseline`**: Kondisi awal aplikasi web & polling Firebase sebelum optimasi performa.
- **`optimized`** *(juga ter-deploy di `main` / `stockflow.my.id`)*: Versi teroptimasi dengan perbaikan frontend *critical rendering path*, minifikasi aset, *bounded Firebase query*, serta kepatuhan aksesibilitas WCAG AA dan SEO.

### Perbandingan Hasil Pengujian Lighthouse (`https://stockflow.my.id/login.html`)

| Kategori / Metrik | Mobile Baseline | Mobile Optimized | Desktop Baseline | Desktop Optimized | Perubahan |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **Performance** | 97 | **100** | 98 | **100** | **+3 pts** (Mobile) |
| **Accessibility** | 94 | **100** | 94 | **100** | **+6 pts** (100/100) |
| **Best Practices** | 100 | **100** | 100 | **100** | Terjaga 100 |
| **SEO** | 91 | **100** | 91 | **100** | **+9 pts** (100/100) |
| **First Contentful Paint (FCP)** | 1983 ms | **1226 ms** | 860 ms | **350 ms** | **-38.2%** Mob / **-59.3%** Desk |
| **Largest Contentful Paint (LCP)** | 1983 ms | **1226 ms** | 860 ms | **350 ms** | **-38.2%** Mob / **-59.3%** Desk |
| **Speed Index** | 2600 ms | **1331 ms** | 986 ms | **554 ms** | **-48.8%** (Mobile) |
| **Cumulative Layout Shift (CLS)** | 0 | **0** | 0.000 | **0.000** | Stabil tanpa pergeseran |
| **Render-Blocking Requests** | 2 berkas (880 ms saved) | **0 berkas** | 2 berkas (280 ms saved) | **0 berkas** | **-100% tereliminasi** |

### Perbandingan Hasil Pengujian Beban Grafana k6 (10 VUs, 20 Detik)

| Parameter k6 | Baseline | Optimized | Peningkatan |
| :--- | :---: | :---: | :--- |
| **Total Data Diterima (`data_received`)** | 22.38 MB (1103.4 kB/s) | **6.74 MB (336.3 kB/s)** | **-69.9% Bandwidth** |
| **Payload `/logs.json` per Request** | 79,349 B (~79.3 KB) | **11,110 B (~11.1 KB)** | **-86.0% Ukuran Payload** |
| **HTTP Request / Iterasi** | 5 request | **4 request** | **-20% Request HTTP** |
| **Rata-Rata Durasi Request (`avg`)** | 82.91 ms | **72.30 ms** | **-12.8% Lebih Cepat** |
| **Median Durasi Request (`med`)** | 62.26 ms | **46.41 ms** | **-25.5% Lebih Cepat** |
| **p95 Latensi (`http_req_duration`)** | 239.32 ms | **227.05 ms** | **-5.1%** |
| **Error Rate (`http_req_failed`)** | 0.00% | **0.00%** | 100% sukses |

---

## Tindakan Optimasi Utama

1. **Critical CSS Inlining & Non-Blocking Font Loading (`login.html`, `index.html`)**
   - Meng-inline CSS esensial halaman masuk (~9.9 KB minified) langsung ke `<style>` sehingga menghindari *round-trip* CSS eksternal, menurunkan FCP mobile sebesar 38.2% dan menjaga `CLS = 0`.
   - Memuat Google Fonts secara non-blocking (`media="print" onload="this.media='all'"` + `display=swap`) dan menambahkan `<link rel="prefetch">` untuk aset dashboard (`style.min.css`, `app.min.js`).
   - Menambahkan atribut `defer` pada skrip (`auth.min.js`, `config.js`, `app.min.js`).

2. **Minifikasi Aset CSS & JS**
   - `style.css` (40,214 B) $\rightarrow$ `style.min.css` (**28,412 B**, `-29.3%`) via `clean-css`.
   - `auth.js` (15,121 B) $\rightarrow$ `auth.min.js` (**7,263 B**, `-52.0%`) via `terser`.
   - `app.js` (69,065 B) $\rightarrow$ `app.min.js` (**43,322 B**, `-37.3%`) via `terser`.

3. **Bounded Firebase Query, Smart Polling & DOM Diff-Guard (`app.js`, `config.js`)**
   - Mengubah query `GET /logs.json` penuh (79,349 B) menjadi *bounded tail query* `?orderBy="$key"&limitToLast=50` (11,110 B, hemat **86.0%**).
   - Menambahkan *in-flight guard*, jeda polling otomatis saat tab browser tersembunyi (*Page Visibility API*), serta pengecekan signature data (`lastLogsSig`) untuk menghindari render ulang DOM yang tidak perlu.

4. **Aksesibilitas WCAG AA & SEO (`style.css`, `login.html`, `index.html`)**
   - Memperbaiki kontras `--ink-muted` dari `#877568` (3.27:1) menjadi `#6C5C50` (**4.76:1** mode terang) dan `#A89789` (**5.41:1** mode gelap).
   - Memperbaiki urutan heading (`<h4>` $\rightarrow$ `<h3>`), menyelaraskan `aria-label` tombol toggle kata sandi (*Label in Name*), menambahkan `width`/`height` eksplisit pada logo SVG, serta menambahkan `<meta name="description">`.

---

## Struktur Berkas & Laporan Pengujian

```text
├── index.html                          # Dashboard utama pemantauan & kendali IoT
├── login.html                          # Halaman autentikasi (RBAC Admin / Operator / Tamu)
├── style.css / style.min.css           # Stylesheet Warm Bento Neumorphism
├── app.js / app.min.js                 # Logika dashboard, simulator, & Firebase RTDB
├── auth.js / auth.min.js               # Modul RBAC & manajemen sesi pengguna
├── config.js                           # Konfigurasi Firebase & parameter polling
├── CNAME                               # Custom domain stockflow.my.id
├── Laporan_Optimasi_StockFlow.pdf      # Laporan lengkap baseline, optimasi, & visualisasi (PDF)
├── StockFlow_Firebase_Test/            # Firmware NodeMCU ESP8266 + Edge AI KNN + WiFiManager
└── reports/
    ├── lighthouse/                     # Laporan Lighthouse JSON & HTML (Mobile & Desktop)
    │   ├── lighthouse-baseline-mobile.report.{html,json}
    │   ├── lighthouse-baseline-desktop.report.{html,json}
    │   ├── lighthouse-optimized-mobile.report.{html,json}
    │   └── lighthouse-optimized-desktop.report.{html,json}
    └── k6/                             # Skrip, summary JSON, dan log output Grafana k6
        ├── k6-baseline.js
        ├── k6-baseline-output.txt
        ├── k6-baseline-summary.json
        ├── k6-optimized.js
        ├── k6-optimized-output.txt
        └── k6-optimized-summary.json
```

---

## Cara Menjalankan Ulang Pengujian

### 1. Audit Lighthouse
```bash
lighthouse https://stockflow.my.id/login.html --output=html --output=json --output-path=./lighthouse-mobile
lighthouse https://stockflow.my.id/login.html --preset=desktop --output=html --output=json --output-path=./lighthouse-desktop
```

### 2. Load Testing dengan Grafana k6
```bash
k6 run reports/k6/k6-baseline.js --summary-export=reports/k6/k6-baseline-summary.json
k6 run reports/k6/k6-optimized.js --summary-export=reports/k6/k6-optimized-summary.json
```
