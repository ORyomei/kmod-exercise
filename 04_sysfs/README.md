# 04_sysfs 解説

`/sys/kernel/my_module/value` という**sysfs エントリ**を作って、整数を読み書きするサンプルです。`echo` と `cat` でカーネル変数を直接操作できるようになります。

## 使い方

```bash
cd 04_sysfs && make
sudo insmod mysysfs.ko
cat /sys/kernel/my_module/value          # 0
echo 42 | sudo tee /sys/kernel/my_module/value
cat /sys/kernel/my_module/value          # 42
sudo rmmod mysysfs
```

## /proc・/dev・/sys の違い

ここまでで3つの異なるインターフェースが出てきました:

| | 02 `/proc` | 03 `/dev` | 04 `/sys` |
|---|---|---|---|
| 思想 | プロセス情報 + 雑多な情報 | デバイス I/O | カーネルオブジェクトの属性 |
| 1エントリの粒度 | 自由（行指向テキストが多い） | バイト列 | **1属性 = 1値**（小さく） |
| 典型サイズ | KB～MB | 制限なし | 1ページ (4KB) まで |
| API | `proc_create` + `proc_ops` | `cdev` + `file_operations` | `kobject` + `kobj_attribute` |
| 用途例 | `/proc/cpuinfo`, `/proc/meminfo` | `/dev/sda`, `/dev/tty0` | `/sys/class/net/eth0/mtu` |

**sysfs は「設定値・ステータス値を1つだけ持つ小さなファイル」を作るのに向いています**。今回の `value` のように1つの整数を露出するのが典型例です。

## コードの主要要素

### 1. `kobject` (mysysfs.c:39)

```c
my_kobj = kobject_create_and_add("my_module", kernel_kobj);
```

- `kobject` は **sysfs ディレクトリに対応するカーネルオブジェクト**
- `kernel_kobj` は `/sys/kernel/` を表す既存の kobject → その下に `my_module` を作成
- 結果: `/sys/kernel/my_module/` ディレクトリができる

`kobject` は実はカーネル全体の基盤で、デバイスモデル全体がこれの上に乗っています。今回は sysfs エントリを作る道具として最小限の使い方です。

### 2. `__ATTR` マクロ (mysysfs.c:32)

```c
static struct kobj_attribute value_attr =
    __ATTR(value, 0664, value_show, value_store);
```

これは展開すると次の構造体初期化:
```c
{
    .attr = { .name = "value", .mode = 0664 },
    .show  = value_show,
    .store = value_store,
}
```

| 引数 | 意味 |
|------|------|
| `value` | ファイル名 → `/sys/kernel/my_module/value` |
| `0664` | パーミッション (rw-rw-r--) |
| `value_show` | read 時に呼ばれる |
| `value_store` | write 時に呼ばれる |

read-only にするなら `__ATTR_RO(value)` というマクロもあります。

### 3. `show` 関数 (mysysfs.c:14)

```c
static ssize_t value_show(struct kobject *kobj, struct kobj_attribute *attr,
                          char *buf)
{
    return sysfs_emit(buf, "%d\n", value);
}
```

- 03 の `read` と違って **`copy_to_user` を自分で呼ばない**！
- `buf` はカーネル空間のページバッファ。sysfs フレームワークがユーザー空間とのやり取りを全部やってくれる
- `sysfs_emit` は安全な `snprintf` ラッパー（オーバーフロー防止 + 1ページ制限を意識）
- **戻り値 = 書き込んだバイト数**

```c
// 03 の read（自前で copy_to_user）
copy_to_user(buf, kbuf + *pos, count);
*pos += count;
return count;

// 04 の show（フレームワーク任せ）
return sysfs_emit(buf, "%d\n", value);
```

ずいぶん楽になります。これが sysfs の魅力です。

### 4. `store` 関数 (mysysfs.c:20)

```c
ret = kstrtoint(buf, 10, &value);
```

- `buf` には書き込まれた文字列が**既にカーネル空間にコピー済み**で渡される
- `kstrtoint` は安全な `atoi`（オーバーフロー検出、エラーチェック付き）。第2引数は基数（10進数）
- 失敗時は負のエラーコード（`-EINVAL` など）を返す → `echo abc > value` でエラーになる
- 成功時は `count`（書き込まれたバイト数）を返すのが約束

### 5. `sysfs_create_file` (mysysfs.c:43)

```c
sysfs_create_file(my_kobj, &value_attr.attr);
```

`my_kobj`（= `/sys/kernel/my_module/`）の下に `value` ファイルを実体化。複数の属性を一度に作るなら `sysfs_create_group` で `attribute_group` を渡すパターンもよく使います。

### 6. クリーンアップ (mysysfs.c:53)

```c
sysfs_remove_file(my_kobj, &value_attr.attr);
kobject_put(my_kobj);                       // 参照カウントを下げる
```

- `kobject_put` は **参照カウント減算 → 0なら自動解放**
- `kobject_create_and_add` の対は `kobject_put`（`destroy` ではない）
- カウンタベースなので、誰かがまだ参照していれば実際の解放は後回し（安全）

## 03 との対比

```
03 (chardev)                  04 (sysfs)
─────────────────             ─────────────────
file_operations               kobj_attribute
  .read  = mydev_read    →    .show  = value_show
  .write = mydev_write   →    .store = value_store

copy_to_user / copy_from_user   sysfs_emit / kstrtoint
（自前でユーザー空間境界を扱う）（フレームワークが面倒を見る）

dev_t / cdev / class            kobject
（デバイス番号管理が必要）      （ディレクトリ階層に置くだけ）

256バイトのバッファ             1ページ (4KB) まで
```

## ここで学ぶポイント

- sysfs は「**設定値や状態を1属性 = 1ファイルで露出する**」軽量インターフェース
- `kobject` というカーネルの基本オブジェクトの最初の体験
- `show` / `store` は `copy_*_user` が不要 → 圧倒的に書きやすい
- `sysfs_emit` と `kstrto*` 系の安全な文字列ヘルパ
- 03 のキャラデバが「データチャネル」なら、04 sysfs は「**コントロールパネル**」

## なぜ sysfs が便利か

`echo 1 > /sys/class/leds/.../brightness` のように、**シェルだけでカーネル設定を変えられる**のが sysfs の真骨頂です。実機の Linux で `/sys/` を覗くと、ネットワーク・電源・LED・GPIO・温度センサーなど、無数の制御がこの形で露出しています。

## 改造ネタ
- 属性を2つ作る（`value` と `counter` など） → `sysfs_create_group` を使う
- read-only な「現在時刻」属性を `jiffies` で実装
- `value` を文字列 (`char name[64]`) にして `strscpy` で受ける