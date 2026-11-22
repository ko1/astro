# a 1-argument #respond_to? asked by a C method: "respond_to? is defined here" is a plain warning (shown without Warning[:deprecated], CRuby)
$VERBOSE = true
def Warning.warn(m, **) = puts(m.sub(/\A.*\//, ""))
class KzR; def respond_to?(m) = super; def to_ary = [1]; def to_int = 3; end
o = KzR.new
[].concat(o) rescue nil
Array(o)
Integer(o) rescue nil
