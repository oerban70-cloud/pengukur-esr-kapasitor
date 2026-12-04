// Pengukur ESR Kapasitor Rusak — ESP32 + LCD I2C 16x2
//
// Mengukur ESR (Equivalent Series Resistance) kapasitor elektrolit yang
// diuji dengan metode pulsa arus: kapasitor dikosongkan dulu, lalu
// transistor NPN 2N2222 menyalakan pulsa arus pendek yang diketahui
// (100 mikrodetik lewat resistor 33 ohm) ke kapasitor. Selama pulsa,
// ESP32 membaca tegangan di simpul ukur dengan ADC. Tegangan itu
// terdiri dari dua bagian: loncatan I x ESR yang muncul seketika, dan
// kenaikan tegangan isi yang tumbuh linear terhadap waktu. Karena itu
// ADC dibaca dua kali (50 us dan 150 us setelah pulsa nyala), lalu
// hasilnya diekstrapolasi linear kembali ke t = 0 — di situlah hanya
// tersisa loncatan ESR. ESR = tegangan itu dibagi arus pulsa.
//
//   ESR = V0 / I,  dengan I = (3,3 - V0 - Vce_sat) / R_PULSA
//
// Hasil tampil di LCD I2C alamat 0x27 dan dikirim juga ke Serial
// Monitor (115200 baud). Klasifikasi: di bawah 1 ohm BAGUS, 1-3 ohm
// CURIGA, di atas 3 ohm RUSAK (LED merah menyala). Sebagai info
// tambahan, alat juga memperkirakan kapasitansi lewat waktu isi 63%
// (tau = R x C) memakai resistor 10k.
//
// Contoh angka (terverifikasi dari rumus):
//   ESR 0,5 ohm, arus 94 mA  -> loncatan ESR 47 mV (ADC sekitar 58)
//   ESR 2,0 ohm, arus 94 mA  -> loncatan ESR 188 mV (ADC sekitar 233)
//   ESR 4,0 ohm, arus 90 mA  -> loncatan ESR 360 mV (ADC sekitar 446)
//   100 uF lewat 10k         -> tau 1 detik (waktu isi ke 63%)
//   1000 uF lewat 10k        -> tau 10 detik (melewati batas tunggu,
//                               tampil sebagai "C besar")
//
// Perhatian: kapasitor elektrolit HARUS dipasang dengan polaritas benar
// (kaki + ke simpul ukur, kaki - ke GND) dan HARUS dikosongkan dulu
// sebelum dipasang. Jangan ukur kapasitor yang masih terpasang di
// rangkaian bertegangan — lepas dulu dari rangkaian. Kapasitor yang
// baru dicabut dari rangkaian bisa menyimpan muatan berbahaya.
//
// Wiring:
//   Kapasitor diuji kaki + -> simpul ukur (GPIO34, ADC)
//   Kapasitor diuji kaki - -> GND
//   Basis NPN 2N2222        -> GPIO25 lewat resistor basis 1k
//   Kolektor NPN            -> resistor pulsa 33 ohm ke 3V3
//   Emitor NPN              -> simpul ukur
//   Resistor isi 10k        -> GPIO26 ke simpul ukur
//   Pin buang muatan        -> GPIO27 ke simpul ukur
//   LED merah RUSAK         -> GPIO32 lewat resistor 220 ohm ke GND
//   LCD SDA                 -> GPIO21
//   LCD SCL                 -> GPIO22
//   LCD VCC                 -> 5V, LCD GND -> GND
//   Catu                    -> USB 5V ke VIN ESP32
//
// Board: ESP32 DevKit (esp32:esp32:esp32), ESP32 core 4.0.0.
// Library: LiquidCrystal_I2C 1.1.2 (lihat folder libraries/).

