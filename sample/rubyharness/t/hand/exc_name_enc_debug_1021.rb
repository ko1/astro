# An exception class named in EUC-JP: its default message keeps that encoding, so the $DEBUG report
# ("Exception '…' at … - …") can join the name and the message.
require "stringio"
exc = Module.new {break class_eval("class C\u{30a8 30e9 30fc} < RuntimeError; self; end".encode(Encoding::EUC_JP))}
p exc.new.message.encoding
begin; raise exc; rescue exc => x; p x.message.encoding, x.message.valid_encoding?; end
old = $stderr; $stderr = StringIO.new
$DEBUG = true
begin
  begin; raise exc; ensure; $DEBUG = false; end
rescue exc
  r = :rescued
end
err = $stderr.string; $stderr = old
p r, err.include?(exc.to_s.encode("UTF-8")) || err.b.include?(exc.to_s.b)
