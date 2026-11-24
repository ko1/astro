# Psych::Emitter の引数の型（psych_emitter.c の Check_Type / StringValue / NUM2INT: version の数・tag の組・style）（test_emitter の *_arg_error、test_document、11/24）
require "psych"
require "stringio"
e = Psych::Emitter.new(StringIO.new)
e.start_stream Psych::Nodes::Stream::UTF8
[[nil, [], false], [[nil, nil], [], false], [[], "foo", false], [[], ["foo"], false], [[], [nil, nil], false],
 [[1, 1], [[nil, "tag:TALOS"]], 0], [[], [["a"]], false]].each do |args|
  r = begin; e.start_document(*args); :ok; rescue => x; x.class; end
  p r
end
e.start_document [], [], false
[[:foo, nil, nil, false, true, 1], ["foo", Object.new, nil, false, true, 1], ["foo", nil, Object.new, false, true, 1],
 ["foo", nil, nil, false, true, :foo], [nil, nil, nil, false, true, 1]].each do |args|
  r = begin; e.scalar(*args); :ok; rescue => x; x.class; end
  p r
end
[[nil, Object.new, true, 1], [nil, nil, true, :foo]].each do |args|
  r = begin; e.start_sequence(*args); :ok; rescue => x; x.class; end
  p r
  r = begin; e.start_mapping(*args); :ok; rescue => x; x.class; end
  p r
end
puts Psych.dump({"a" => [1, "b"], "c" => nil})
doc = Psych::Nodes::Document.new([1, 1], [["!", "tag:example.com,2002:"]])
doc.children << Psych::Nodes::Scalar.new("x")
st = Psych::Nodes::Stream.new
st.children << doc
puts st.to_yaml
