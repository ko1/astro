# -E ext:int / -U set the standard streams' encodings (rb_stdio_set_default_encoding) and puts / write transcode;
# an uncaught exception's report goes through a reassigned $stderr (#write), in the message's encoding
def run1020(*opts, code)
  IO.popen([RbConfig.ruby, "--disable=gems", *opts, "-e", code, err: File::NULL], &:read).b
end
code = 'p [$stdout.external_encoding, $stdout.internal_encoding, $stdin.external_encoding, $stdin.internal_encoding, $stderr.external_encoding]'
["", "-Eutf-8", "-Eutf-8:cp932", "-U", "-E:euc-jp"].each { |o| puts "#{o}: #{run1020(*[o].reject(&:empty?), code)}" }
p run1020("-Eutf-8:cp932", '$stdout.write("\x82\xa0x\n".force_encoding("cp932")); puts "\x82\xa0".force_encoding("cp932")')
p run1020("-Eutf-8:cp932", '$stderr = $stdout; raise "\x82\xa0".force_encoding("cp932")')
p run1020('o = Object.new; def o.write(*a) = STDOUT.print("W:", *a); $stderr = o; raise "y"')
p run1020('$stderr = $stdout; raise "x"')
