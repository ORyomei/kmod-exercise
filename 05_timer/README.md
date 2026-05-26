# 05_timer 解説

ついに **能動的に動く** カーネルモジュールです。1秒ごとにカーネルログ (`dmesg`) に "tick #N" を出力し続けます。

## 使い方

```bash
cd 05_timer && make
sudo insmod mytimer.ko
sudo dmesg -wH                # リアルタイムで tick が流れる
# 別ターミナルで:
sudo rmmod mytimer            # 止まる
```

ここまでの 02～04 は「ユーザーが触ったときだけ動く受動モジュール」でしたが、05 は **自分で時間を計って勝手にコールバックが発火する** 初の能動モジュールです。

## 主要な概念

### 1. `jiffies` と `HZ`

カーネルの時間管理の基本単位です:

| 名前 | 意味 |
|------|------|
| `jiffies` | システム起動からのタイマー割り込み回数（カウンター） |
| `HZ` | 1秒間に発生するタイマー割り込み回数（コンパイル時定数） |

```c
mod_timer(&my_timer, jiffies + HZ);
```

これは「**現在の jiffies + 1秒分**後にタイマー発火」という意味です。

- `HZ = 250` のカーネルなら → 250 jiffy 後 = 1秒後
- `HZ = 1000` のカーネルなら → 1000 jiffy 後 = 1秒後
- 500ms 後にしたければ `jiffies + HZ/2`
- 100ms 後なら `jiffies + HZ/10`

`HZ` は `/boot/config-$(uname -r)` の `CONFIG_HZ` で見られます。最近のデスクトップ Linux は 250 か 1000 が多いです。

### 2. `struct timer_list`

```c
static struct timer_list my_timer;
```

これがカーネルタイマーの実体。タイマーごとに1つこの構造体を持ち、カーネルが内部のタイマーホイール（時間軸の優先度キューのようなもの）で管理してくれます。

### 3. `timer_setup` (mytimer.c:24)

```c
timer_setup(&my_timer, timer_callback, 0);
```

- 第1引数: 初期化するタイマー
- 第2引数: 発火時に呼ばれるコールバック関数
- 第3引数: フラグ（`0` で通常、`TIMER_DEFERRABLE` でアイドル時に延期可、`TIMER_PINNED` で発火 CPU を固定など）

カーネル 4.14 以前は `init_timer` + `.data` フィールド経由でユーザーデータを渡していましたが、それが廃止されて `timer_setup` に統一されました（型安全のため）。

### 4. `mod_timer` (mytimer.c:25, 18)

```c
mod_timer(&my_timer, jiffies + HZ);
```

「タイマーを発火時刻 `expires` で**有効化** or **再スケジュール**する」関数。
- まだ動いていない → スタート
- 既に動いている → 発火時刻を上書き

似た関数:
| | 動作 |
|---|---|
| `add_timer` | 一回だけ追加。すでに動いてたら NG |
| `mod_timer` | 追加 or 更新。万能。**通常はこれを使う** |
| `del_timer` | 削除。発火中なら待たない |
| `del_timer_sync` | 削除。発火中なら**終わるまで待つ** |

### 5. コールバック内での `mod_timer` ＝ 周期化 (mytimer.c:18)

```c
static void timer_callback(struct timer_list *t)
{
    counter++;
    pr_info("mytimer: tick #%lu\n", counter);
    mod_timer(&my_timer, jiffies + HZ);    // ← 自分で次回をスケジュール
}
```

カーネルタイマーは**ワンショット**（1回発火したら終わり）です。周期タイマーにしたければ、**コールバックの最後で次の発火を自分で予約**します。これが定石パターン。

```
timer_setup (init で1回)
   │
   ▼
mod_timer (init で初回起動)
   │  待機... 1秒...
   ▼
timer_callback 発火
   ├─ 仕事をする
   └─ mod_timer (次回1秒後を予約) ──┐
                                     │
                  待機... 1秒... ◀───┘
                  timer_callback 発火
                  ...（rmmod まで繰り返し）
```

### 6. `del_timer_sync` (mytimer.c:32)

