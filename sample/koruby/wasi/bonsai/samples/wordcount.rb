# 単語を数える: 文字列を作って、分けて、Hash で数えて、並べる
WORDS = %w[ast node tree root leaf branch eval dispatch ruby koruby astro bonsai]

srand(3)
text = Array.new(20000) { WORDS[(rand * rand * WORDS.size).to_i] }.join(" ")

counts = Hash.new(0)
text.split(" ").each { |w| counts[w] += 1 }

lengths = Hash.new(0)
counts.each { |w, n| lengths[w.size] += n }

counts.sort_by { |w, n| [-n, w] }.first(6).each do |w, n|
  puts "#{w.ljust(9)} #{"*" * (n / 200)} #{n}"
end
p lengths.sort.to_h
