# 03_chardev 解説

`/dev/mydev` という**キャラクタデバイス**を作成し、read/write できる256バイトのメモリバッファをカーネル内に持つサンプルです。02 の `/proc` よりも本格的なデバイスドライバの形になっています。

## 使い方

```bash
cd 03_chardev && make
sudo insmod mydev.ko
ls -l /dev/mydev                       # crw------- ... mydev
echo "hello kernel" | sudo tee /dev/mydev
sudo cat /dev/mydev                    # "hello kernel"
sudo rmmod mydev
```

## データの流れ

```
ユーザー空間          カーネル空間
  write() ──copy_from_user──▶ kbuf[256]
  read()  ◀──copy_to_user──── kbuf[256]
```

カーネル内に 256 バイトの静的バッファ `kbuf` (mydev.c:19) があり、write でそこに書き、read でそこから読み出すだけのシンプルな構造です。

## 主要な要素

### 1. デバイス番号 (`dev_t`) と `alloc_chrdev_region` (mydev.c:77)

```c
ret = alloc_chrdev_region(&dev_num, 0, 1, DEVICE_NAME);
```
- カーネルから空いている **major番号**を動的取得 (`0` = first minor、`1` = count)
- 静的に固定 major を使う `register_chrdev_region` もあるが、衝突を避けるため動的が推奨

### 2. `struct cdev` + `cdev_init` / `cdev_add` (mydev.c:83-86)

```c
cdev_init(&my_cdev, &mydev_fops);
cdev_add(&my_cdev, dev_num, 1);
```
- `cdev` は「キャラクタデバイス」を表すカーネル構造体
- `file_operations` を結びつけて、その dev_t に対する open/read/write を登録

### 3. `class_create` + `device_create` (mydev.c:93, 101)

```c
my_class = class_create(DEVICE_NAME);
device_create(my_class, NULL, dev_num, NULL, DEVICE_NAME);
```
- これにより **udev** が自動で `/dev/mydev` を作ってくれる
- 無しでも動くが、その場合は手動で `mknod /dev/mydev c <major> 0` が必要
- カーネル 6.4+ では `class_create(name)` の1引数版（昔は `THIS_MODULE` も必要だった）

### 4. `file_operations` (mydev.c:65)

`/proc` の `proc_ops` より広範な操作セット:
| メンバ | タイミング |
|--------|----------|
| `open` | `open()` システムコール時 |
| `release` | 最後の `close()` 時（参照カウントで管理） |
| `read` | `read()` システムコール時 |
| `write` | `write()` システムコール時 |
| `owner` | モジュール参照カウントのため `THIS_MODULE` を入れる |

### 5. write の実装 (mydev.c:50)

```c
if (count > BUF_SIZE - 1)
    count = BUF_SIZE - 1;            // -1 は '\0' 用
if (copy_from_user(kbuf, buf, count))
    return -EFAULT;
kbuf[count] = '\0';
kbuf_len = count;
```
- `copy_to_user` の逆方向版
- `*pos` を `count` にセットしているが、これは write の慣例とは少し違う（通常は加算）

## 初期化の "巻き戻し" パターン

`mydev_init` (mydev.c:73) は典型的な**ロールバック付き初期化**:

```
alloc_chrdev_region 成功
  ├─ cdev_add 失敗 → unregister_chrdev_region して return
  ├─ class_create 失敗 → cdev_del + unregister_chrdev_region
  └─ device_create 失敗 → class_destroy + cdev_del + unregister_chrdev_region
```

`mydev_exit` ではこれを**逆順に**解放します (mydev.c:114-120)。Linux のドライバではこの "失敗時は確保したものを逆順で戻す" パターンが鉄則です（後で `goto err1; err2:` のラベルパターンも出てくるはず）。

## ここで学ぶポイント

- `/proc` ではなく `/dev/` 配下に独自デバイスを作る正攻法
- `dev_t` / `cdev` / `class` / `device` の4点セット
- `file_operations` を介したシステムコールとカーネル関数の結びつけ
- `copy_from_user` ＋ `copy_to_user` の双方向
- 初期化失敗時のクリーンアップ責務

## 改造ネタ
- `kbuf_len` をリングバッファ化して FIFO デバイスに
- `ioctl` を追加してバッファクリア命令を実装
- `mutex` で read/write を排他制御（複数プロセスからの同時アクセス対応）