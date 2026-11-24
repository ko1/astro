# Psych::Emitter は文字列（値・anchor・tag・tag の組）を UTF-8 にして渡す（rb_str_export_to_enc）・alias の名前は英数字と _ - だけ（それ以外は RuntimeError「alias value ...」）（test_psych の test_encoding、11/24）
require "psych"
require "stringio"
def emit
  io = StringIO.new
  e = Psych::Emitter.new(io)
  e.start_stream Psych::Parser::UTF8
  yield e
  e.end_stream
  io.string
end
puts emit { |e| e.start_document([], [], true); e.start_mapping("foo".encode("Shift_JIS"), "バー".encode("UTF-16LE"), false, Psych::Nodes::Sequence::ANY); e.end_mapping; e.end_document(false) }
puts emit { |e| e.start_document([1, 1], [["!".encode("EUC-JP"), "鍵".encode("EUC-JP")]], true); e.scalar("foo", nil, nil, true, false, Psych::Nodes::Scalar::ANY); e.end_document(false) }
p Psych.load(Psych.dump("壁に耳あり".encode("EUC-JP")))
r = begin
  emit { |e| e.start_document([], [], true); e.alias("ドラえもん".encode("EUC-JP")) }
rescue RuntimeError => x
  x.message
end
p r
p emit { |e| e.start_document([], [], true); e.start_sequence("a_1-b", nil, true, 1); e.scalar("x", nil, nil, true, false, 1); e.alias("a_1-b"); e.end_sequence; e.end_document(true) }