```c
static void __exit mytimer_exit(void)
{
    del_timer_sync(&my_timer);
    ...
}
```

これは **絶対に間違えてはいけない部分**です。`del_timer`（同期なし版）で代用すると重大なバグになります:

```
シナリオ: rmmod の瞬間にちょうどタイマーが発火中だった場合

[CPU 0] rmmod 実行 → mytimer_exit() → del_timer() → モジュール解放
[CPU 1]                          ↑
                          ちょうど timer_callback() を実行中！
                          → 既に解放された .text を実行 → カーネルパニック
```

`del_timer_sync` は「他CPUで実行中なら終わるまで待つ」を保証してくれます。**割り込みコンテキストでない通常モジュールでは必ずこちら**を使う。

## タイマーが動く "コンテキスト"

ここがカーネルタイマーの**最重要ポイント**です。`timer_callback` は通常のプロセスコンテキストではなく、**ソフトIRQ コンテキスト**で実行されます。

これが何を意味するか:

| 制約 | 理由 |
|------|------|
| **スリープしてはいけない** | `current` が意味を持たない／割り込み中なので |
| `mutex_lock` ×, `kmalloc(GFP_KERNEL)` × | 内部でスリープするから |
| `spin_lock`, `kmalloc(GFP_ATOMIC)` ○ | スリープしないものは OK |
| `copy_to_user` ×, `printk`(`pr_info`) ○ | ユーザー空間アクセスはページフォルトで眠る可能性 |
| `current` 参照に意味なし | 割り込まれた "たまたまそこにいた" プロセスが入っているだけ |

`pr_info` は使えるので、今回のコードは安全です。

もし「タイマーで定期的に処理したいけどスリープしたい (例: ファイルアクセス、mutex)」場合は、タイマーから直接やらず:

```c
// タイマー内ではワークキューに投げるだけ
static void timer_callback(struct timer_list *t)
{
    schedule_work(&my_work);    // ワーカースレッドで非同期実行
    mod_timer(t, jiffies + HZ);
}
```

というパターンを使います。あるいは `delayed_work` を直接使う方が今どきは主流です。

## ジッタとドリフト

```c
mod_timer(&my_timer, jiffies + HZ);
```

これだと **「呼ばれた時刻 + 1秒」** なので、コールバック処理が長引くと累積誤差が出ます。
正確に1秒周期にしたければ:

```c
static unsigned long next_expire;
// init
next_expire = jiffies + HZ;
mod_timer(&my_timer, next_expire);
// callback
next_expire += HZ;
mod_timer(&my_timer, next_expire);  // 累積でなく絶対時刻
```

あと、カーネルタイマーは「**最短でこの時刻以降に発火する**」という保証で、正確性は HZ の粒度（1～10ms）に制限されます。
ナノ秒精度が欲しいなら **`hrtimer`**（高分解能タイマー）を使います。

## 02～05 までの位置づけ

| | 何ができた |
|---|---|
| 01 hello | モジュールの最小骨格 |
| 02 proc | `/proc` 経由で **読み取り** インターフェース |
| 03 chardev | `/dev/` 経由で **読み書き** インターフェース |
| 04 sysfs | `/sys/` 経由で **属性 (1値) の読み書き** |
| **05 timer** | **能動的にカーネルが動く**（初の自走モジュール） |

## ここで学ぶポイント

- `jiffies` と `HZ` によるカーネル時間管理
- `timer_list` + `timer_setup` + `mod_timer` の三点セット
- ワンショットタイマーを**コールバック内で再スケジュール**して周期化
- `del_timer_sync` でクリーンアップ時のレース防止
- **ソフトIRQコンテキスト**＝スリープ禁止という制約

## 改造ネタ
- 04 sysfs と組み合わせて、`/sys/kernel/my_module/interval_ms` で周期を可変に
- 04 sysfs と組み合わせて、`counter` を `/sys/.../count` で読み出せるように
- `hrtimer` 版に書き換えてマイクロ秒精度に
- タイマーから `schedule_work` でワークキューに渡し、ワーカー内でファイル書き込み