# coruby

koruby（`sample/koruby/`）をもとに、保守的な GC で作る Ruby 処理系（2026-12-05 に計画）。
koruby の正確な rooting と比べ、保守的な GC の良い所・悪い所を分析するのが目的。

- `backup/koruby/`: 旧 koruby（libgc の版、2026-12-05 に `sample/koruby/` から移した）。保存用で、移した後はビルドを確かめていない（Makefile の相対パスがずれている）。
