# Linux Kernel Module 学習プロジェクト

## 構成

| Dir | 内容 |
|-----|------|
| `01_hello/` | 最小 Hello Module (`insmod`/`rmmod`/`dmesg`) |
| `02_proc/` | `/proc/my_module` を作って read する |
| `03_chardev/` | `/dev/mydev` キャラクタデバイス (read/write) |
| `04_sysfs/` | `/sys/kernel/my_module/value` sysfs 属性 |
| `05_timer/` | カーネルタイマー (1秒ごとに tick) |
| `06_mycounter/` | 最終課題: `/dev/mycounter` (timer + chardev) |

## 使い方

各ディレクトリで:

```bash
cd 01_hello
make
sudo insmod hello.ko
dmesg | tail
sudo rmmod hello
dmesg | tail
make clean
```

## 注意

- カーネルモジュールのバグは kernel panic を引き起こす可能性があります
- VM またはサブ機での実行を推奨
