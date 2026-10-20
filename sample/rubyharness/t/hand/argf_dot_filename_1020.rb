# $FILENAME is ARGF.filename (the first file before any read, "-" for stdin); `$. = n` sets the global ARGF's
# count, a dup'd ARGF leaves $. at its file's own line and its #lineno= does not touch $.
require "tmpdir"
Dir.mktmpdir do |d|
  File.write("#{d}/g1", "a\nb\n"); File.write("#{d}/g2", "c\nd\n")
  code = <<~'RUBY'
    p defined?($FILENAME), File.basename($FILENAME)
    ARGF.gets; p $.; $. = 10; ARGF.gets; p $., ARGF.lineno
    x = ($. = 7.5); p x, $., (($. = "a") rescue $!.class)
    b = ARGF.dup; p b.gets, $.; b.lineno = 99; p $., b.lineno
  RUBY
  puts IO.popen([RbConfig.ruby, "--disable=gems", "-e", code, "#{d}/g1", "#{d}/g2"], &:read)
  puts IO.popen([RbConfig.ruby, "--disable=gems", "-e", "p $FILENAME"], in: File::NULL, &:read)
end
