# 06_mycounter 解説

これは **02～05 までの集大成** です。`/dev/mycounter` というキャラデバイスから整数を read/write でき、**裏でタイマーが1秒ごとに自動カウントアップ**します。

```bash
sudo insmod mycounter.ko
cat /dev/mycounter            # 5  （5秒後なら）
cat /dev/mycounter            # 6
echo 100 | sudo tee /dev/mycounter
cat /dev/mycounter            # 101  （書き込み後さらにインクリメント）
sudo rmmod mycounter
```

ただし、まず先に **05 と同じビルドエラーが出ます**。修正しましょう。

ビルド成功。では中身の解説に入ります。

## このモジュールが組み合わせている要素

| 由来 | 何を持ち込んだか |
|------|----------------|
| 03 chardev | `cdev` / `class` / `device_create` / `file_operations` で `/dev/mycounter` |
| 05 timer   | `timer_list` + `timer_setup` + `mod_timer` で1秒ごとに発火 |
| **新規**   | **`mutex`** による排他制御（並行アクセス対策） |
| **新規**   | **`goto err_*` ラベル**による初期化ロールバック |

## 1. 共有資源 `counter` と並行性

```c
static DEFINE_MUTEX(counter_lock);
static unsigned long counter;
```

`counter` を触る場所が**3か所**もあります:

```
[タイマーコールバック]            counter++       ← 1秒ごとに自動
[mycounter_read]                  counter を読む  ← ユーザー read 時
[mycounter_write]                 counter = val   ← ユーザー write 時
```

複数の実行コンテキストが同じ変数を触ると **データレース**が起きます。
具体的に何が困るか:

```
時刻 t   タイマー        プロセス A の read       プロセス B の write
────────────────────────────────────────────────────────────────
       counter = 100
t+1   ┌ counter++ 中
t+2   │  ← レジスタに 100         counter を読む（途中の値？）
                                    val = 999 を書く ← どっち優先？
t+3   └ レジスタ 101 を書き戻し ← B の書き込みが上書きされる！
```

64bit プラットフォームでは `unsigned long` の単純な読み書きは原子的ですが、`counter++` は **read-modify-write の3ステップ** なので原子的ではありません。

## 2. mutex で守る (mycounter.c:29, 53, 89)

```c
mutex_lock(&counter_lock);
counter++;
mutex_unlock(&counter_lock);
```

- `mutex_lock` で他のコンテキストがロックを持っていれば**スリープして待つ**
- クリティカルセクション内では他に誰も `counter` を触れない
- `mutex_unlock` で次の待機者が起こされる

### ⚠️ 重要な落とし穴: タイマーで mutex は本当は使えない

実は **05 の解説で触れた "タイマーコールバックはスリープ禁止" のルールに、このコードは違反しています。**

```c
static void timer_callback(struct timer_list *t)   // ソフトIRQコンテキスト
{
    mutex_lock(&counter_lock);   // ← スリープする可能性のある操作！
    ...
}
```

`mutex_lock` は競合時にスリープするので、本来はソフトIRQ内では使えません。

ただし、**実際にこのコードがクラッシュしないのはなぜか**:

1. ロック保持時間がごく短い（数命令）→ 競合する確率がほぼゼロ
2. 競合しないなら `mutex_lock` はスリープせずに即取れる
3. デバッグカーネル（`CONFIG_DEBUG_ATOMIC_SLEEP`）でなければ警告も出ない

**正しい書き方**は `spinlock` を使うことです:

```c
static DEFINE_SPINLOCK(counter_lock);

// タイマー内
spin_lock(&counter_lock);
counter++;
spin_unlock(&counter_lock);

// read/write 内（プロセスコンテキスト + タイマーと共有）
spin_lock_bh(&counter_lock);    // ソフトIRQをブロックしながら取る
... counter を触る ...
spin_unlock_bh(&counter_lock);
```

または **`atomic_t`** にして锁を排除:
```c
static atomic_long_t counter;
atomic_long_inc(&counter);                    // タイマー内
val = atomic_long_read(&counter);             // read 内
atomic_long_set(&counter, new_val);           // write 内
```

このサンプルは学習目的なので mutex のまま動きますが、**プロダクションコードでは spinlock / atomic を選ぶべき**、というのが本来の作法です。

## 3. read 関数の戦略変更 (mycounter.c:47)

