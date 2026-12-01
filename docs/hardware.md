# Hardware dan wiring

## Board

YD-ESP32-23 V1.3 (ESP32-S3-N16R8). GPIO35-37 tidak boleh dipakai (PSRAM octal). GPIO1-10 adalah ADC1, aman bersama Wi-Fi.

## Wiring

| Komponen | Sambungan | Status |
|---|---|---|
| LDR + 10 kOhm | 3V3 -> LDR -> titik tengah (GPIO4) -> 10 kOhm -> GND | Terverifikasi |
| PIR HC-SR501 | VCC 3V3, OUT GPIO5, GND | Bekerja di 3V3, tes skenario belum |
| LED merah + resistor 220/560 Ohm | GPIO6 -> resistor -> LED -> GND | Belum dipasang |
| HC-SR04 | Vcc 3V3, Trig GPIO7, Echo GPIO15, GND | Belum dipasang; versi modul belum dikonfirmasi |

Sebelum memasang HC-SR04: pastikan modul mendukung 3,3 V dari foto bagian belakangnya.

LED merah adalah pengganti lampu meja. LDR diletakkan di sebelah LED; ini tidak mengganggu karena cahaya ruangan hanya dibaca saat lampu mati. Akibatnya, perubahan cahaya ruangan saat lampu menyala tidak terdeteksi.

## Hasil Tahap 1 (LDR)

- Makin terang, nilai ADC makin tinggi.
- Gelap (LDR ditutup): sekitar 130-215. Lampu ruangan: sekitar 3300. ADC jenuh di 4095.
- Respons asimetris: turun sekitar 3 s, naik 0,5 s atau kurang.

## Penyimpangan dari laporan progres

1. Semua sensor dicatu 3V3: dengan PIR di pin 5Vin tidak ada event, di 3V3 ada. Dugaan 5Vin tidak mendapat 5 V dari USB (pad IN-OUT terbuka); tegangan tidak diukur.
2. Resistor LED 220 atau 560 Ohm (330 Ohm tidak tersedia).
3. HC-SR04 ditambahkan sebagai penahan kehadiran.
4. Mode adaptif meredup dulu sebelum mati.
5. Deteksi anomali aktuator, optical feedback, dan alarm dibatalkan (penyederhanaan lingkup).
