# İşletim Sistemleri Projesi: Üretici-Tüketici Sistemi

Linux'ta `gcc` ve `make` ile derlenir:

```
make
./proje configs/ornek.conf
./proje -q -l cikti.log configs/ornek.conf
```

`-q` logları ekrana yazmaz, `-l` dosyaya kaydeder.

| Satır | Anlamı |
|---|---|
| `A[22]` | 22 öğelik A tamponu |
| `P1>A` | P1, A'ya üretir |
| `A>C1` | C1, A'dan tüketir |
| `B>C3>A` | C3, B'den tüketir ve A'ya üretir |
| `P1>A+B` | P1, önce A sonra B kilidini alıp ikisine birden üretir |
| `B+A>C1` | C1, önce B sonra A kilidini alıp ikisinden birden tüketir |
| `P1:2` | P1'in süresi 2 ms |
| `t:20` | Program 20 saniye çalışır |

`+` yazımı ödevdeki biçime eklenmiştir; zıt kilit sırasıyla kilitlenme oluşturmak
için kullanılır (Deney 3).

## Deneyler

`configs/deney1.conf` ... `deney5.conf` ödevdeki beş deneydir. `configs/dongu.conf`,
tamponların dolmasından doğan kilitlenmeyi gösteren ek senaryodur.
Terminal çıktıları `ciktilar/` klasöründedir (logun başı, ilk kilitlenme ve özet).

## Kilitlenme tespiti

İzleyici iş parçacığı (`src/monitor.c`) 10 ms'de bir bekleme grafiğini tarar. Döngü
bulursa ekrana yazar, bir kurban seçer ve kurban geri çekilerek döngüyü çözer.
