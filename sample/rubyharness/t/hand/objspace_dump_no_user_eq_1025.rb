# ObjectSpace.dump runs no user #== / <=> on the object it dumps (rackup --heap: WEBrick::HTTPVersion#<=>)
require 'objspace'
class V; include Comparable; def <=>(o) = (raise ArgumentError, "nope" unless o.is_a?(V); 0); def nil? = raise("nil? called"); end
$v = V.new
s = ObjectSpace.dump($v)
p s.include?('"type":"OBJECT"')
