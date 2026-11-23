# Addrinfo: 配列の形の AF_UNIX・unix の socktype の Symbol・ip の NUL・family_addrinfo のファミリー（test_addrinfo、11/23）
require "socket"
a = Addrinfo.new(["AF_UNIX", "/testdir/sock"])
p Socket.unpack_sockaddr_un(a), a.unix_path, a.socktype, a.protocol, a.afamily == Socket::AF_UNIX
p Addrinfo.unix("/x", :DGRAM).socktype == Socket::SOCK_DGRAM, Addrinfo.unix("/x").socktype == Socket::SOCK_STREAM
p((Addrinfo.ip("127.0.0.1\0x") rescue $!))
p((Addrinfo.tcp("0.0.0.0", 4649).family_addrinfo("::1", 80) rescue $!.class))
p Addrinfo.tcp("0.0.0.0", 4649).family_addrinfo("127.0.0.1", 80).inspect
p Addrinfo.unix("/testdir/sock").family_addrinfo("/testdir/sock2").unix_path
