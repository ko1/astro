# 行の coverage: 三項演算子の枝のように同じ行に戻る文は数えない（CRuby の last_line は本体ごと）・resume は動いている間は RuntimeError「coverage measurement is already running」（11/24）
require "coverage"
f = File.expand_path("cov_fixture/ternary_1124.rb", __dir__)
Coverage.start(lines: true)
load f
CoverageSpecsX.sign(1); CoverageSpecsX.sign(-1); CoverageSpecsX.two(2)
p((Coverage.resume rescue [$!.class, $!.message]))
Coverage.suspend
CoverageSpecsX.sign(1)
Coverage.resume
CoverageSpecsX.sign(1)
p Coverage.result[f][:lines]
