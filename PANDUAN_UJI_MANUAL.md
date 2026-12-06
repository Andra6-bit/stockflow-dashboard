# Panduan Langkah-Langkah Pengujian Manual (Baseline vs Optimized)

Dokumen ini berisi langkah praktis bagi pengembang/presenter untuk **menguji dan memverifikasi ulang secara mandiri** seluruh temuan performa sebelum dan sesudah optimasi.

---

## 1. Uji Skor & Audit Lighthouse (Langsung lewat Google Chrome tanpa Instalasi Tambahan)

### A. Menguji Kondisi Sesudah Optimasi (`https://stockflow.my.id/login.html`)
1. Buka Google Chrome (disarankan pakai **Incognito / Mode Samaran** `Ctrl + Shift + N` agar ekstensi Chrome tidak mengganggu skor).
2. Kunjungi alamat live: **`https://stockflow.my.id/login.html`**
3. Tekan tombol **`F12`** (atau klik kanan $\rightarrow$ **Inspect**) untuk membuka **Chrome DevTools**.
4. Pada tab di bagian atas DevTools, klik tab **`Lighthouse`** (jika tersembunyi, klik ikon `>>`).
5. Atur konfigurasi:
   * **Mode:** `Navigation (Default)`
   * **Device:** Pilih **`Mobile`** (lalu ulangi sekali lagi dengan **`Desktop`**)
   * **Categories:** Centang `Performance`, `Accessibility`, `Best Practices`, dan `SEO`
6. Klik tombol biru **`Analyze page load`**.
7. **Hasil yang terlihat:** Skor semua kategori **`100 / 100 / 100 / 100`**, `Render-blocking requests` = **0**, dan FCP ~`1.2 s` (Mobile) / ~`0.4 s` (Desktop).

> **Alternatif Online:** Bisa juga buka **`https://pagespeed.web.dev/`**, masukkan `https://stockflow.my.id/login.html`, lalu klik **Analyze**.

### B. Menguji Kondisi Awal / `baseline` Secara Lokal
Karena domain live `stockflow.my.id` sekarang sudah memakai versi `optimized`, untuk membuktikan kondisi `baseline` secara manual:
1. Buka PowerShell / terminal di folder proyek, lalu pindah ke branch `baseline`:
   ```powershell
   git checkout baseline
   ```
2. Jalankan server lokal sederhana memakai Python:
   ```powershell
   python -m http.server 8080
   ```
3. Buka Chrome Incognito ke alamat **`http://localhost:8080/login.html`**.
4. Jalankan tab **`Lighthouse`** (langkah 3–6 di atas).
5. **Temuan yang muncul:**
   * Skor turun (`Performance < 100`, `Accessibility 94`, `SEO 91`).
   * Muncul peringatan **`Render-blocking requests`** (Google Fonts & `style.css`).
   * Pada Accessibility muncul **`Background and foreground colors do not have a sufficient contrast ratio`** (`3.27:1`) dan **`Heading elements are not in a sequentially-descending order`**.
   * Pada SEO muncul **`Document does not have a meta description`**.
6. Setelah selesai mengecek, hentikan server (`Ctrl + C`) dan kembali ke branch `optimized`:
   ```powershell
   git checkout optimized
   ```

---

## 2. Uji Perbandingan Ukuran Data Firebase (Lewat Browser DevTools / PowerShell)

### Cara Cepat lewat Chrome DevTools (Tab Network):
1. Buka dashboard **`https://stockflow.my.id/`** dan login.
2. Tekan **`F12`** $\rightarrow$ buka tab **`Network`** $\rightarrow$ filter **`Fetch/XHR`**.
3. Perhatikan request ke **`logs.json?orderBy=%22%24key%22&limitToLast=50`**: ukurannya hanya sekitar **`~11.1 KB`** (bandingkan jika query parameter dihapus menjadi `/logs.json` penuh yang memakan **`~79.3 KB`**).

### Cara Uji lewat PowerShell (`curl.exe`):
```powershell
# Ukuran payload Baseline (tanpa batas / menarik seluruh riwayat):
(curl.exe -s "https://stockflow-iot-default-rtdb.asia-southeast1.firebasedatabase.app/logs.json").Length

# Ukuran payload Optimized (dibatasi 50 catatan terbaru):
(curl.exe -s "https://stockflow-iot-default-rtdb.asia-southeast1.firebasedatabase.app/logs.json?orderBy=%22%24key%22&limitToLast=50").Length
```

---

## 3. Uji Beban (Load Testing) dengan Grafana k6

Jika ingin menjalankan ulang simulasi **10 pengguna bersamaan selama 20 detik**:

1. Pastikan `k6` terpasang di laptop (bisa install cepat via `winget install k6` atau unduh dari `https://k6.io/`).
2. Jalankan pengujian skenario **Baseline**:
   ```powershell
   k6 run reports/k6/k6-baseline.js
   ```
3. Jalankan pengujian skenario **Optimized**:
   ```powershell
   k6 run reports/k6/k6-optimized.js
   ```
4. Bandingkan baris **`data_received`** dan **`http_req_duration`** di akhir output terminal:
   * Baseline: `data_received ~ 22 MB`, `http_req_duration avg ~ 82.9ms`
   * Optimized: `data_received ~ 6.7 MB` (**hemat ~70%**), `http_req_duration avg ~ 72.3ms`

---

## 4. Verifikasi Perbandingan Kode di GitHub

Untuk menunjukkan ke dosen perbedaan baris demi baris antara kondisi sebelum dan sesudah optimasi:
```powershell
git diff baseline..optimized -- index.html login.html app.js config.js style.css
```
Atau langsung di halaman GitHub repository dengan membuka menu **Compare & Pull Request**:
`https://github.com/Andra6-bit/stockflow-dashboard/compare/baseline...optimized`
