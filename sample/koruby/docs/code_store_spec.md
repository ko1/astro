# code store の置き場と扱い（配布向けの提案仕様、2026-12-07 lead 案）

状態: **了承**（user 2026-12-07「code store の提案はそれでいいかな。ASTro フレームワーク自体にどうフィードバックするかも検討して」。§6 の 3 問は lead のおすすめのとおり: XDG、開発中の木も揃える、build-id に gcc の版を入れる）。§7 は ASTro への反映の案（未了承）。
user 2026-12-07「code store については、提案仕様をまとめてください」。
前提の議論: 配布は Docker イメージ（gcc 込み）と tarball（rbenv / mise）と koruby.wasm。
ソースは astro に残し、配布用のリポジトリを別に作る案（未決）。

## 1. 目的

- インストール先（読み取り専用でもよい）から起動した koruby が、ソースの木なしで動く。
- AOT の結果（SD の .so）は、使う人ごとの書き込める場所に溜まり、次の起動で使われる。
- koruby を入れ替えたら、古い SD は使われない（SEGV しない）。
- 別のプログラムが焼いた SD を誤って使わない（下の §5 の健全性の問題が片付くまでは、分けて置く）。
- 書き込める場所が無くても、焼かずにインタプリタで正しく動く。

## 2. 今の作り（2026-12-07 の master で確かめた事実）

| もの | 今の置き場 | 根拠 |
|---|---|---|
| プログラムの code store | cwd 相対の `code_store/` | `node.c` の `astro_cs_init("code_store", KORUBY_SRC_DIR, …)` |
| プリロード | `KORUBY_SRC_DIR/preload_store/all.so` | `main.c` の `KORUBY_PRELOAD_DIR` |
| 実行時コンパイルのヘッダ | `-I KORUBY_SRC_DIR -I ASTRO_RUNTIME_DIR`（ビルド時の絶対パス） | `main.c` 584 行付近 |
| 置き場の上書き | `ASTRO_CS_STORE_DIR`（ソースは `ASTRO_CS_SRC_DIR`） | `runtime/astro_code_store.c` の `astro_cs_init` |
| 版の判定 | `preload_version()` = exe と prelude の **mtime** の新しい方。store の `version` ファイルと違えば中身を消す | `main.c` `preload_version` / `koruby_store_version`、`astro_cs_check_version` |
| all.so の差し替え | 一時ファイルに link して rename（原子的） | `astro_code_store.c` 1297 行付近 |
| 同時に焼くプロセスの排他 | flock などの排他は無い（rename だけ） | 同上（`flock` は 0 件） |

## 3. 提案

### 3.1 置き場の決め方（上から順に最初に当たったもの）

1. `KORUBY_CODE_STORE`（明示。空文字列なら AOT の store を使わない）
2. `$XDG_CACHE_HOME/koruby/<build-id>/`
3. `$HOME/.cache/koruby/<build-id>/`
4. どれも作れない・書けない → store を使わない（焼かない、読まない）。警告は `-W` のときだけ出す。

`ASTRO_CS_STORE_DIR` は ASTro 共通の開発用として残す（koruby では 1 より弱い）。

### 3.2 build-id

- koruby の実行ファイルと、AOT がコンパイル時に読むヘッダ一式と、gcc の版（`cc -dumpfullversion`）の **中身のハッシュ**（mtime ではない）。
- インストール時（`make install`）に一度だけ計算し、`PREFIX/lib/koruby/<ver>/build-id` に書く。実行時は読むだけ。開発中の木では今の mtime の判定を続けてよい。
- gcc を版に入れる理由: SD は実行時に gcc で作るので、gcc の版で機械語も性能も変わる（例: soundB の no-tree-sra は gcc 15 の SRA への対処）。
- koruby を入れ替える・gcc を更新すると別のディレクトリになるので、古い SD を読む経路が仕組みとして無くなる。古いディレクトリは `--clear-cache` か、下の §3.6 の掃除で消える。

### 3.3 中の分け方

```
<store-root>/<build-id>/
  shared/                 # (将来) 全プログラム共有。§5 が片付くまで使わない
  prog/<key>/             # プログラムごと。key = main スクリプトの実パスの SHA-256 先頭 16 桁
    all.so, version, od/, op/ …   # 今の code_store の中身そのまま
  prog/<key>/origin       # 元のパス（人が見るため。判定には使わない）
```

