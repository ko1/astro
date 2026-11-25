# 組み込みの演算子の undef / undef_method / remove_method は、警告を出す Ruby コードがその演算子を使っても
# 表を変える前に Redefining 'X#op' の警告を出す（Integer#== ほか）。表に無かった NilClass / TrueClass / FalseClass の == も（test_optimization、11/25）
require "rbconfig"
def run(code)
  out = IO.popen([RbConfig.ruby, "--disable=gems", "-e", "Warning[:performance] = true\n" + code, err: [:child, :out]], &:read)
  out.lines.reject { |l| l.start_with?("[aro_gc") }.map { |l| l.sub(/\A-e:(\d+):.*?warning: /, 'L\1 ').chomp }.join(" | ")
end
{ "Integer" => %w[== + < <=> ===], "NilClass" => %w[== &], "TrueClass" => %w[== |], "FalseClass" => %w[== ===], "Array" => %w[[] []= size <<], "Hash" => %w[[] empty?], "String" => %w[== + =~], "Symbol" => %w[== <=>] }.each do |k, ms|
  ms.each do |m|
    puts "#{k}##{m} undef:        " + run("class #{k}\n undef #{m}\nend")
    puts "#{k}##{m} undef_method: " + run("class #{k}\n undef_method(:'#{m}')\nend")
    puts "#{k}##{m} def:          " + run("class #{k}\n def #{m}(*); end\nend") unless k == "Array" && m == "[]"
    puts "#{k}##{m} remove:       " + run("class #{k}\n remove_method(:'#{m}') rescue nil\nend")
  end
end
