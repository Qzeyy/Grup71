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
| `P1:2` | P1'in süresi 2 ms |
| `t:20` | Program 20 saniye çalışır |