- `-e` や標準入力のプログラムは key を `-e` とし、焼かない（今の挙動を確かめて合わせる）。
- §5 の健全性の問題が片付いたら、`shared/` 1 つに寄せる（中身で引くストアなので、gem のメソッドなどは全プログラムで使い回せる）。

### 3.4 プリロード（prelude と起動時に読むもの）

- インストール時に焼き、`PREFIX/lib/koruby/<ver>/preload/all.so` に置く（読み取り専用）。
- 実行時はそれを読むだけ。無い・build-id が違うときは、`<store-root>/<build-id>/preload/` に焼き直す（書ければ）。

### 3.5 同時に走るプロセス

- all.so の差し替えは今の「一時ファイル + rename」のまま。
- 焼く（cc を呼んで all.so を作り直す）区間は `prog/<key>/lock` の `flock(LOCK_EX | LOCK_NB)` で 1 プロセスに絞る。取れなかったプロセスは焼かずに進む（待たない）。

### 3.6 大きさと掃除

- `koruby --clear-cache`: `<store-root>` を消す（今の `--ccs` を広げる）。
- 自動の掃除（今の build-id 以外のディレクトリを、最後に使ってから 30 日で消すなど）は最初の版ではしない。必要になってから決める。

### 3.7 ヘッダと gcc

- AOT のヘッダは `PREFIX/lib/koruby/<ver>/include/` に置き、実行時コンパイルの `-I` はそこを指す（実行ファイルの位置から決める。`KORUBY_HOME` で上書き）。
- `cc` が見つからない（tarball を gcc の無い環境で使う）ときは、焼かずにインタプリタで動く。Docker イメージは gcc を固定して同梱する。

### 3.8 wasm

- koruby.wasm は AOT 済みのものを埋め込むので、code store を使わない（今の `KORUBY_EMBED` の経路）。

## 4. 実装の順（案）

1. 再配置: `KORUBY_SRC_DIR` などの焼き込みをやめ、実行ファイルの位置から決める（§3.7）。
2. 置き場の決め方と build-id（§3.1〜3.3）。開発中の木では今の挙動（cwd の `code_store/`）を残すか、同じ決め方に揃えるかは決める（下の §6 の問い 2）。
3. 焼く区間の flock（§3.5）。
4. プリロードをインストール時に焼く（§3.4）。

## 5. 依存: SD の取り違え（健全性、調査中）

- 2026-09-21、cwd の code_store を別のプログラムと共有して、子プロセスが焼いた SD を親が拾い、クラス本体のフレームが `<main>` になった（rubyspec absolute_path_spec）。ノードのハッシュが SD の中身を一意に決め切れていない = ASTro の原則 (4) に反する。
- 手掛かり: docs/usage.md で `void *` のオペランドはハッシュに入らない（「プロセスごとのポインタ」）。SD がその値に依存していれば取り違える。
- user 依頼（2026-12-07）で agent hashA が調べた（`~/ruby/src/trials/2026-12-07-sd-hash-completeness/`、merge 1a990da20）。
  - 9/21 の形（同じ fixtures・共有 store）と、t/hand 177 本（SD 2,827 個）を 1 つの store に焼いて専用 store と比べる試験で、取り違えは 0。
  - 180 ノードの静的監査で、SD が焼くのにハッシュに入らない値は 1 つだけ: `runtime/astro_node.c` の `hash_double` が 64 bit を 32 bit に畳んでいた（`1.5` と `1.5000009536743166` が同じ SD を共有し、AOT で値が化けた。共有 store が無くても 1 本のプログラムの中で起きる）。全 64 bit に直した。`void *`・`@sym` などハッシュに入らないものは、どれも SD が実行時に表から読むので焼き込まれない。
  - 出力は変わらず生成コードだけ違いうるもの（型ヒント・子の no_inline・他サンプルの `@canonical=`）は残る。
  - 結論（lead）: §3.3 の `shared/` に寄せる障害は今のところ見つからない。F6（生成時の検査・検証モード）は、同じ種類の取り違えを今後も機械的に見つける手段として入れる価値がある。

