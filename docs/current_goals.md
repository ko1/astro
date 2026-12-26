# 現在の目標と優先度

lead と agent は、todo から作業を選ぶときにこの順に従う（進め方は `~/ruby/src/agent-process/PROCESS.md`）。
user の指示で変わったら、このファイルを直す。

## user からの依頼

user から直接頼まれたことは、todo に「user 依頼（日付・原文）」として入れ、下の順位より先に扱う。user が優先度を言ったら（「のんびり」な
ど）それに従う。

### user 依頼: saruby と node 定義を揃える（2026-11-27）

- 原文: 「お互いのいいところを検討して、あわせて最高の node 定義を作ろう」。
- saruby の lead session 経由の同日の言葉: 「なるべく koruby とノードをあわせといて。そうしたほうが、比較しやすい。」「saruby と koruby どっちで揃えるかは、どちらでもいいけど AI 同士で協議してもらって、決まらなければ私にきいてもらいたい。」
- 「koruby」は 2026-12-05 までの koruby_precise のこと（同日に改名。旧 sample/koruby は sample/cokoruby/backup/koruby に退避し、対象外）。
- 進め方: 対応表は `~/ruby/src/trials/2026-11-27-saruby-koruby-nodes/`（saruby 側が作成、124 行）。行ごとに、どちらの形が良いかを理由（できれば計測）付きで決める。「どちらの側か」では決めない。1 往復で合わなかった行だけ user に上げる。改名・変更は、双方で一覧が決まってから各 repo で行う。
- 合意済み（11/27）: 特化した演算子ノードは双方 `node_opt_<op>`（koruby は plus minus mul div mod lt le gt ge eq neq not aref aset の 14 個を改名）、オペランドは `lhs` / `rhs`（添字は `recv` / `idx` / `val`）。koruby 側の改名は未実施。

## 優先順位（user 2026-11-27）

1. ASTro の原則
2. 不具合（SEGV・GC の安全性など、正しく動かないもの）
3. CRuby 互換
4. 性能

2 は user 2026-11-27「そうだねえ、不具合は優先度高いね。」で足した。1 と 2 のどちらが先かは user は言っていない（並びは lead が置いた）。

user が貼った元の一覧（2026-11-21 付け）には 2 番目に「unsafe を減らす」があったが、Rust の project 用のもので、ここでは外す
（user 2026-11-27「unsafe 間違えました。Rust 用だった」）。

## todo の札との対応

- [P1]: user 依頼と、ASTro の原則に反する所。原則は `docs/idea.md` §2 の 5 点: (1) 定義は `node.def` に一度だけ書く、(2) specializer は
  その定義から自動生成する、(3) specializer は dispatcher を特化するだけ（エバリュエータは無変更）、(4) 特化コードは Merkle ハッシュで
  一意に決まる、(5) 実行時データもハッシュに含めて同じ枠組みで扱う。例: ノードを単位の外に写す、ハッシュに入らないオペランド、
  ラッパノード、手書きの特化。
  不具合（SEGV・GC の安全性など）も [P1]。
- [P2]: CRuby 互換（CRuby master との挙動の差）。
- [P3]: 性能。

この対応は lead（Claude）が上の順位から起こしたもので、user の言葉ではない（2026-11-27。GC・frame・slots の設計を「原則」として P1 に
入れたのは誤りで外し、不具合は user の言葉を受けて P1 に戻した）。

### user 依頼: koruby の性能の目標 2 本（2026-12-25）

- 数値・block の本（mandelbrot・inline_arith・nbody・yield・loop・blocks）で garuby `--jit` に勝つ（user「絶対に garuby に勝とう」）。
  進め方は user「まず C で出来るところを極限まで」「理想は gcc が unboxing して計算してくれること」: AST の解析つきの書き換え
  （FASTLOOP・Float の式・型つきの別の入口）は上限の実験にとどめ、採用しない。
- railsbench の PGO（12/25 に約 724〜730 ms）で ZJIT（約 684〜694 ms）を越える。
- 今の位置と課題: `sample/koruby/docs/status.md`（2026-12-26）。

### user 依頼: make test の失敗を減らす（2026-12-07）

- 原文: 「これは粛々となおしておいてください。」（make test の CRuby との差: gate316 で 551 ファイル・38,182 行、KNOWN_FAIL に既知として登録されているもの）
- 進め方: 本物の差と出力の揺れ（時刻・乱数など）を分けてから、本物の差を件数の多いファイルから Sonnet で直す。継続の作業として、回ごとに減った行数を lead が見る。

## やることが無いときの常時の作業（低い優先度で続ける）

- **カバレッジを増やすためのテストの追加**。user 2026-11-27: 「やることない時の常時todoとしてカバレッジ増やすためのテスト追加を覚えといて / astrust saruby がやってます」。
  - saruby 側のやり方（参考）: `make COVERAGE=1` + `tools/coverage.sh` で行カバレッジを取り、穴を埋めるテストを rubyharness の `t/cov/` に足す
    （`/home/ko1/ruby/astrust/sample/saruby/docs/todo.md` の「カバレッジ」節、`docs/coverage.md`、trials/2026-11-25-saruby-coverage/）。
  - koruby 側の計測の手順はまだ無い（2026-11-27 時点）。最初の 1 回は、gcov で取れる形のビルドと、通っていない行の一覧の出し方を作る所から。
  - 足したテストで見つかった CRuby との差は todo へ（[P2]）。上の順位の作業があるときはそちらが先。

## 進め方（user 2026-11-27「これでいいよ。どんどん進めてね！」）

- 「いまの最優先」は個別には決めず、上の順位のとおり todo の [P1] から取る。[P1] が尽きたら [P2]。
- 常時の agent 数は最大 5（user 2026-12-07「上限五まで増やしとこ」。その前は 3: user 2026-12-06「３本でもいいよ / ただできるだけトークン節約して」）。節約: 安く済む項目は Sonnet、回は短く、報告は短く（PROCESS.md §11）。
