# a link to a Regexp from among its own ivars is a bad link (CRuby builds it after them); Regexp round trips keep identity
# and encodings; getaddrinfo's ResolutionError names the host it was given
begin; p Marshal.load("\x04\bI/\x05\x00\x06:\x06E{\x06@\x05T"); rescue => e; p e; end
a = [/a/u, /b/n, /c/, /あ/]
x = Marshal.load(Marshal.dump([a, a[0], {k: a[1]}]))
p x, x[0][0].equal?(x[1]), x[0].map { _1.source.encoding }
require "socket"
[["127.0.0.1", "nosuchservice_x"], [nil, "nosuchservice_y"]].each do |h, s|
  begin; Addrinfo.getaddrinfo(h, s); rescue => e; p [e.class, e.message]; end
end
