# TRICK 2025（https://github.com/tric/trick2025 、MIT）の作品を、ページが読む 1 つの JSON にまとめる。
# 作品は entry.rb という名前のファイルとして、引数つきで走らせる（__FILE__ を読む・load する作品があるため）。
# usage: ruby trick2025.rb <tric/trick2025 の clone> > data/trick2025.txt
require "json"

src = ARGV[0] or abort "usage: ruby trick2025.rb <tric/trick2025 の clone> > data/trick2025.txt"

# id => [ディレクトリ, 賞, 作者, 引数, 間引き, entry.rb のほかに置くファイル]
ENTRIES = {
  "01" => ["01-omoikane",     '1st "Most revolutionary"',               "Don Yang",          %w[entry.rb],  50,   []],
  "05" => ["05-tompng",       '5th "Most maintainable"',                "Tomoya Ishida",     [],            100,  []],
  "06" => ["06-mame",         'flagitious award "Best bonus"',          "Yusuke Endoh",      %w[trick.txt], 5,    %w[trick.txt]],
  "07" => ["07-ko1",          'shinh award "Most it-tensive"',          "Koichi Sasada",     [],            5,    []],
  "08" => ["08-beta_chelsea", 'yhara award "Most natural"',             "beta_chelsea",      [],            1000, []],
  "11" => ["11-shinh",        'matz award "Best fadeaway"',             "Shinichiro Hamaji", %w[entry.rb],  5,    []],
  "13" => ["13-yoshi-taka",   'leonid award "Most harmful"',            "yoshi-taka",        [],            5,    []],
}

readme = File.read(File.join(src, "README.md"))
license = readme[/^This work is licensed under the MIT License\..*/m] or abort "README.md に MIT の表示が無い"
commit = IO.popen(["git", "-C", src, "rev-parse", "HEAD"], &:read).strip
abort "commit が取れない: #{src}" unless commit.match?(/\A\h{40}\z/)

entries = ENTRIES.to_h do |id, (dir, award, author, argv, period, extra)|
  files = (["entry.rb"] + extra).to_h { |f| [f, File.read(File.join(src, dir, f))] }
  [id, { dir:, award:, author:, argv:, period:, files: }]
end
puts JSON.pretty_generate(source: "https://github.com/tric/trick2025", commit:, license: license.gsub(/^ {4}/, "").strip, script: "entry.rb", entries:)
