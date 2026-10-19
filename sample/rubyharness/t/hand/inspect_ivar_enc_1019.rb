# Kernel#inspect transcodes an ivar name in another encoding into the UTF-8 result
class InspectA
  def initialize
    @い = 42
  end
end
x = InspectA.new
x.instance_variable_set("@う".encode(Encoding::EUC_JP), 6)
s = x.inspect
p s.encoding, s.valid_encoding?, s.sub(/0x\h+/, "X")