#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// ---------- konfigurasi pin & konstanta ----------
const uint8_t PIN_SENSE      = 34;    // baca tegangan simpul ukur (ADC)
const uint8_t PIN_BASIS      = 25;    // basis NPN 2N2222 (saklar pulsa)
const uint8_t PIN_ISI_10K    = 26;    // isi lewat resistor 10k (ukur C)
const uint8_t PIN_BUANG      = 27;    // buang muatan kapasitor ke GND
const uint8_t PIN_LED_RUSAK  = 32;    // LED merah, nyala bila RUSAK
const uint8_t PIN_SDA_LCD    = 21;    // SDA bus I2C
const uint8_t PIN_SCL_LCD    = 22;    // SCL bus I2C
const uint8_t ALAMAT_LCD     = 0x27;  // alamat I2C LCD 16x2
const uint8_t KOLOM_LCD      = 16;    // lebar LCD
const uint8_t BARIS_LCD      = 2;     // jumlah baris LCD
const uint32_t BAUD_SERIAL   = 115200;  // kecepatan Serial Monitor

// Rangkaian pulsa: 3V3 -> resistor 33 ohm -> kolektor NPN -> emitor
// -> simpul ukur -> kapasitor -> GND. Vce_sat NPN sekitar 0,2 V.
const float TEGANGAN_CATU_V  = 3.3f;   // tegangan catu ESP32 (volt)
const float TEGANGAN_SATURASI_V = 0.2f;  // Vce_sat 2N2222 (volt)
const float RESISTOR_PULSA_OHM = 33.0f;  // resistor pulsa (ohm)
const float RESISTOR_BASIS_OHM = 1000.0f;  // resistor basis NPN (ohm)
const float RESISTOR_ISI_OHM = 10000.0f;  // resistor isi 10k (ohm)

// Waktu baca ADC selama pulsa (mikrodetik setelah pulsa nyala).
const uint32_t WAKTU_BACA_1_US = 50;   // baca pertama
const uint32_t WAKTU_BACA_2_US = 150;  // baca kedua
// Pulsa dimatikan segera setelah baca kedua.
const uint8_t JUMLAH_SAMPEL   = 16;    // rata-rata 16 kali pulsa

// ADC ESP32 12-bit (0-4095 untuk 0-3,3 V): 1 hitung = 0,8 mV.
const uint16_t ADC_MAKSIMAL  = 4095;  // nilai ADC pada 3,3 V
// Ambang ukur kapasitansi: 63% dari tegangan catu (satu konstanta
// waktu, tau). Ambang ADC = 0,632 x 4095 = 2588.
const uint16_t AMBANG_ADC    = 2588;  // nilai ADC pada 63% tegangan
// Batas tunggu isi kapasitor untuk estimasi C.
const uint32_t BATAS_TUNGGU_C_MS = 3000;  // 3 detik
// Jeda kosongkan muatan sebelum ukur (kapasitor besar butuh waktu).
const uint32_t JEDA_BUANG_MS = 300;     // 0,3 detik buang muatan
// Jeda antar pengukuran supaya LCD sempat dibaca.
const uint32_t JEDA_ANTAR_UKUR_MS = 2000;  // 2 detik

// Ambang klasifikasi ESR (ohm) untuk kapasitor elektrolit.
const float ESR_BAGUS_OHM  = 1.0f;   // di bawah ini: BAGUS
const float ESR_RUSAK_OHM  = 3.0f;   // di atas ini: RUSAK, di antaranya CURIGA
// Tegangan simpul di atas ini saat pulsa berarti tidak ada kapasitor
// yang terpasang (simpul langsung naik ke dekat catu).
const float TEGANGAN_KOSONG_V = 2.0f;  // volt

LiquidCrystal_I2C lcd(ALAMAT_LCD, KOLOM_LCD, BARIS_LCD);

