# rubyharness は別の repo に移りました

2026-11-26 から、rubyharness（差分テストとベンチの共通部品）は独立した repo です。

- 場所: `~/ruby/rubyharness`（branch main）。astro 0aa6f0ff0 までの履歴は `git subtree split` で引き継いでいます。
- 使い方: 各サンプルの Makefile は `RUBYHARNESS ?= $(HOME)/ruby/rubyharness` を見ます（koruby_precise は 7c3132700 から）。
- 新しいテスト（t/hand など）とハーネスの変更は、~/ruby/rubyharness に commit してください。

このディレクトリを直接参照している古い trial のスクリプトは、`~/ruby/rubyharness` を指すように直してから使ってください。
