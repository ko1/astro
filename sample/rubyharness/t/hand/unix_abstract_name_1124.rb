# Linux の抽象名の UNIX ソケット: path / addr / local_address が先頭の NUL を含む名前全体（strnlen で空になっていた）・Socket.sockaddr_un("") は sa_family だけの 2 バイトで bind すると autobind（"\0" + 16 進 5 桁）・unix_server_socket は抽象名を File.lstat / unlink しない（test_unix、11/24）
require "socket"
s = UNIXServer.new("\0korbtest#{$$}")
p s.path == "\0korbtest#{$$}", s.addr[1] == "\0korbtest#{$$}", s.local_address.unix_path == "\0korbtest#{$$}"
c = UNIXSocket.new("\0korbtest#{$$}")
a = s.accept
p c.remote_address.unix_path == "\0korbtest#{$$}", c.path, a.path == "\0korbtest#{$$}"
[a, c, s].each(&:close)
x = Socket.new(:UNIX, :STREAM); x.bind(Socket.sockaddr_un("")); p x.local_address.unix_path.match?(/\A\0[0-9a-f]{5}\z/); x.close
p Socket.sockaddr_un("").bytesize, Socket.unpack_sockaddr_un(Socket.sockaddr_un("")), Socket.sockaddr_un("\0ab").bytesize
Socket.unix_server_socket("\0ksv#{$$}") { |s| p s.local_address.unix_path == "\0ksv#{$$}" }
