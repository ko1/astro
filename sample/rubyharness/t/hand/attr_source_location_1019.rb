class A
  attr_reader :r
  attr_writer :w
  attr_accessor :x, :y
  attr :z
  private attr_reader :pr
end
%i[r w= x x= y y= z pr].each { |m| p [m, A.instance_method(m).source_location&.then { |f, l| [File.basename(f), l] }] }
A.send(:attr_reader, :dyn)
p A.instance_method(:dyn).source_location&.then { |f, l| [File.basename(f), l] }
A.class_eval { attr_accessor :ce }
p A.instance_method(:ce).source_location&.then { |f, l| [File.basename(f), l] }
p String.instance_method(:size).source_location
B = Struct.new(:m); p B.instance_method(:m).source_location
class A; def r; end; end
p A.instance_method(:r).source_location[1]
