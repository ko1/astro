# __FILE__ of a file required by a non-ASCII Shift_JIS name keeps that encoding (test_require nonascii_path_shift_jis)
require "tmpdir"
Dir.mktmpdir do |tmp|
  path = File.join(tmp, "あ" * 3, "foo.rb").encode(Encoding::Shift_JIS)
  Dir.mkdir(File.dirname(path))
  File.open(path, "wb") { |f| f.puts '$kz_file = __FILE__' }
  p require(path), $kz_file.encoding, $kz_file.bytes == path.bytes, require(path)
  u = File.join(tmp, "plain.rb"); File.write(u, '$kz_file2 = __FILE__')
  require u
  p $kz_file2.encoding
end
