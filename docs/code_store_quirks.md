# ASTro Code Store — 実装上の罠メモ

ASTro の code store (`runtime/astro_code_store.c`) は runtime で `SD_<hash>.c` を
吐き → `make` で `all.so` にリンク → `dlopen` + `dlsym` で dispatcher を差し替える、
という仕組み。この際に踏んだ罠と暫定対処を残しておく。
patch SD をコピーで読む自前ローダ (`runtime/astro_loader.c`) は実装済みだが、使うのは opt-in した言語
(2026-12-06 時点で koruby だけ) の x86-64 Linux だけで、他は dlopen のまま。patch ストアでも名前だけの
`all.so` は dlopen する ([idea_code_store.md](./idea_code_store.md) §2.2)。

## 罠 1: `dlopen(3)` はパス名キャッシュ

glibc の `dlopen` は、既にロード済みの共有オブジェクトをパス名で識別する。

```c
h1 = dlopen("/tmp/lib.so", RTLD_LAZY);
// ディスク上の /tmp/lib.so を mv で別ファイルに置き換え (inode は変わる)
h2 = dlopen("/tmp/lib.so", RTLD_LAZY);
// h1 == h2.  新しい /tmp/lib.so のシンボルは dlsym で見えない。
```

`man dlopen` には "If the object is already loaded ... the same handle is
returned" とだけ書いてあり inode ベースに見えるが、実装 (glibc `elf/dl-open.c`,
`elf/dl-load.c`) は `l_name` / `l_libname` — つまりパス名を優先して突き合わせる。
inode チェックは `RTLD_NOLOAD` 等の限定的な経路でしか走らない。

再現:
```sh
cat > dlt.c <<'EOF'
#include <dlfcn.h>
#include <stdio.h>
int main() {
    void *h1 = dlopen("/tmp/lib.so", RTLD_LAZY);
    getchar(); // ここで /tmp/lib.so を新しい .so で置き換える
    void *h2 = dlopen("/tmp/lib.so", RTLD_LAZY);
    printf("same=%d\n", h1 == h2); // → same=1
}
EOF
```

**暫定対処** (`astro_cs_reload`): リロードごとに `all.<pid>.<N>.so` (`N` は世代
カウンタ、pid は同時に動く別プロセスとの衝突よけ) というユニークなパス名でハードリンク
(別ファイルシステムなら cp) してから `dlopen` し、すぐ unlink する。dlopen 中は inode が残るので
動いているコードは壊れず、ディレクトリには何も残らない。
古いハンドルは dlclose しない — 既存ノードが関数ポインタを持っている。

## 罠 2: `all.so` を上書き中に読まれる可能性

`make` のデフォルトレシピ `$(CC) -shared -o all.so $^` はリンク中のファイルが
他プロセス (or 他スレッド) から途中状態で見える。`dlopen` された瞬間に
リンクが終わっていないと壊れたハンドルになる。

**暫定対処** (`astro_cs_build`): `all.tmp.so` にリンクし、終わったら `mv` で
`all.so` に atomic rename。リンク中の不完全な `all.so` は決して見えない。

## 罠 3: ノードは古い dlopen ハンドルを参照し続ける

`astro_cs_load` などで AST ノードの `dispatcher` を書き換えた後、そのポインタは
特定の `all.<pid>.<N>.so` の内部を指している。その .so を dlclose してしまうと
ノードの次回 EVAL が無効ポインタ呼び出しになる。

**暫定対処**: dlclose しない。マップは process 終了まで残す。`all.<N>.so`
世代別ファイル方式とも整合する。

## 活用 1: preload handle で「固定コード」を1回だけ焼く (`astro_cs_set_preload`)

