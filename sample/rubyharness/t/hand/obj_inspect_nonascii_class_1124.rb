# クラス名が非 ASCII（Inspectあ）のオブジェクトに非 UTF-8 の名前の ivar があると inspect が CompatibilityError だった（先頭を US-ASCII にしていた）、名前は結果の encoding に変換（test_object の test_inspect、11/24）
x = eval(<<-EOS)
  class Inspect\u{3042}
    new.inspect
  end
EOS
p x =~ /\bInspect\u{3042}:/ ? :ok : x
x = eval(<<-EOS)
  class Inspect\u{3042}
    def initialize
      @\u{3044} = 42
    end
    new
  end
EOS
s = x.inspect
p s.encoding, (s =~ /\bInspect\u{3042}:.* @\u{3044}=42\b/ ? :ok : s)
x.instance_variable_set("@\u{3046}".encode(Encoding::EUC_JP), 6)
s = begin; x.inspect; rescue => e; e; end
p s.is_a?(String) ? [s.encoding, s.sub(/0x\h+/, "X")] : s
p x.instance_variables.map(&:encoding)
y = Object.new
y.instance_variable_set("@\u{3046}".encode(Encoding::EUC_JP), 6)
p y.inspect.sub(/0x\h+/, "X"), y.inspect.encoding
z = Object.new
z.instance_variable_set(:@a, "あ")
p z.inspect.sub(/0x\h+/, "X"), z.inspect.encoding
