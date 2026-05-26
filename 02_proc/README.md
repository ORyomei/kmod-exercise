`/proc/my_module` を作ってユーザー空間から read する。

```bash
cd /home/a000410/Projects/test_mod/02_proc
make
sudo insmod myproc.ko
cat /proc/my_module        # "Hello from /proc/my_module!" と表示される
sudo rmmod myproc
make clean
```

ここで学ぶポイント:
- `proc_create()` で proc にエントリを作る
- `proc_ops` 構造体にコールバックを登録
- `copy_to_user()` でカーネル空間 → ユーザー空間にデータを渡す
- `*pos`（offset）を使って read の位置管理をする

動いたら myproc.c を改造して遊んでみるのもいい:
- カーネルの `jiffies` を返すようにする
- `current->pid` を返す（read したプロセスの PID）