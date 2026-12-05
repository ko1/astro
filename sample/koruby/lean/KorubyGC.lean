/-
  koruby の GC まわりの規則を、関心ごとに 1 ファイルずつ Lean で証明する（Lean 4 core のみ）。
  `lake build`（または `make lean-check`）で全部を検査する。各ファイルの書き方と一覧は README.md。
-/
import KorubyGC.Rooting
import KorubyGC.RootingCF
import KorubyGC.Borrow
