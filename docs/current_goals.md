# 現在の目標と優先度

lead と agent は、todo から作業を選ぶときにこの順に従う（進め方は `~/ruby/src/agent-process/PROCESS.md`）。
user の指示で変わったら、このファイルを直す。

## user からの依頼

user から直接頼まれたことは、todo に「user 依頼（日付・原文）」として入れ、下の順位より先に扱う。user が優先度を言ったら（「のんびり」な
ど）それに従う。

## 優先順位（user 2026-11-27）

1. ASTro の原則
2. CRuby 互換
3. 性能

user が貼った元の一覧（2026-11-21 付け）には 2 番目に「unsafe を減らす」があったが、Rust の project 用のもので、ここでは外す
（user 2026-11-27「unsafe 間違えました。Rust 用だった」）。

## todo の札との対応

- [P1]: user 依頼、ASTro の原則に関わるもの（`docs/idea.md`。koruby_precise では `sample/koruby_precise/docs/gc_frame_slots.md` の設計に反する所）。
- [P2]: CRuby 互換（CRuby master との挙動の差。`sample/koruby_precise/docs/todo.md`）。
- [P3]: 性能。

この対応は lead（Claude）が 2026-11-27 に上の順位から起こしたもので、user の言葉ではない。

## 未定

- 「いまの最優先」（1 つだけ）と、常時の agent 数は user がまだ決めていない。決まるまで、lead は自分の判断で新しい agent を起動しない。
