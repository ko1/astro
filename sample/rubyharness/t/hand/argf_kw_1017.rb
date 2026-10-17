# ARGF.gets / readline / readlines / each_line pass chomp: through (2026-10-17)
require "rbconfig"; require "tmpdir"
Dir.mktmpdir do |d|
  File.write("#{d}/a", "a\nb\n"); File.write("#{d}/b", "c\n")
  puts IO.popen([RbConfig.ruby, "-e", 'p ARGF.gets(chomp: true), ARGF.readline(chomp: true), ARGF.readlines(chomp: true)', "#{d}/a", "#{d}/b"], &:read)
  puts IO.popen([RbConfig.ruby, "-e", 'ARGF.each_line(chomp: true) { |l| p l }', "#{d}/a"], &:read)
end