## 7. ASTro フレームワークへの反映（案、未了承）

koruby だけの話ではない。2026-12-07 の master で 27 サンプルが `astro_cs_init` を呼び、**21 本は `astro_cs_init("code_store", ".", 0)`**（cwd の store・ヘッダは cwd から・版の検査なし）。つまり「C を変えても古い SD を使う」「同じ cwd の別プログラムの SD を拾う」は全サンプルに共通する。koruby で作るものの多くは runtime（`runtime/astro_code_store.c`）に置くべき。

| # | 何を | runtime に入れる形 | koruby 側に残るもの |
|---|---|---|---|
| F1 | 置き場の決め方（§3.1） | `astro_cs_open(const struct astro_cs_config *)`: 言語名（`"koruby"`）・build-id・プログラムの key を渡すと、`<LANG>_CODE_STORE` → `$XDG_CACHE_HOME/<lang>/<build-id>/` → `~/.cache/…` → 使わない、の順に決める。今の `astro_cs_init` は残す（引数そのままの開発用） | 言語名と key の決め方 |
| F2 | build-id（§3.2） | runtime が「SD をコンパイルするときの入力」から計算する: 生成 C が `#include` するヘッダの中身・cc のパスと `-dumpfullversion`・CFLAGS。`version` 引数（サンプルが mtime などで手作りしている）は要らなくなる。インストール時に計算して読むだけの形も用意 | なし（版を手で作らない） |
| F3 | 焼く区間の排他（§3.5） | `astro_cs_build` の中で `flock(LOCK_EX\|LOCK_NB)`、取れなければ焼かずに戻る | なし |
| F4 | 層になった store（§3.3〜3.4） | 読む順を「プログラムの store → 共有 store → 読み取り専用の配布 store（今の preload）」の層として持つ。今の `astro_cs_set_preload` を一般化 | どの層に何を焼くか |
| F5 | ヘッダの置き場（§3.7） | ASTro のヘッダ（`runtime/*.h`）を `PREFIX/include/astro/` に入れる `make install` と、場所を返す仕組み（`astro-config --cflags` のようなもの）。サンプルは `ASTRO_RUNTIME_DIR` を焼き込まない | 言語自身のヘッダ（node.h など）の置き場 |
| F6 | 原則 (4) の検査（§5） | (a) astrogen: SD が定数として焼くオペランドは必ずハッシュに入る、ハッシュに入らない種類（`void *` など）は SD が実行時にノードから読む、を生成時に検査してエラーにする。(b) 検証モード `ASTRO_CS_VERIFY=1`: SD ごとにノードの形（オペランドの列）を store に書き、読むときに比べる。違えば取り違えとして報告（ハッシュの衝突・不完全さを実地で見つける） | hashA の結果しだいで個別の修正 |
| F7 | 文書 | `docs/idea_code_store.md` に「store の層・build-id・置き場」を、`docs/usage.md` に新しい API を、`docs/code_store_quirks.md` の罠（cwd の store・mtime の版）は「F1〜F2 で解消」と書き換える | — |

進め方の案:
1. F6 は hashA（§5）の結果を待って決める（原則に関わるので最優先、P1）。
2. F1〜F3 を runtime に入れ、koruby を最初の利用者にする（koruby の §4 の 2〜3 をこの形で作る）。他のサンプルは `astro_cs_init` のままでも動く（互換）。切り替えは各サンプルの作業として後から（memory の決まり「runtime のシグネチャ変更は全サンプルで確認」に従い、既存の関数は変えず新しい関数を足す）。
3. F4・F5 は配布（tarball / Docker）を作るときに。
4. F7 は各段の merge と同時に。

## 6. 決めてほしいこと

1. §3.1 の置き場の決め方（XDG のキャッシュ、書けなければ焼かない）でよいか。
2. 開発中の木（ソースから make したもの）も同じ決め方にするか。今の cwd の `code_store/` は、取り違え（§5）とテストのたびの掃除（`rm -rf code_store`）の元なので、揃える方がよいと lead は考える。ただし gate や rubyspec のスクリプトが cwd の code_store を前提にしている所は書き換えが要る。
3. build-id に gcc の版を入れるか（lead は入れる案）。