// ---------- kosongkan kapasitor lewat pin buang muatan ----------
// Pin buang dijadikan output LOW: simpul ukur ditarik ke GND sehingga
// muatan kapasitor terbuang. Selesai, pin dilepas (INPUT) supaya tidak
// mengganggu pengukuran berikutnya.
void buangMuatan() {
  pinMode(PIN_BASIS, OUTPUT);
  digitalWrite(PIN_BASIS, LOW);   // NPN mati: tidak ada pulsa
  pinMode(PIN_ISI_10K, INPUT);    // lepas resistor isi
  pinMode(PIN_BUANG, OUTPUT);
  digitalWrite(PIN_BUANG, LOW);
  delay(JEDA_BUANG_MS);
  pinMode(PIN_BUANG, INPUT);
}

// ---------- ubah hitungan ADC menjadi volt ----------
float adcKeVolt(uint16_t nilaiAdc) {
  return nilaiAdc * TEGANGAN_CATU_V / ADC_MAKSIMAL;
}

// ---------- satu pulsa, kembalikan loncatan ESR dalam volt ----------
// Nyalakan pulsa, baca ADC dua kali, matikan pulsa. Ekstrapolasi
// linear kedua bacaan kembali ke t = 0:
//   V0 = V1 - (V2 - V1) x t1 / (t2 - t1) = 2 x V1 - V2
// (karena t1 = 50 us dan t2 = 150 us). Mengembalikan V0, atau -1 bila
// tegangan simpul terlalu tinggi (tidak ada kapasitor terpasang).
float ukurLoncatanEsr() {
  pinMode(PIN_BASIS, OUTPUT);
  digitalWrite(PIN_BASIS, HIGH);          // pulsa nyala
  delayMicroseconds(WAKTU_BACA_1_US);
  uint16_t adc1 = analogRead(PIN_SENSE);  // baca pertama
  delayMicroseconds(WAKTU_BACA_2_US - WAKTU_BACA_1_US);
  uint16_t adc2 = analogRead(PIN_SENSE);  // baca kedua
  digitalWrite(PIN_BASIS, LOW);           // pulsa mati
  float volt1 = adcKeVolt(adc1);
  float volt2 = adcKeVolt(adc2);
  if (volt1 > TEGANGAN_KOSONG_V) {
    return -1.0f;  // tidak ada kapasitor: simpul langsung naik ke catu
  }
  return 2.0f * volt1 - volt2;  // ekstrapolasi ke t = 0
}

// ---------- ukur ESR (rata-rata beberapa pulsa) ----------
// Mengembalikan ESR dalam ohm, atau -1 bila tidak ada kapasitor.
float ukurEsr() {
  buangMuatan();
  float jumlahVolt = 0.0f;
  uint8_t hitung = 0;
  for (uint8_t i = 0; i < JUMLAH_SAMPEL; i++) {
    float voltEsr = ukurLoncatanEsr();
    if (voltEsr < 0.0f) {
      return -1.0f;  // tidak ada kapasitor
    }
    jumlahVolt += voltEsr;
    hitung++;
    delay(5);  // jeda singkat antar pulsa
  }
  float voltRata = jumlahVolt / hitung;
  // Arus pulsa: (catu - loncatan ESR - Vce_sat) / resistor pulsa.
  float arusPulsa = (TEGANGAN_CATU_V - voltRata - TEGANGAN_SATURASI_V)
                    / RESISTOR_PULSA_OHM;
  if (arusPulsa <= 0.0f) {
    return -1.0f;
  }
  return voltRata / arusPulsa;
}

