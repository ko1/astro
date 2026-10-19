# a bad / ASCII-incompatible encoding in the magic comment is an ArgumentError (prism's PM_ERROR_LEVEL_ARGUMENT)
require "tmpdir"
Dir.mktmpdir do |d|
  { "u16" => "UTF-16", "u16le" => "UTF-16LE", "no" => "nosuch", "ok" => "EUC-JP" }.each do |k, enc|
    f = File.join(d, "#{k}.rb")
    File.write(f, "# -*- coding: #{enc} -*-\n:ok\n")
    r = begin; load(f); :loaded; rescue Exception => e; [e.class, e.message.lines.first.sub(d, "D").chomp]; end
    p [k, r]
  end
end
p((eval("# -*- coding: nosuch -*-\n1") rescue [$!.class, $!.message.lines.first.chomp]))
p(begin; eval("1 +"); rescue SyntaxError => e; [e.class, e.message.end_with?("\n")]; end)
# detailed_message keeps what follows the first newline as it is
["a\n", "a\nb\n", "a\n\n", "\n", "a\nb\n\n", "", "x\ny"].each { |m| e = (raise m rescue $!); p [m, e.detailed_message, e.detailed_message(highlight: true), e.full_message(highlight: false).sub(/\A.*?:\d+:/, "")] }
