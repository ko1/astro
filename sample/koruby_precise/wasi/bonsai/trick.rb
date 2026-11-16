# TRICK（https://github.com/tric 、各回とも MIT）の作品を、ページが読む 1 つの JSON にまとめる。
# 作品は entry.rb という名前のファイルとして、引数つきで走らせる（__FILE__ を読む・load する作品があるため）。
# usage: ruby trick.rb [--gem <gem のディレクトリ>]... <tric/trickYYYY の clone>... > data/trick.txt
#   --gem: 作品が require する bundled gem（今は matrix）。lib/ 以下を作品のファイルに入れ、RUBYLIB=lib で走らせる。
require "json"

gem_dirs = []
gem_dirs << ARGV.slice!(ARGV.index("--gem"), 2).last while ARGV.include?("--gem")
abort "usage: ruby trick.rb [--gem <gem のディレクトリ>]... <tric/trickYYYY の clone>... > data/trick.txt" if ARGV.empty?

# ブラウザで動かない作品は入れていない（2015/eregon: WASI の Fiber、2022/06-mame: エンジンの呼び出しスタック。
# wasi/bonsai/README.md）。
# "年/ディレクトリ" => [賞（README で作品と結び付けられないものは空）, 作者, 引数, 間引き, entry.rb のほかに置くファイル]
ENTRIES = {
  "2013/kinaba"          => ['Gold "Best pangram"',                        "kinaba",                  %w[entry.rb],       5,    []],
  "2013/yoshi-taka"      => ['"Most characteristic"',                      "yoshi-taka",              %w[entry.rb],       1,   []],
  "2015/ko1_2"           => ["",                                           "Koichi Sasada (ko1)",     %w[entry.rb],       1,    []],
  "2015/ksk_1"           => ["",                                           "Keisuke Nakano",          %w[entry.rb 27],    50,   []],
  "2015/ksk_2"           => ["",                                           "Keisuke Nakano",          %w[entry.rb uf20-01.cnf], 50, %w[uf20-01.cnf]],
  "2015/monae"           => ['Bronze "Doubling amphisbaena award"',        "monae",                   %w[entry.rb],       20,   []],
  "2015/unak"            => ['shinh award "Most fragile"',                 "NAKAMURA Usaku",          %w[entry.rb],       5,    []],
  "2018/02-mame"         => ['2nd (Silver) "Best spiral"',                 "Yusuke Endoh",            %w[entry.rb],       5,    []],
  "2018/06-mame"         => ['6th & eban award "Most reversible"',         "Yusuke Endoh",            %w[entry.rb entry.rb], 5, []],
  "2018/09-yhara"        => ['9th "Most (un)readable"',                    "Yutaka HARA",             %w[entry.rb],       5,    []],
  "2018/10-tompng"       => ['10th & matz award "Best double meaning"',   "Tomoya Ishida (tompng)",  %w[entry.rb],       5,    []],
  "2018/11-tompng"       => ['11th & eto award "Most attractive"',         "Tomoya Ishida (tompng)",  %w[entry.rb],       1000, []],
  "2022/01-tompng"       => ['Gold "Best fishbowl"',                       "Tomoya Ishida (tompng)",  %w[entry.rb],       1000, []],
  "2022/03-mame"         => ['Bronze "Most anti-gravity"',                 "Yusuke Endoh",            %w[entry.rb],       1,   []],
  "2022/04-tompng"       => ['shinh award "Most orderly code"',            "Tomoya Ishida (tompng)",  %w[entry.rb],       200,  []],
  "2022/05-yhara"        => ["",                                           "Yutaka HARA",             %w[entry.rb],       1000, []],
  "2022/07-lonelyelk"    => ['matz award "Most reactive and diffusive"',   "Sergey Kruk",             %w[entry.rb],       1000, []],
  "2022/08-yhara"        => ["",                                           "Yutaka HARA",             %w[entry.rb],       5,    []],
  "2022/10-jimlock"      => ['mame award "Most calculating"',              "SAITOH Jinroq",           %w[entry.rb],       5,    []],
  "2025/01-omoikane"     => ['1st "Most revolutionary"',                   "Don Yang",                %w[entry.rb entry.rb], 50, []],
  "2025/05-tompng"       => ['5th "Most maintainable"',                    "Tomoya Ishida",           %w[entry.rb],       100,  []],
  "2025/06-mame"         => ['flagitious award "Best bonus"',              "Yusuke Endoh",            %w[entry.rb trick.txt], 5, %w[trick.txt]],
  "2025/07-ko1"          => ['shinh award "Most it-tensive"',              "Koichi Sasada",           %w[entry.rb],       5,    []],
  "2025/08-beta_chelsea" => ['yhara award "Most natural"',                 "beta_chelsea",            %w[entry.rb],       1000, []],
  "2025/11-shinh"        => ['matz award "Best fadeaway"',                 "Shinichiro Hamaji",       %w[entry.rb entry.rb], 5, []],
  "2025/13-yoshi-taka"   => ['leonid award "Most harmful"',                "yoshi-taka",              %w[entry.rb],       5,    []],
}

