# Pengukur ESR Kapasitor Rusak — ESP32 + LCD I2C

TV mati mendadak, padahal yang rusak cuma kapasitor dua ribu rupiah?
Alat kecil ini menembak kapasitor dengan pulsa arus, lalu membaca
hambatan dalamnya (ESR) langsung di LCD 16x2 — tanpa multimeter mahal
dan tanpa menebak-nebak dari bodi kapasitor yang menggelembung.
Kapasitor elektrolit yang kering nilai ESR-nya melonjak berkali-kali
lipat, dan alat ini menampilkannya sebagai angka plus klasifikasi
BAGUS, CURIGA, atau RUSAK. Sebagai info tambahan, alat juga
memperkirakan kapasitansi lewat waktu isi 63%.

Video penjelasan (60 detik):
https://youtube.com/shorts/kBxomyeCkbE

## Komponen

| Bagian | Keterangan |
|---|---|
| ESP32 DevKit | Otak alat, menyalakan pulsa dan membaca ADC |
| LCD 16x2 I2C (0x27) | Tampil nilai ESR + status |
| Transistor NPN 2N2222 | Saklar pulsa arus |
| Resistor 33 ohm | Resistor pulsa (menentukan arus sekitar 94 mA) |
| Resistor 1k | Resistor basis NPN |
| Resistor 10k | Isi kapasitor untuk estimasi kapasitansi |
| LED merah + resistor 220 ohm | Menyala bila kapasitor RUSAK |
| Kapasitor yang diuji | Elektrolit 100 - 1000 uF |
| Adaptor USB 5V 2A | Catu daya |

## Wiring

| Dari | Ke |
|---|---|
| Kapasitor diuji kaki + | Simpul ukur (ESP32 GPIO34, ADC) |
| Kapasitor diuji kaki - | GND |
| Basis NPN 2N2222 | GPIO25 lewat resistor 1k |
| Kolektor NPN | Resistor pulsa 33 ohm ke 3V3 |
| Emitor NPN | Simpul ukur |
| Resistor isi 10k | GPIO26 ke simpul ukur |
| Pin buang muatan | GPIO27 ke simpul ukur |
| LED merah | GPIO32 lewat resistor 220 ohm ke GND |
| LCD SDA | ESP32 GPIO21 |
| LCD SCL | ESP32 GPIO22 |
| LCD VCC | 5V |
| LCD GND | GND |
| Adaptor USB 5V | ESP32 VIN |
| Semua GND | Digabung |

Skema lengkap: [schematic.png](schematic.png)

## Cara kerja

NPN 2N2222 menyalakan pulsa arus 100 mikrodetik lewat resistor
33 ohm ke kapasitor. Arus pulsanya sekitar 94 mA, dari
(3,3 - 0,2) / 33. Selama pulsa, tegangan di simpul ukur dibaca ADC
dua kali (50 us dan 150 us setelah pulsa nyala), lalu diekstrapolasi
linear kembali ke t = 0 — di situlah hanya tersisa loncatan I x ESR,
karena kenaikan tegangan isi kapasitor belum sempat tumbuh. ESR-nya
tinggal tegangan itu dibagi arus pulsa.

```
I pulsa = (3,3 - V0 - 0,2) / 33 ohm  = sekitar 94 mA
ESR     = V0 / I pulsa
```

Klasifikasi: di bawah 1 ohm BAGUS, 1-3 ohm CURIGA, di atas 3 ohm
RUSAK (LED merah menyala). Estimasi kapasitansi memakai waktu isi
sampai 63% lewat resistor 10k (tau = R x C, ambang ADC 2588).

Contoh angka: ESR 0,5 ohm dengan arus 94 mA memberi loncatan 47 mV
(ADC sekitar 58); ESR 2 ohm memberi 188 mV (ADC sekitar 233);
ESR 4 ohm memberi 360 mV (ADC sekitar 446). Kapasitor 100 uF lewat
10k terisi ke 63% dalam 1 detik; 1000 uF dalam 10 detik (melewati
batas tunggu 3 detik, tampil sebagai "C besar").

Sebelum tiap pengukuran, kapasitor dikosongkan dulu lewat pin buang
muatan (GPIO27) supaya hasil berikutnya tidak tercemar sisa muatan.
Hasil tampil di LCD dan dikirim juga ke Serial Monitor (115200 baud).

## Batas ukur

| Hal | Nilai |
|---|---|
| Rentang ESR | Sekitar 0,1 - 10 ohm (paling andal 0,3 - 5 ohm) |
| Klasifikasi BAGUS | Di bawah 1 ohm |
| Klasifikasi CURIGA | 1 - 3 ohm |
| Klasifikasi RUSAK | Di atas 3 ohm |
| Pulsa arus | 100 mikrodetik, sekitar 94 mA |
| Estimasi kapasitansi | 100 - 1000 uF (lewat 10k, batas tunggu 3 detik) |
| Pin baca | GPIO34 (ADC 12-bit, 1 hitung = 0,8 mV) |

Perhatian: kapasitor elektrolit HARUS dipasang dengan polaritas benar
(kaki + ke simpul ukur, kaki - ke GND) dan HARUS dikosongkan dulu
sebelum dipasang. Jangan ukur kapasitor yang masih terpasang di
rangkaian bertegangan — lepas dulu dari rangkaian. Kapasitor yang
baru dicabut dari rangkaian bisa menyimpan muatan berbahaya.

## Konfigurasi di sketch

| Konstanta | Nilai bawaan | Arti |
|---|---|---|
| `PIN_SENSE` | 34 | Baca tegangan simpul ukur (ADC) |
| `PIN_BASIS` | 25 | Basis NPN 2N2222 (saklar pulsa) |
| `PIN_ISI_10K` | 26 | Isi lewat resistor 10k (ukur C) |
| `PIN_BUANG` | 27 | Buang muatan kapasitor ke GND |
| `PIN_LED_RUSAK` | 32 | LED merah, nyala bila RUSAK |
| `PIN_SDA_LCD` | 21 | SDA bus I2C |
| `PIN_SCL_LCD` | 22 | SCL bus I2C |
| `ALAMAT_LCD` | 0x27 | Alamat I2C LCD 16x2 |
| `RESISTOR_PULSA_OHM` | 33 | Resistor pulsa |
| `WAKTU_BACA_1_US` | 50 | Baca ADC pertama (us setelah pulsa) |
| `WAKTU_BACA_2_US` | 150 | Baca ADC kedua |
| `ESR_BAGUS_OHM` | 1.0 | Ambang BAGUS |
| `ESR_RUSAK_OHM` | 3.0 | Ambang RUSAK |
| `BAUD_SERIAL` | 115200 | Kecepatan Serial Monitor |

## Compile (terverifikasi)

- Board: ESP32 DevKit (esp32:esp32:esp32), ESP32 core 4.0.0, arduino-cli 1.6.0
- Sketch: 325.285 byte (24%) dari 1.310.720 byte flash
- RAM: 24.704 byte (7%) dari 327.680 byte
- Library: LiquidCrystal_I2C 1.1.2 (lihat folder `libraries/`)
