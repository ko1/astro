def run(input, *args) = IO.popen([RbConfig.ruby, *args, err: [:child, :out]], "r+") { |io| io.write input; io.close_write; io.read }
puts run("axb\nq\n", "-n", "-e", 'sub(/x/, "z"); p $~; p $_')
puts run("axb\n", "-p", "-e", 'gsub(/x/) { $&.upcase }')
puts run("a\nb\n", "-n", "-e", 'p __LINE__; raise "e" if $_ == "b\n"').lines.first(2)
puts run("axb\n", "-n", "-e", "BEGIN {\n  $c = 0\n}\n$c += 1; p [__LINE__, $c]")
puts run("axb\n", "-ne", 'p [respond_to?(:sub!, true), respond_to?(:chomp, true)]; $_ = 5; p((sub(/x/,"") rescue $!)); $_ = "q\n"; p chomp, chop, $_')
puts run("abc\n", "-lne", 'p $_; p chop')
puts run("k v\n", "-ane", 'p $F; p __LINE__')