// ---------- perkirakan kapasitansi lewat waktu isi 63% ----------
// Isi kapasitor lewat resistor 10k, catat waktu sampai tegangan simpul
// mencapai ambang 63%. C = waktu / R. Mengembalikan kapasitansi dalam
// mikrofarad, atau -1 bila waktu isi melewati batas tunggu (kapasitor
// terlalu besar) atau terlalu cepat (terlalu kecil untuk diukur).
float ukurKapasitansiUf() {
  buangMuatan();
  pinMode(PIN_ISI_10K, OUTPUT);
  digitalWrite(PIN_ISI_10K, HIGH);  // mulai isi
  uint32_t mulai = millis();
  uint32_t waktuIsiMs = 0;
  bool tercapai = false;
  while (millis() - mulai < BATAS_TUNGGU_C_MS) {
    if (analogRead(PIN_SENSE) >= AMBANG_ADC) {
      waktuIsiMs = millis() - mulai;
      tercapai = true;
      break;
    }
    delay(1);
  }
  pinMode(PIN_ISI_10K, INPUT);  // berhenti isi
  buangMuatan();
  if (!tercapai || waktuIsiMs == 0) {
    return -1.0f;
  }
  // tau (detik) = R (ohm) x C (farad) -> C (uF) = t(ms) / R x 1000.
  return (waktuIsiMs / RESISTOR_ISI_OHM) * 1000.0f;
}

// ---------- klasifikasi ESR ----------
// Mengembalikan 0 = BAGUS, 1 = CURIGA, 2 = RUSAK.
uint8_t klasifikasiEsr(float esrOhm) {
  if (esrOhm < ESR_BAGUS_OHM) {
    return 0;
  }
  if (esrOhm < ESR_RUSAK_OHM) {
    return 1;
  }
  return 2;
}

void setup() {
  Serial.begin(BAUD_SERIAL);
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);
  pinMode(PIN_LED_RUSAK, OUTPUT);
  digitalWrite(PIN_LED_RUSAK, LOW);
  pinMode(PIN_BASIS, OUTPUT);
  digitalWrite(PIN_BASIS, LOW);
  pinMode(PIN_ISI_10K, INPUT);
  pinMode(PIN_BUANG, INPUT);
  Wire.begin(PIN_SDA_LCD, PIN_SCL_LCD);
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Pengukur ESR");
  lcd.setCursor(0, 1);
  lcd.print("ESP32 + LCD I2C");
  Serial.println("Pengukur ESR kapasitor - ESP32 + LCD I2C");
  delay(1500);
}

void loop() {
  float esrOhm = ukurEsr();
  lcd.clear();
  if (esrOhm < 0.0f) {
    // Tidak ada kapasitor terpasang.
    lcd.setCursor(0, 0);
    lcd.print("Tidak ada kap.");
    lcd.setCursor(0, 1);
    lcd.print("Colok kapasitor");
    digitalWrite(PIN_LED_RUSAK, LOW);
    Serial.println("Tidak ada kapasitor terpasang.");
  } else {
    float kapasitansiUf = ukurKapasitansiUf();
    uint8_t status = klasifikasiEsr(esrOhm);
    const char* labelStatus = (status == 0) ? "BAGUS"
                              : (status == 1) ? "CURIGA" : "RUSAK";
    // Baris 1: nilai ESR. Baris 2: status + estimasi kapasitansi.
    lcd.setCursor(0, 0);
    lcd.print("ESR ");
    lcd.print(esrOhm, 2);
    lcd.print(" ohm");
    lcd.setCursor(0, 1);
    lcd.print(labelStatus);
    lcd.setCursor(7, 1);
    if (kapasitansiUf > 0.0f) {
      lcd.print(kapasitansiUf, 0);
      lcd.print(" uF");
    } else {
      lcd.print("C besar");
    }
    digitalWrite(PIN_LED_RUSAK, status == 2 ? HIGH : LOW);
    Serial.print("ESR: ");
    Serial.print(esrOhm, 3);
    Serial.print(" ohm, status: ");
    Serial.print(labelStatus);
    Serial.print(", C: ");
    if (kapasitansiUf > 0.0f) {
      Serial.print(kapasitansiUf, 1);
      Serial.println(" uF");
    } else {
      Serial.println("di luar jangkauan ukur");
    }
  }
  delay(JEDA_ANTAR_UKUR_MS);
}
