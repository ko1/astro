# リテラルの運び方: `@serialize`（設計案、未実装）

2026-12-07。user との議論で決めた形。プロファイルの仕様（`profile_spec.md`）から分けた話で、ハッシュとは別の用途のもの。

**2026-12-08 追記**: 注釈 `@serialize(名前)` と `@sym` は廃止し、オペランドの型で決める形にした（user「型でわけるのが一番かっこいい」）。`korb_value v@serialize(korb_lit)` は `korb_lit v`、`uint32_t x@sym` は `korb_id x`。型 → 手順の表は koruby の `koruby_gen.rb` の `OPERAND_TYPES`（記録 `~/ruby/src/trials/2026-12-08-koruby-typed-operands/README.md`）。以下の本文は当時の綴りのまま。

## 1. 決めたこと

- リテラルのノードは 2 つにする。Ruby の型ごとには分けない。
  - `node_lit`: ビット列がどのプロセスでも同じ値（Fixnum、flonum、nil、true、false）。今のまま。
  - `node_lit_obj`: 読み込み時に作る値の全部。
- 2 つの本体は同じ `return v`。違いはオペランドの注釈 `@serialize(名前)` だけ。
- object は、値を枠（pool）に登録する時点で作る。初回の実行まで遅らせない。
- リテラルの値は、コードの鍵（H・oH）にもプロファイルの鍵（Hn）にも入れない（即値は今までどおり H に入る）。

```c
NODE_DEF @nogc
node_lit(CTX *c, NODE *n, korb_value *slots, korb_value v)
{ return RESULT_OK(v); }

NODE_DEF @nogc
node_lit_obj(CTX *c, NODE *n, korb_value *slots, korb_value v@serialize(korb_lit))
{ return RESULT_OK(v); }
```

## 2. `@serialize(名前)`

言語側は、その名前で関数を 2 つ用意する。ASTro が知るのはこの 2 つだけで、値の型もバイト列の形も言語側のもの。

```c
void       korb_lit_dump(astro_buf *out, korb_value v);            // 値 → バイト列
korb_value korb_lit_load(CTX *c, const char *bytes, uint32_t len); // バイト列 → 値（ここで object を作る）
```

ASTroGen は `@serialize` の付いたオペランドを次のように扱う。

| 場面 | 扱い |
|---|---|
| ハッシュ | 値を入れない（定数） |
| 焼いたコード | 即値として埋めない。枠から読む |
| `--build` の埋め込み、L2 への送信 | `dump` を呼ぶ |
| 読み込み（枠を埋めるとき） | `load` を呼ぶ |
| GC | 値の型が言語の値なら、枠を GC のルートにする。object が動いたら GC が枠を書き換える |

- interp も同じ。ノードは枠の番号を持ち、生成した DISPATCH が枠から読んで本体に渡す。
- 本体は毎回枠から読むので、object を動かない領域に置く必要はない。

## 3. バイト列の形（koruby の `korb_lit`）

タグ 1 バイトと中身の並び。入れ子にできる。

| タグ | 値 | 中身 |
|---|---|---|
| `0` `T` `F` | nil / true / false | なし |
| `i` | 整数 | 符号、長さ、絶対値のバイト列 |
| `f` | Float | IEEE 754 の 8 バイト |
| `:` | シンボル | 長さ、名前のバイト列 |
| `"` | 凍結した文字列 | エンコーディング、長さ、バイト列 |
| `/` | Regexp | フラグ、文字列 |
| `r` | Rational | 整数を 2 つ |
| `c` | Complex | 値を 2 つ |
| `.` | Range | 端を含むか、値を 2 つ |
| `[` `{` | 凍結した配列・Hash | 個数、値の並び（今は使わない） |

- 整数は 1 種類。Fixnum か Bignum かは読む側が大きさで決める。Float の flonum と箱も同じ。値の表現が変わってもバイト列は変わらない。
- `node_lit` の 1 語も、運ぶとき（埋め込み・L2）はこの形にする。
- Marshal は使わない。読むときに Ruby のメソッドが走り、prelude 自身のリテラルを読む時点では使えない。

## 4. ノードの移り先

| 今のノード | 移り先 |
|---|---|
| `node_lit`（即値） | `node_lit` |
| `node_lit`（シンボル） | `node_lit_obj`（`hash_call` と `koruby_emit_value` の「シンボルなら別扱い」が消える） |
| `node_bignum`、`node_rational`、`node_rational_big`、`node_regexp`、`node_range_lit`、`node_str_frozen` | `node_lit_obj` |
| `node_float` | flonum は `node_lit`、それ以外は `node_lit_obj` |
| `node_imaginary`（中身がリテラル） | `node_lit_obj` |
| `node_str`、`node_str_chilled`、`*_dbg`、`node_str_enc`（凍結以外） | 残す（毎回新しい文字列を作る） |
| `node_str_freeze_lit` | 残す（再定義の検査がある） |

## 5. 同一性

CRuby 4.0.10 と koruby `--plain` で確かめた（2026-12-07。基準の master では取っていない）。

| リテラル（同じ場所を 2 回評価して `equal?`） | CRuby | koruby（今） |
|---|---|---|
| Bignum、Float `2.0`、Regexp、Range、凍結文字列 | 同じ | 同じ |
| `3r`、大きい Rational、`2i` | 同じ | 別の物 |

- Rational と Complex の違いは、この設計で直る。
- 別の場所の同じリテラル（`/x/` と `/x/`、Bignum、Rational、Range）は CRuby でも別の物。枠はノードごとで、バイト列での共有はしない。
- 凍結した文字列だけは別の場所でも同じ物。`load` が fstring の表を引く。

