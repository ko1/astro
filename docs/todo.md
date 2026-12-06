# ASTro（共通部分）の todo

- [ ] [P3][S] ASTroGen の `--output-dir` が壊れている（2026-12-06 docs 更新で発見、lead がコードで確認）: `lib/astrogen.rb` の `parse_opt` で `opt[:output_dir] = output_file`（未定義の名前）。指定すると NameError のはず（走らせてはいない）。`gen` 側も `:output_dir` を読んでいない。
