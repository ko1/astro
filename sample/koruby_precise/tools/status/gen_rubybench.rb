# Per-benchmark ruby-bench table for sample/koruby_precise/docs/status.html.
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
  old["rows"].each { |r| base[:rows][r["b"]] = r.transform_keys { |k| %w[b cat desc bake bake_ok bakr pbake pbake_ok pbakr].include?(k) ? k.to_sym : k } }
end
MODES = { "cruby" => "c", "yjit" => "y", "zjit" => "z", "koruby" => "k", "koruby_aot" => "a", "koruby_pgo" => "p" }   # z / p: 2026-11-13
runs = specs.map do |spec|
  label, rest = spec.split("=", 2)
  dir, commit, date = rest.split("@")
  { label: label, dir: dir, commit: commit, date: date }
end
rows = File.readlines(list).map { |l| l.split("\t").first }.map do |b|
  m = meta[b] || {}
  row = (base[:rows][b] || {}).merge(b: b, cat: m["category"] || "other", desc: m["desc"])
  runs.each do |r|
    MODES.each do |mode, key|
      f = File.join(r[:dir], "#{b}.#{mode}.log")
      next unless File.exist?(f)
      ms = File.read(f, encoding: "BINARY")[/Average of last \d+, non-warmup iters: ([\d.]+)ms/, 1]
      next if ms.nil? && row[key]                      # a later run that got no number keeps the earlier one
      row[key] = ms && ms.to_f.round(1)
      row["#{key}r"] = r[:label]
    end
    pt = File.join(r[:dir], "bake.#{b}.pgo.time")   # the PGO bake (KORUBY_TYHINT=1), its own columns
    if File.exist?(pt) && (row["pr"].nil? || row["pr"] == r[:label])
      tx = File.read(pt)
      row[:pbake] = tx[/bake ([\d.]+) s/, 1]&.to_f&.round
      row[:pbake_ok] = tx[/^exit (\d+)/, 1] == "0"
      row[:pbakr] = r[:label]
    end
    t = File.join(r[:dir], "bake.#{b}.time")
    next unless File.exist?(t)
    next if row["ar"] && row["ar"] != r[:label] && row[:bakr]   # its AOT number is from an earlier run: so is the bake
    tx = File.read(t)
    row[:bake] = tx[/bake ([\d.]+) s/, 1]&.to_f&.round
    row[:bake_ok] = tx[/^exit (\d+)/, 1] == "0"
    row[:bakr] = r[:label]
  end
  row
end
out = { runs: base[:runs] + runs.map { |r| r.slice(:label, :commit, :date) }, rows: rows }
src = File.read(html)
src.sub!(%r{/\*RBENCH:BEGIN\*/.*?/\*RBENCH:END\*/}m) { "/*RBENCH:BEGIN*/#{JSON.generate(out)}/*RBENCH:END*/" } or abort "no RBENCH markers in #{html}"
File.write(html, src)
puts "#{rows.size} benchmarks from #{runs.map { _1[:label] }.join(', ')}"