GEMS = { "2022/01-tompng" => %w[matrix] }   # 作品 => 使う bundled gem（--gem で渡す）

PERIODS = [1, 2, 5, 20, 50, 100, 200, 500, 1000, 10000]   # index.html の #period の選択肢。無い値だと間引きが空になり光らない

# gem: lib/ 以下のファイル、版、ライセンス（matrix は Ruby / BSD-2-Clause: COPYING と BSDL）
gems = gem_dirs.to_h do |dir|
  m = File.basename(dir).match(/\A(.+)-(\d[\d.]*)\z/) or abort "#{dir}: <名前>-<版> のディレクトリではない"
  name, version = m.captures
  lib = File.join(dir, "lib")
  files = Dir.glob("**/*.rb", base: lib).sort.to_h { |f| ["lib/#{f}", File.read(File.join(lib, f))] }
  abort "#{dir}: lib/ に .rb が無い" if files.empty?
  license = %w[COPYING BSDL].map { |f| File.join(dir, f) }.select { File.exist?(_1) }.map { File.read(_1) }
  abort "#{dir}: COPYING / BSDL が無い" if license.empty?
  [name, { version:, url: "https://github.com/ruby/#{name}", license: license.join("\n"), files: }]
end

clones = ARGV.to_h do |src|
  readme = File.read(File.join(src, "README.md"))
  year = readme[/\A# TRICK (\d{4})/, 1] or abort "#{src}: README.md の先頭に「# TRICK 年」が無い"
  license = readme[/^This work is licensed under the MIT License\..*?(?=^\S|\z)/m] or abort "#{src}: README.md に MIT の表示が無い"
  commit = IO.popen(["git", "-C", src, "rev-parse", "HEAD"], &:read).strip
  abort "commit が取れない: #{src}" unless commit.match?(/\A\h{40}\z/)
  [year, { src:, commit:, license: license.gsub(/^ {4}/, "").strip }]
end

entries = ENTRIES.to_h do |id, (award, author, argv, period, extra)|
  year, dir = id.split("/")
  c = clones[year] or abort "#{id}: trick#{year} の clone が渡されていない"
  abort "#{id}: argv の先頭は entry.rb" unless argv.first == "entry.rb"
  abort "#{id}: 間引き #{period} はページの選択肢（index.html の #period）に無い" unless PERIODS.include?(period)
  files = (["entry.rb"] + extra).to_h { |f| [f, File.read(File.join(c[:src], dir, f))] }
  uses = (GEMS[id] || []).each { |g| gems[g] or abort "#{id}: --gem で #{g} が渡されていない" }
  uses.each { |g| files.merge!(gems[g][:files]) }
  env = uses.empty? ? [] : ["RUBYLIB=lib"]
  [id, { year:, dir:, url: "https://github.com/tric/trick#{year}/tree/#{c[:commit]}/#{dir}", award:, author:, argv: argv.drop(1), period:, files:, env:, gems: uses }]
end
years = clones.to_h { |y, c| [y, { commit: c[:commit], license: c[:license] }] }
gem_info = gems.transform_values { |g| g.except(:files) }
puts JSON.pretty_generate(script: "entry.rb", years:, gems: gem_info, entries:)
