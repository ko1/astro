# Code Store のロード戦略 (2026-12-03)

焼いたコード (SD) をプロセスがどう見つけ、どう読み込むか。対象は**ローダのある環境の既定構成**
(loader-only、x86-64)。pool 構成 (wasm / `--build` / ローダ無しの arch) は [idea_code_store.md](./idea_code_store.md) §7。
計測の元は `~/ruby/src/trials/2026-12-03-koruby-dlopen-index-cost/` と `.../2026-12-03-koruby-allso-gnuhash/`。

## 1. 要点

| 問い | 答え | どこで |
|---|---|---|
| この形 (hash) は焼いてあるか | `all.so` の **DT_GNU_HASH を直接引く** (表を作らない) | `astro_cs_handle_sym` / `astro_cs_gnuhash_find` |
| 機械語はどこにあるか | `op/SD_<h>.o` (1 形 1 ファイル) | `astro_ld_obj_open` |
| 穴の記述子はどこにあるか | 同じ `op/SD_<h>.o` の `.astro_desc` 節 | `astro_ld_obj_desc` |
| いつ読むか | その body が**初めてディスパッチされたとき** (`KORUBY_INSTANTIATE=first`) | koruby `main.c` |
| どこに置くか | memfd の arena にノードごとに写し、ノードの値で再配置 (copy-and-patch) | `astro_cs_instantiate` |

`all.so` は「何が焼いてあるか」の**名前の表だけ**で、コードもデータも持たない。

## 2. ストアの形

```
code_store/
  c/SD_<h>.c         生成した C
  op/SD_<h>.o        機械語 + .astro_desc 節 (記述子)。-DASTRO_SD_PATCH
  all.so             名前だけ: SD_<h>_desc (値 1 の絶対記号) と astro_cs_names_only
  loader_only        この形のストアであることの印
```

- `all.so` は生成したリンカスクリプト (`SD_<h>_desc = 1;` の並び) と空の `.o` からリンクする。
  リンク: `-shared -nostdlib -s -Wl,-z,noseparate-code -Wl,--hash-style=gnu`。
- `op/` を作ってから `all.so` をリンクするので、名前があれば `.o` もある。
- 名前は `SD_<h>` でなく `SD_<h>_desc`。`SD_<h>` があると「関数として束縛できる」(pool 構成) と読まれるため。
- 大きさ (prelude の 5,657 名): 3,322,736 → 324,368 バイト。内訳は §5。

## 3. 起動から実行まで

1. `astro_cs_init` / `astro_cs_set_preload`: プログラムの `code_store/all.so` と prelude の `preload_store/all.so` を
   `dlopen(RTLD_LAZY)`。名前だけの .so は再配置がほぼ無く、温かいときで約 60 µs (大きさによらない)。
2. ノードを作るとき `astro_cs_load`: `PGSD_<Hopt>` (PG の索引にあれば) → `SD_<Horg>` の順に、
   プログラムの `all.so` → preload の `all.so` で名前を引く。あれば名前を結び `is_specialized` を立てるが、
   dispatcher は**インタプリタのまま**。pool も作らない。
3. その body が初めて走るとき、一度きりのトランポリンが `astro_cs_instantiate` を呼ぶ:
   `op/<SD>.o` を読む (プログラムの store → 無ければ preload の store) → `.astro_desc` から記述子を取り、
   ノードを辿って穴の値を作る → `.text` 等を arena に写して再配置 → dispatcher を差し替え。
   `.astro_desc` は arena に写さない。読んだ `.o` はすぐ捨てる (同じ形の再利用は 1.1 回/形で、残す得が無い)。
4. 一度も走らない body は何も読まない。

## 4. 引く仕組みと、その費用

### 4.1 GNU hash を直接引く

リンカが作る `DT_GNU_HASH` (bloom → bucket → chain) を、`dlinfo(RTLD_DI_LINKMAP)` で得た `.dynamic` から辿る。
glibc の `dlsym` も同じ表を辿るので形式の追加は無い。局所・hidden 記号は飛ばし、`SHN_ABS` は値をそのまま返す。
`DT_GNU_HASH` が無い .so と `ASTRO_CS_NO_SYMIDX=1` は `dlsym` に落ちる (検査用)。

