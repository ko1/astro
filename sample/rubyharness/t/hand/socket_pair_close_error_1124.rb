# Socket.pair / UNIXSocket.pair のブロック形は、片方の #close の StandardError を無視してもう片方も閉じる（rsock_close_pair。11/24）
require "socket"
[-> (&b) { Socket.pair(:UNIX, :STREAM, &b) }, -> (&b) { UNIXSocket.pair(&b) }].each do |mk|
  socks = nil
  r = mk.call { |a, b| socks = [a, b]; def b.close = raise(IOError, "close failed"); :result }
  p r, socks[0].closed?, $!
  IO.instance_method(:close).bind_call(socks[1])
end
