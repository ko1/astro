# UNIX ソケットのパス: 先頭 NUL は抽象名（長さどおり、名前ごとに別）・途中の NUL / 108 バイト超は ArgumentError・
# String でないものは TypeError・errno の文言は "connect(2) for <path>"（bind でも、CRuby の rsock_syserr_fail_path）（test_unix、11/23）
require "socket"
tag = "kz#{$$}"
["\0nonexist_#{tag}", "a\0b", "/tmp/x\0y", "a" * 300].each { |pth|
  begin; UNIXSocket.new(pth); rescue => e; p [pth.sub(tag, "T").size, e.class, e.message.sub(tag, "T").sub("a" * 300, "A")]; end }
[nil, 1].each { |x| begin; UNIXServer.new(x); rescue => e; p e; end }
begin; Socket.sockaddr_un("a" * 3000); rescue => e; p e; end
begin; UNIXSocket.new("/tmp/nonexist_sock_#{tag}"); rescue => e; p e.message.sub(tag, "T"); end
busy = "/tmp/busy_#{tag}"; File.write(busy, "")
begin; UNIXServer.new(busy); rescue => e; p e.message.sub(tag, "T"); end
File.unlink(busy)
a = UNIXServer.new("\0a_#{tag}")
begin; UNIXSocket.new("\0b_#{tag}"); rescue => e; p e.class; end
c = UNIXSocket.new("\0a_#{tag}"); p c.class; c.close; a.close