1 回あたり (sp4、ns、時計の約 20 ns を含む):

| | prelude 無い | prelude ある | railsbench 無い | railsbench ある |
|---|---|---|---|---|
| `dlsym` | 90 | 60 | 90〜140 | 80〜150 |
| 起動時に作っていた koruby の表 (廃止) | 40〜50 | 40 | 50 | 60 |
| GNU hash を直接 | 30 | 40 | 30 | 60 |

「無い」は bloom でほぼ即座に落ちる。廃止した表は起動時に全記号を写し直しており (1 記号約 45 ns:
prelude 0.3 ms、railsbench 6.4 万記号で 3 ms)、直接引けばその費用が丸ごと無くなる。

### 4.2 1 形ずつ読む費用 (sp4、温かいとき、300 形の中央値)

| | µs |
|---|---|
| `op/<SD>.o` を読んで ELF を解析 (記述子込み) | 4.4 |
| 同じ形を 1 本ずつ `.so` にして `dlopen` + `dlsym` | 27 |
| 無い `<SD>.o` を `open` (ENOENT、初めての名前) | 5.0 |
| 同 (2 度目、否定 dentry が効く) | 1.4 |
| 無いパスの `.so` を `dlopen` | 1.9 |

## 5. 採らなかったもの

- **起動時に記号表を自前のハッシュ表へ写す** (f5e0f7947 〜 2026-12-03): 引く速さは GNU hash の直接引きと同じで、
  写す費用だけが残る。廃止。
- **記述子を `all.so` に入れる** (`od/` を `-DASTRO_SD_DESC_ONLY` でコンパイルしてリンク): 記述子は `.o` を読むときに
  どうせ手元にあり、`.o` から取っても 4.4 µs のまま (300/300 形でバイト列一致、記述子の節に再配置 0)。
  `all.so` が 10 倍になり、焼きも遅い。廃止。
- **形ごとの `.so`**: `dlopen` が `.o` の読みの約 6 倍、焼くたびにリンクも要る。
- **ファイルの有無で「焼いてあるか」を決める**: 「無い」が 5 µs と、表で引く 0.01〜0.04 µs より 2 桁遅い。
  起動時の store は必ず表で引く。
- **別形式の索引ファイル (bloom filter・trie)**: 1 回引く速さは GNU hash と数 ns〜数十 ns しか違わない。bloom は
  1% の偽陽性で 1 名約 10 ビット (railsbench で約 80 KB)。GNU hash は bloom を前段に持っている。
- **`all.so` をさらに縮める候補**:

  | 手 (prelude 5,657 名) | バイト |
  |---|---|
  | 記述子入り (以前) | 3,322,736 |
  | 名前だけ | 642,512 |
  | `DT_HASH` を落とす (`--hash-style=gnu`) | 605,584 |
  | `.symtab` を strip (`-s`) | 328,464 |
  | ページ境界の詰め物をやめる (`-z noseparate-code`) — **採用** | 324,368 |
  | `_desc` を外す — 見送り (関数名と区別できなくなる) | 295,696 |
  | 名前を C ファイルで生成 — 不採用 (少し大きく、リンクが 2 倍遅い) | — |

## 6. JIT との関係 ([idea_jit.md](./idea_jit.md))

- JIT で焼いたものは JIT server からの Compiled 通知で届くので、「あるか」を `all.so` に聞く必要は無い。
  インタプリタは届いた `x.o` を §3 の 3 と同じ手順で読む。`all.so` は起動時に焼いてあった分の名前表で、`x.o` の読みとは独立。
- 別プロセスが後から焼いたものは起動時の `all.so` には無い。それは L1 への query で知る。
- idea_jit.md §4 の「ローカルは `<hash>.so`」は、作るときに記述子入りの `.o` に直す (§5 の形ごとの `.so` を参照)。

## 7. 残っていること

- B (記述子を `.o` へ) と C (`all.so` を名前だけ) で `p 1` の命令数が 191.18M → 189.04M に減った内訳は見ていない。
- 起動 1 回で「焼いてあるか」を何回引き、何回「無い」か は数えていない。
- 大きな store (railsbench) で A (直接引き) の時間の効果 (見積もり約 3 ms) は測っていない。
