# koruby が core のクラスに直に持つ C のメソッド（Array#group_by ほか）の backtrace の段の名前は、CRuby の持ち主（Enumerable#group_by）
# （CRuby は Array#each を経るので段が 1 つ多いが、段の並びは合わせない。名前だけを見る）
def labels = caller_locations(0).map(&:label).reject { _1.end_with?("#each") || _1.start_with?("Kernel#") || _1 == "labels" }
p [1].group_by { labels }.keys.first
p [1].partition { p labels; true }.size
[1].each_slice(1) { p labels }
p({ a: 1 }.min_by { |k, v| p labels; v })
p((1..2).group_by { labels }.keys.first)
begin; 3.clamp(5, 1); rescue => e; p e.backtrace_locations.first.label; end
