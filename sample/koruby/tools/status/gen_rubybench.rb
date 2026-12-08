# Per-benchmark ruby-bench table for sample/koruby/docs/status.html.
#   ruby tools/status/gen_rubybench.rb docs/status.html <benchmarks.list> <ruby-bench/benchmarks.yml> <label>=<log-dir>@<commit>@<date> ...
# The category (headline / other / micro / gc) and description come from ruby-bench's
# benchmarks.yml; an entry without one is "other" there too.
# Log dirs are run_all_sp4.sh outputs (<bench>.<mode>.log with ruby-bench's
# "Average of last N, non-warmup iters: X ms", bake.<bench>.time).  Later runs win for
# a mode they measured, so list them oldest first.  A value that the harness did not
# print stays null (shown as "-"), never 0.
# The JSON replaces the text between `/*RBENCH:BEGIN*/` and `/*RBENCH:END*/`.
require "json"
require "yaml"

# --keep: start from the table already in <status.html> and lay the given runs on top (a refresh run
# measured everything, so its numbers win, and a benchmark it could not measure keeps the earlier one).
keep = ARGV.delete("--keep")
html, list, yml, *specs = ARGV
abort "usage: gen_rubybench.rb [--keep] <status.html> <benchmarks.list> <benchmarks.yml> <label>=<dir>@<commit>@<date> ..." if specs.empty?
meta = YAML.load_file(yml)
base = { runs: [], rows: {} }
if keep
  old = JSON.parse(File.read(html)[%r{/\*RBENCH:BEGIN\*/(.*?)/\*RBENCH:END\*/}m, 1] || abort("no RBENCH markers in #{html}"))
  base[:runs] = old["runs"].map { |r| r.transform_keys(&:to_sym) }
  old["rows"].each { |r| base[:rows][r["b"]] = r }
end
# z / p: 2026-11-13.  q: 2026-11-19 (run 99), PGO with KORUBY_PGCOLD_MIN=1000; p is then KORUBY_TYHINT=1 + KORUBY_PGCOLD=1.
# Those env vars are gone (2026-12-08): p runs taken from then on use the P path (docs/pgo.md, run_all_sp4_p.sh); q has no P equivalent.
MODES = { "cruby" => "c", "yjit" => "y", "zjit" => "z", "koruby" => "k", "koruby_aot" => "a", "koruby_pgo" => "p", "koruby_pgo1000" => "q" }
# bake.<b><suffix>.time → <prefix>bake (wall s), <prefix>bcpu (user + sys s, gcc included; from run 99), <prefix>bake_ok, <prefix>bakr
BAKES = { "" => ["", "a"], ".pgo" => ["p", "p"], ".pgo1000" => ["q", "q"] }
runs = specs.map do |spec|
  label, rest = spec.split("=", 2)
  dir, commit, date = rest.split("@")
  { label: label, dir: dir, commit: commit, date: date }
end
rows = File.readlines(list).map { |l| l.split("\t").first }.map do |b|
  m = meta[b] || {}
  row = (base[:rows][b] || {}).merge("b" => b, "cat" => m["category"] || "other", "desc" => m["desc"])
  runs.each do |r|
    MODES.each do |mode, key|
      f = File.join(r[:dir], "#{b}.#{mode}.log")
      next unless File.exist?(f)
      tx = File.read(f, encoding: "BINARY")
      ms = tx[/Average of last \d+, non-warmup iters: ([\d.]+)ms/, 1]
      next if ms.nil? && row[key]                      # a later run that got no number keeps the earlier one
      row[key] = ms && ms.to_f.round(1)
      row["#{key}r"] = r[:label]
      # run 99: /usr/bin/time's peak RSS (MB), only next to a number and not when bundle install ran under the same time (gem builds)
      hwm = tx.scan(/^# hwm (\d+) KB/).flatten.last
      if ms && hwm && tx !~ /^(Installing|Fetching) / then row["h#{key}"] = (hwm.to_i / 1024.0).round else row.delete("h#{key}") end
    end
    BAKES.each do |suf, (pre, key)|
      t = File.join(r[:dir], "bake.#{b}#{suf}.time")
      next unless File.exist?(t)
      next if row["#{key}r"] && row["#{key}r"] != r[:label] && row["#{pre}bakr"]   # its number is from an earlier run: so is the bake
      tx = File.read(t)
      row["#{pre}bake"] = tx[/bake ([\d.]+) s/, 1]&.to_f&.round
      u, sy = tx.match(/user ([\d.]+) s sys ([\d.]+) s/)&.captures
      if u then row["#{pre}bcpu"] = (u.to_f + sy.to_f).round else row.delete("#{pre}bcpu") end
      row["#{pre}bake_ok"] = tx[/^exit (\d+)/, 1] == "0" && tx[/make_failed (\d+)/, 1].to_i == 0
      row["#{pre}bakr"] = r[:label]
    end
  end
  row
end
out = { runs: base[:runs] + runs.map { |r| r.slice(:label, :commit, :date) }, rows: rows }
src = File.read(html)
src.sub!(%r{/\*RBENCH:BEGIN\*/.*?/\*RBENCH:END\*/}m) { "/*RBENCH:BEGIN*/#{JSON.generate(out)}/*RBENCH:END*/" } or abort "no RBENCH markers in #{html}"
File.write(html, src)
puts "#{rows.size} benchmarks from #{runs.map { _1[:label] }.join(', ')}"