```c
static ssize_t mycounter_read(...)
{
    char tmp[32];
    int len;

    mutex_lock(&counter_lock);
    len = snprintf(tmp, sizeof(tmp), "%lu\n", counter);
    mutex_unlock(&counter_lock);

    if (*pos >= len) return 0;
    if (count > len - *pos) count = len - *pos;
    if (copy_to_user(buf, tmp + *pos, count)) return -EFAULT;
    *pos += count;
    return count;
}
```

03 との違い:
- **数値を毎回 read 時にスナップショット**して `tmp[32]` に整形
  - 03 ではバッファそのものを長期保持していた
  - 06 では「現在の counter 値の文字列表現」をその場で作る
- ロックを保持する時間は `snprintf` のみ ← `copy_to_user` の間はロックを離している

これは**ロックを保持しながらユーザー空間アクセスをしてはいけない**という鉄則を守るためです。`copy_to_user` はページフォルトでスリープし得るので、ロック保持中だと:
- mutex なら最悪デッドロック / 性能劣化
- spinlock なら確実にクラッシュ（spinlock 保持中スリープ禁止）

**パターン:**「ロック中に短く済ませて、外部資源（ユーザー空間、ファイル等）への長い操作はロック外」。

## 4. `goto err_*` ラベルパターン (mycounter.c:120-146)

03 では if-else でネストしていた失敗時クリーンアップが、ここでは **goto によるリニアな逆順解放** に書き換わっています:

```c
ret = cdev_add(...);
if (ret < 0) goto err_region;

my_class = class_create(...);
if (IS_ERR(my_class)) { ret = ...; goto err_cdev; }

... device_create ...
if (...) { ret = ...; goto err_class; }

... タイマー起動 ...
return 0;

err_class:
    class_destroy(my_class);
err_cdev:
    cdev_del(&my_cdev);
err_region:
    unregister_chrdev_region(dev_num, 1);
    return ret;
```

これは **Linux カーネル全体で標準的なエラーハンドリングパターン**です。

- 各 `err_*` ラベルは "ここまで成功した状態をクリーンアップする" 役割
- ネストが深くならず、追加・削除が容易
- 「goto は悪」と一般には言われるが、**カーネルでは前方ジャンプによるクリーンアップ goto は推奨**

`Documentation/process/coding-style.rst` にも明記されているカーネル流儀です。

## 5. データの流れ全体図

```
                   ┌───────────────────┐
                   │  カーネルタイマー │ (1秒ごと)
                   └────────┬──────────┘
                            ▼
                  ┌──────────────────────┐
                  │ mutex で守られた     │
                  │   counter (unsigned) │
                  └─┬──────────────────┬─┘
                    │                  │
              read だけ           write で代入
                    │                  │
   ┌────────────────▼───┐  ┌───────────▼─────────┐
   │ mycounter_read     │  │ mycounter_write     │
   │  snprintf → tmp[]  │  │  copy_from_user     │
   │  copy_to_user      │  │  kstrtoul           │
   └────────────────────┘  └─────────────────────┘
            ▲                          ▲
            │                          │
       cat /dev/mycounter      echo N > /dev/mycounter
```

## ここで学ぶポイント

- **複数の機能を組み合わせる**設計（chardev + timer）
- **共有資源と並行性**: 複数コンテキストから触られるデータの守り方
- **ロックの粒度**: クリティカルセクションは最小限に、I/O はロックの外
- **`goto err_*` パターン**: カーネル標準のクリーンアップ流儀
- (発展) **ソフトIRQでスリープしない**: ここでは mutex を使ってしまっているが、本来は spinlock / atomic

## 動作確認

```bash
sudo insmod mycounter.ko
sleep 3
cat /dev/mycounter         # 3 くらい
echo 1000 | sudo tee /dev/mycounter
sleep 2
cat /dev/mycounter         # 1002 くらい
sudo rmmod mycounter
```

## 改造ネタ
- **mutex → spinlock_bh に書き換え**（本来あるべき形にする練習）
- **mutex → atomic_long_t に書き換え**（ロックレス版）
- 04 sysfs を追加して `/sys/kernel/mycounter/interval_ms` で周期可変に
- ioctl を追加して「リセット」「一時停止」コマンドを実装
- `current->pid` を read 時に記録し、「最後に読んだプロセス」を別の属性で公開

これで 6 つのモジュールを一通り読み終わりました。お疲れ様でした。