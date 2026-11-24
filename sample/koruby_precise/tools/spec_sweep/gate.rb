# rubyspec gate: sweep core / language / library through the real mspec (sweep.rb) and compare, file by file,
# with tools/spec_sweep/baseline.tsv.  Driven by CRuby; the spawned interpreter is ./koruby_precise.
#
#   ruby tools/spec_sweep/gate.rb            exit 1 on a regression
#   ruby tools/spec_sweep/gate.rb --update   re-record the baseline (refused while there is a regression)
#   REBASE=1 ... --update                     record it anyway: only when the reference CRuby / spec moved
#   JOBS=n (default 16)   KEEP=out.tsv (keep this run's table)
#
# A regression: a file whose failures + errors rose, a file that no longer reports a summary (WFAIL), or a
# baseline file that is gone.  The sweep is deterministic (three runs on 2026-11-20 gave the same table), so
# there is no tolerance.  More examples / fewer failures / new files are improvements: --update records them.
require 'tmpdir'
HERE = __dir__
BASELINE = "#{HERE}/baseline.tsv"
update = ARGV.include?('--update')
out = ENV['KEEP'] || "#{Dir.tmpdir}/koruby_spec_gate_#{Process.pid}.tsv"
env = { 'SWEEP_TMP' => ENV['SWEEP_TMP'] || '/tmp/ksw' }   # short: library/socket binds UNIX sockets under it (sweep.rb)
system(env, RbConfig.ruby, "#{HERE}/sweep.rb", (ENV['JOBS'] || '16'), out, 'core', 'language', 'library') or abort 'sweep failed'

def load(path)
  File.readlines(path, chomp: true).to_h do |l|
    c = l.split("\t")
    [c[0], c[1] == 'WFAIL' ? :wfail : c[1, 3].map(&:to_i)]   # [examples, failures, errors]
  end
end
cur = load(out)
unless File.exist?(BASELINE)
  abort "no #{BASELINE}: run with --update to record one" unless update
  File.write(BASELINE, File.read(out)); puts "baseline recorded (#{cur.size} files)"; exit 0
end
base = load(BASELINE)
bad = ->(v) { v == :wfail ? Float::INFINITY : v[1] + v[2] }
show = ->(v) { v == :wfail ? 'WFAIL' : "ex=#{v[0]} F=#{v[1]} E=#{v[2]}" }
regress = []; improve = []
base.each do |f, b|
  c = cur[f]
  if c.nil? then regress << "#{f}: gone (was #{show[b]})"
  elsif bad[c] > bad[b] then regress << "#{f}: #{show[b]} -> #{show[c]}"
  elsif bad[c] < bad[b] || (c != :wfail && b != :wfail && c[0] > b[0]) then improve << "#{f}: #{show[b]} -> #{show[c]}"
  end
end
newf = cur.keys - base.keys
newf.each { |f| (bad[cur[f]] > 0 ? regress : improve) << "#{f}: new, #{show[cur[f]]}" }
tot = cur.values.reject { _1 == :wfail }
puts "files=#{cur.size} examples=#{tot.sum { _1[0] }} F=#{tot.sum { _1[1] }} E=#{tot.sum { _1[2] }} WFAIL=#{cur.values.count(:wfail)}"
puts "IMPROVED (#{improve.size}):", improve.first(30).map { "  #{_1}" } unless improve.empty?
File.delete(out) unless ENV['KEEP']
if regress.empty?
  puts 'NO REGRESSIONS'
  if update && (!improve.empty? || cur != base)
    File.write(BASELINE, cur.sort.map { |f, v| v == :wfail ? "#{f}\tWFAIL" : "#{f}\t#{v.join("\t")}\t#{[v[0] - v[1] - v[2], 0].max}" }.join("\n") + "\n")
    puts "baseline updated (#{cur.size} files)"
  end
  exit 0
end
puts "REGRESSIONS (#{regress.size}):", regress.map { "  #{_1}" }
if update && ENV['REBASE'] == '1'
  File.write(BASELINE, cur.sort.map { |f, v| v == :wfail ? "#{f}\tWFAIL" : "#{f}\t#{v.join("\t")}\t#{[v[0] - v[1] - v[2], 0].max}" }.join("\n") + "\n")
  puts "baseline REBASED with the regressions above (#{cur.size} files)"
  exit 0
end
puts 'baseline NOT updated' if update
exit 1