## 6. `@sym` との関係

- `@sym`（シンボルの番号。名前で運び、読み込み時に番号に戻す）は、`@serialize(korb_sym)` の 1 例と見なせる。
- Hn に名前を入れるのは今の `@sym` のオペランドだけ。寄せるなら「Hn に入れる」は別の印にする（例: `uint32_t mid@serialize(korb_sym)@profile_key` = `dump` したバイト列を Hn に足す）。`node_lit_obj` には付けない。
- `node_embed.c` の手書きの出力関数（キーワード引数の表、パターンなど）も、同じ仕組みに寄せられる。寄せるかは後で決める。

## 7. 確かめていないこと

- 枠を GC のルートにする方法。patch 束縛（即値として機械語に埋める方式）では枠が無いので、`@serialize` のオペランドだけ間接にする必要がある。
- interp が枠から 1 回読む分の重さ（今の `node_regexp` と同じ 1 回の読み出し）。
- 使わない Regexp も読み込み時にコンパイルすることの、起動時間への影響（Rails のように数が多い場合）。重ければ、Regexp の中身のコンパイルだけを初回の照合まで遅らせる。
- ノードの単位が major GC で解放されるときの、枠の解放。
- 今の埋め込みは C の式を出している（`koruby_emit_intern` など）。バイト列 + `load` の呼び出しに替える変更の大きさ。
- シンボルの名前にエンコーディングの番号が要るか。

### 7.1 コードで確かめたこと（2026-12-07）

- 今のシンボルのリテラルは、pool 方式では `HOLE_U64`（`koruby_gen.rb:783-798`）。束縛のときにノードの値を pool の枠 `P[k]` に写す。
- ヒープの値を同じように写すと、object が動いたとき `P[k]` が古くなる。pool は共有の機械語ごとにあり、GC は走査していない。
- なので枠は pool の中でなく、VM のリテラルの表（GC のルート。今の `once_vals` と同じ扱い）に置き、穴はその枠の番地（`HOLE_PTR`）にするのが素直。表を伸ばしても枠の番地が変わらないよう、表は固定長の塊をつなぐ形にする。読み出しは 1 回（今の `node_regexp` は `rc->idx_plus1` と `once_vals[…]` の 2 回）。
- この形なら patch 束縛でも、埋めるのは枠の番地なので成り立つ。

### 7.2 parse の最中には object を作れない（2026-12-07、実装の 1 回目で判明）

- koruby の parse は GC を起こしてはいけない区間（`korb_runtime.c:25790` 付近: 動く String の中身を `korb_str_ptr(s)` で渡し、`/* immortal AST; no GC */`、ソースの String を root するのは parse の後）。parse の入口には `slots` も無い。
- なので「枠の登録」と「object を作る」を分ける。parse は `dump` のバイト列を持つ未充填の枠を登録するだけにし、parse の直後（GC してよい点。今 `korb_flush_parse_warnings_r` を呼んでいる所）に、まとめて `load` で埋める。初回の実行より前に必ず埋まる。
- parse から来た値も、埋め込みや L2 から来た値も、「バイト列 → `load`」の 1 本の経路になる。`load` は `slots` を受け取る。
- 埋め忘れた経路があると、未充填の枠が読まれる。未充填の枠には使われたらすぐ分かる値を入れ、テストでは parse の出口で全部埋まっているかを調べる。

### 7.3 置き場をピン領域に変える（2026-12-07 決定。実装は branch `litser-pin`、全体の関門は未実施）

user「それだと間接参照 1 つ増えるよね。よくないよ」「B でいいかな」。

- object はピン領域（GC が走査するが動かさない領域。`aro_gc_alloc_pinned_raw`、今はクラスが入っている）に作る。ノードは値の 1 語をそのまま持つ（§2 の「枠から読む」をやめる）。焼いたコードは今のシンボルのリテラルと同じ読み方。
- ピン領域は GC のルートではなく、届かなくなれば回収される。リテラルの表はルートとして残し（実行時には読まない）、ノードの単位が死んだら外す。
- 独自管理の領域（CRuby の fakestr のような形）は採らない。リテラルの値は eval の外へ持ち出されるので、寿命がノードと違う（`$x = eval("10**30 のリテラル")` の後でノードの単位が解放される）。GC が届くかどうかを見る必要がある。
- ピン領域の無い backend（`GC=copy`・`copy_gen` 以外）は §2 の枠の形を残す。
- 調べること: eval を繰り返すと隔離（回収した場所をすぐ再利用しない仕組み。16384 個でキャッシュを全部捨てる）がたまる頻度。多ければリテラル用に隔離を通さない道を足す。
- 次の候補（やらない）: 独自の領域 + GC は印だけ。`--build` で読み込み時に何も作らない形にしたくなったら。

## 8. 経緯（取り下げた案）

- `node_lit_obj(bytes, len, cell@ref)` で初回に作る案: user「pool に登録するタイミングで object を構築しましょう。node lit と body は同じです」で取り下げ。
- ノードを `node_lit` 1 つにして、object をピン領域に置く案: user「node lit obj でもいいよ。v にアノテーションするなどして」で、注釈で分ける形に。枠を GC のルートにすればピン領域は要らない。
- 注釈の名前 `@pool`: 理由は「読み込み時に作る」ことなので、手法を指定する形に（user「シリアライズ手法を指定、でもいいけど」）。
- 注釈の名前 `@ser`: user「ser はわかりづらいよ」で `@serialize` に。
