# koruby_precise — GC の規則の Lean による証明

koruby の C のコードが守る GC の規則を、関心ごとに 1 ファイルずつ、小さな抽象機械と検査器と健全性の定理として書く。
Lean 4 core だけ（Mathlib なし）。

```
make lean-check          # = cd lean && lake build（elan の Lean 4.36.0）
```

## 書き方

- 1 つの関心ごと = `KorubyGC/<名前>.lean` の 1 ファイル（`namespace KorubyGC.<名前>`）。`KorubyGC.lean` に import を足す。
- 各ファイルに置くもの:
  1. **抽象機械**: その規則に要るだけの状態と命令。GC は中身を書かず、敵（好きな番地へ動かし、古い番地を無効にする）として置く。
  2. **検査器**: C の側の検査（CodeQL のクエリ・型・実行時のガード）が判定していることを、関数として書く。
  3. **健全性の定理**: 検査器が通すなら、どの GC の起き方でも壊れない。
  4. **負の対照**: 実際に踏んだ落とし穴の形を `example` にし、検査器が弾き、かつ実際に壊れる実行があることを示す。
     前提が崩れたとき（印が嘘など）に壊れる例も置く。
- 先頭のコメントに、モデルの対象（どの文書・どのコードの規則か）と、C の側でその前提を満たしている仕組みを書く。

## 今ある証明

| ファイル | 関心ごと | 主な定理 | C の側 |
|---|---|---|---|
| `KorubyGC/Rooting.lean` | GC をまたいで C のローカルに残る値（根は slots[0, top) と CTX、呼び出しは作業領域を壊してよい） | `run_sound`: `check` を通る命令列は、どの GC でも古い番地を読まない・根に書かない | `codeql/` の value-read / param / objptr-after-gc ほか。「GC を起こさない」印の正直さは `ARO_NOGC_FN`・`codeql/nogc*.ql`（`codeql/README.md` §13） |
| `KorubyGC/RootingCF.lean` | 上に分岐（1 回の実行で変わらない旗）とループを足す | `exec_sound`: 経路を区別する検査器 `checkS` を通るなら、その旗の下のどの実行も fault しない。`kw_safe`: `korb_invoke_method` の kwhash の形は、経路を区別しない検査器（CodeQL の近似 `checkPI`）は弾くが、どの実行も fault しない | value-read-after-gc の上限に残る kwhash の 8 件（codeql/run.sh） |
| `KorubyGC/Borrow.lean` | 借用（`ARO_BORROW`、動く buffer の中を指す生のポインタ）を GC の後で読まない。関数をまたぐ（引数ごとの要約 `rag f i` = GC の後で読みうる、`mg f` = GC を起こしうる） | `main_sound`: 要約が閉じていて各本体が検査を通るなら、どの GC の起き方でも古い借用を読まない。`gap_rejected`: 引数をローカルに写してから GC の後で読む形は、写しを追わない検査器は通すが壊れる実行があり、写しを追う検査器はどの要約でも通さない | `codeql/borrow_after_gc.ql`・`borrow_into_gc_call.ql`。後者は 2026-12-02 まで写しを追っていなかった（このモデルを書いていて見つけ、直した。koruby に該当箇所は 0） |

限界: Rooting / RootingCF は関数をまたがない（Borrow はまたぐが、分岐とループを持たない）。古い番地に別の object が来る（番地の再利用）は捕まらない。
C のコードとは自動ではつながっていない（クエリが検査器と同じことをしているのは人の判断）。

経緯: `~/ruby/src/trials/2026-12-02-koruby-gc-lean-model/`。

## 次の候補（2026-12-02 時点）

過去に踏んだバグと、今 CodeQL や実行時の検査が経験則で守っているものから選んだ。

1. **Rooting の強化**: 分岐とループは RootingCF.lean で済み（2026-12-02）。残りは「GC があってもなくても同じ object を読む」
   （GC の透明性）を定理にして番地の再利用も含めることと、関数をまたぐこと。
2. **借用（`ARO_BORROW`）**: Borrow.lean で済み（2026-12-02）。残りは分岐とループ、引数の評価順
   （unsequenced_gc_arg.ql）、構造体・大域への逃げ（borrow_escape.ql）。
3. **世代別 GC の write barrier**: 「old → young の辺はすべて remembered set にある」を、barrier 付きの書き込みが保ち、
   その不変条件の下で minor GC が生きている young を失わない（copy_gen、VERIFY_WB・wb-holder-buffer・side-table-wb）。
4. **「GC を起こさない」の閉包**: `codeql/nogc.qll` の閉包の定義（直接呼び出し・GC を起こさない型・表の欄）が、
   呼び出しの意味論に対して健全であること。Rooting の前提（印の正直さ）をクエリの定義までつなぐ。
5. **GC の最中の確保を止めるガード**（`gc_copy_gen.c` の gc_enter / gc_leave）: GC の間はどの確保も遅い経路に入って止まり、
   GC の後に利用者の `stress` / `disabled` / 要求がそのまま戻る、という小さな状態機械の証明。
6. **Fiber の切り替え**: 止まっている Fiber のスロットのスタックが根であり続け、切り替えで退避・復元する値
   （`cfunc_link`・`carry_base`）がその Fiber の中を指すこと。
7. **滑らせる compactor の順序**（mark_compact）: 訪れた辺の先を読むと誤る（scan-interior-after-visit）・
   弱参照の掃除は書き換え前の中身を読む（weak-walk-contents）。
8. **コピー GC そのものの正しさ**（Cheney の forwarding で object の graph が同型に写る）。古典的だが重い。

おすすめの順は 3 → 4 → 1。3 は copy_gen 特有の不変条件で、4 は CodeQL とのつながりを作る。

モデルを書くと、検査器（CodeQL のクエリ）が何を追い、何を追わないかを 1 つずつ書き出すことになる。
Borrow ではその途中でクエリの穴が見つかった。新しい関心ごとでは、まずクエリを読んで検査器を書き、
「検査器が通すのに壊れる形」を fixture で CodeQL に流して確かめるとよい。
