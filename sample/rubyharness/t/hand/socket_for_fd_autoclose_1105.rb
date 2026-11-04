# A Socket made by for_fd with autoclose = false leaves the descriptor open when it is collected (2026-11-05): BasicSocket
# used to override IO#autoclose= without telling the finalizer, so a GC closed the fd the original socket still owned;
# and BasicSocket#autoclose= / #autoclose? on a closed socket raise IOError as IO's do.
require "socket"
s1 = Socket.new(:INET, :DGRAM)
def wrap(fd) = (s = Socket.for_fd(fd); s.autoclose = false; [s.autoclose?, s.fileno == fd])
p wrap(s1.fileno)
3.times { GC.start }
p((s1.close; :closed_ok))
srv = TCPServer.new("127.0.0.1", 0)
def wrap2(fd) = (s = TCPServer.for_fd(fd); s.autoclose = false; s.class)
p wrap2(srv.fileno)
3.times { GC.start }
p srv.local_address.ip_address, (srv.close; :srv_ok)
s3 = Socket.new(:INET, :DGRAM); s3.close
a = begin; s3.autoclose = false; rescue IOError => e; e.class; end
b = begin; s3.autoclose?; rescue IOError => e; e.class; end
p a, b
