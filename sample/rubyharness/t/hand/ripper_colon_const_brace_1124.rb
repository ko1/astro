# Ripper: `a::C {}`（:: と定数の名前、括弧も引数も無く波括弧のブロック）は parse.y と同じく command_call（引数 nil）。`a::c {}`・`a.C {}`・`a::C() {}` は call のまま（test_sexp の test_command、11/24）
require "ripper"
p Ripper.sexp("a::C {}")
p Ripper.sexp("A::C { |x| x }")
p Ripper.sexp("a::c {}"), Ripper.sexp("a.C {}"), Ripper.sexp("a::C() {}")
