# 1 ファイルにまとめる: 行頭の require_relative / require（-I で渡した lib 以下にあるもの）をその場に展開する。
# 一度展開したファイルは二度目は消すだけ。lib に無い require（stdlib）は残す。
# usage: ruby bundle.rb [-I lib]... entry.rb > out.rb
libs = []
libs << File.expand_path(ARGV.slice!(0, 2)[1]) while ARGV[0] == "-I"
done = {}

def resolve(libs, name)
  libs.map { |l| File.join(l, name.end_with?(".rb") ? name : "#{name}.rb") }.find { |f| File.file?(f) }
end

expand = lambda do |path|
  path = File.expand_path(path)
  return "" if done[path]
  done[path] = true
  File.read(path).lines.map { |line|
    case line
    when /\A\s*require_relative\s+["']([^"']+)["']\s*(#.*)?$/
      f = File.expand_path($1.end_with?(".rb") ? $1 : "#{$1}.rb", File.dirname(path))
      expand.(f)
    when /\A\s*require\s+["']([^"']+)["']\s*(#.*)?$/
      (f = resolve(libs, $1)) ? expand.(f) : line
    when /\A# frozen_string_literal:/ then ""
    else line
    end
  }.join.then { |s| s.end_with?("\n") ? s : s + "\n" }
end

print expand.(ARGV[0])
