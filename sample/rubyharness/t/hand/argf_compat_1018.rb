# ARGF (on ARGF.class.new instances): dup keeps its own file list, a nil / #to_path name, eof? after #skip,
# read after the end is nil, encodings before the first file, files that cannot be opened (no fall back to stdin),
# -i: the backup suffix in the file's encoding, a rename that fails skips the file with a warning, output to $stdout,
# a NUL in the suffix.
require 'tmpdir'
def t(tag); r = yield; puts "#{tag}: #{r.inspect}"; rescue Exception => e; puts "#{tag}: #{e.class}: #{e.message.gsub(/\/\S*\/(argf-)/, '\1')}"; end
def Warning.warn(msg, **) = puts("warn: #{msg.sub(/\A.*?warning: /, '').gsub(/\/\S*\/(argf-)/, '\1')}")
Dir.mktmpdir do |d|
  f1, f2, f3 = %w[argf-1 argf-2 argf-3].map { |n| "#{d}/#{n}" }
  File.write(f1, "1\n2\n"); File.write(f2, "3\n4\n"); File.write(f3, "5\n6\n")
  t(:dup) { a = ARGF.class.new(f1, f2); a.gets; b = a.dup; [a.gets, b.gets, a.argv.equal?(b.argv)] }
  t(:nil_name) { ARGF.class.new(nil).gets }
  t(:to_path) { ARGF.class.new(Struct.new(:to_path).new(f1)).gets }
  t(:eof_skip) { a = ARGF.class.new(f1, f2); a.gets; a.skip; a.eof? }
  t(:read_end) { a = ARGF.class.new(f1); nil while a.gets; [a.read, a.read(0, +"")] }
  t(:enc_before) { a = ARGF.class.new(f1); [a.external_encoding, a.internal_encoding, (a.gets; a.internal_encoding)] }
  t(:unreadable) { a = ARGF.class.new("#{d}/argf-none1", "#{d}/argf-none2"); [(a.gets rescue $!.class), (a.gets rescue $!.class), a.gets] }
  t(:nul_suffix) { ARGF.class.new.inplace_mode = "a\0" }
  t(:inplace) do
    out = $stdout
    a = ARGF.class.new(f3)
    a.inplace_mode = "-bak".encode("UTF-16LE")
    begin
      a.each { |l| puts "+" + l }
    ensure
      $stdout.close unless $stdout.equal?(out)
      $stdout = out
    end
    [File.read(f3), File.read(f3 + "-bak")]
  end
  t(:rename_fail) do
    out = $stdout
    a = ARGF.class.new(f2, f1)
    a.inplace_mode = "/no/such/dir/x"
    begin
      r = []; while (l = a.gets); r << l; end
    ensure
      $stdout.close unless $stdout.equal?(out)
      $stdout = out
    end
    r
  end
end