プログラム間で**不変な AST** (言語の prelude / 標準ライブラリを言語自身で書いた
もの) は、毎回プログラムの `code_store` に焼くと cold-bake が無駄に膨らむ。実例:
koruby は Enumerable prelude を Ruby で持ち、`p 1+2` の cold `--aot-compile`
でも prelude の **SD 73個** + 自分の 1個を焼いていた (時間のほぼ全部が prelude)。

`astro_cs_set_preload(path)` は **2 つ目の .so を fallback handle として dlopen** する
opt-in API。`astro_cs_load` の dlsym は `all.so` (= プログラムの code store) で空振り
した時だけ preload を見る。embedder 側は:

1. 固定 AST (prelude) を専用 store_dir に **1回だけ** bake → `preload_store/all.so`
   (`astro_cs_init(preload_dir,…)` → `astro_cs_compile` 各 entry → `astro_cs_build`)。
   再 bake は **stale 時のみ** (store version = binary mtime で `astro_cs_init` が
   自動 clear)。
2. 毎回 `astro_cs_set_preload("preload_store/all.so")` で dlopen。
3. プログラムの bake では固定 AST entry を **skip** (preload が持つので)。

注意点:
- **stale な preload を load しない**。binary を rebuild すると SD の ABI
  (node_eval.c のインライン本体) が変わるので、binary より古い preload.so は
  load せず interp に fallback させる (mtime 比較)。version clear だけでは
  「古い .so を dlopen 済み」を防げない。
- preload handle は `set_preload` を呼んだ embedder だけで有効。呼ばないサンプルは
  `preload_handle == NULL` で完全に従来挙動 (additive な変更)。
- handle は dlclose しない (罠 3 と同じ。specialize 済みノードが指す)。

koruby の実装は `main.c` の `ensure_preload` / `bake_code_store`、
仕様は `sample/koruby/docs/v2_spec.md §3.4`。

## なぜ "自前ローダー" で解消するのか

上記 3 件は全部 "共有ライブラリ" の枠にこだわるから起きる:

- パス名キャッシュ → ELF relocation を自前で解決すれば回避
- `all.so` の atomic 差し替え → そもそも中間ファイルがない
- dlclose できない → ページ単位で個別に mmap しておけば不要部分だけ
  munmap できる

"copy & patch + ELF relocation" 方式のローダは 2026-09 から `runtime/astro_loader.c` にある
(x86-64 Linux、`ASTRO_NODEHEAD_POOL` で opt-in した言語だけ。設計は
[idea_code_store.md](./idea_code_store.md) 第 2 章)。plain / pool の SD は今も dlopen なので、
本メモの暫定対処はそのまま要る。

## 参考

- glibc `elf/dl-open.c` / `elf/dl-load.c` — 実装
- CPython JIT (PEP 744): 同じ理由で自前ローダーを選択している
- OpenJ9 Shared Classes Cache: AOT コードの validation + relocation を 2 フェーズロード

## `--compiled-only` の compile-miss は preload_store の焼き順で偽陽性になる (2026-09-13)

`preload_store/` は prelude のボディを焼いたもので、**走らせたプログラムが必要とした分だけ
遅延的に溜まる**。そのため、A を焼いた後に B を `--compiled-only` で走らせると、
B が使う prelude のボディがまだ preload に無く、

```
--compiled-only: AOT compile-miss — interpreter dispatch reached for body 'class'
(node DISPATCH_node_entry); it was not baked (hash mismatch or not specialized).
```

が出る。**コードの退行ではない。** 2026-09-13 にこれで 2 回「退行だ」と誤判定した。

正しい手順は、対象プログラムごとに **両方のストアを消してから対象を焼く**:

```sh
rm -rf <tree>/sample/koruby/preload_store   # prelude 側
rm -rf code_store                                   # 実行する cwd 側
<binary> --aot-compile target.rb
<binary> --compiled-only target.rb
```

C を変更してビルドし直した直後も同じ (`feedback_stale_code_store_after_c_change`)。
片方だけ消すと、消していない側が古いまま残って同じ誤検知になる。
