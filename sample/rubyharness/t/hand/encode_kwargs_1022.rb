# String#encode's options are keywords: a braced Hash in the argument list is an encoding argument (CRuby).

def t; p yield; rescue => e; puts "#{e.class}: #{e.message}"; end
t { "x".encode("UTF-8", {invalid: :replace}) }
t { "x".encode("UTF-8", "UTF-8", {invalid: :replace}) }
t { "a\xffb".encode("UTF-16LE", invalid: :replace).encode("UTF-8") }
t { "a\xffb".encode("UTF-16LE", "UTF-8", invalid: :replace, replace: "?").encode("UTF-8") }
o = {invalid: :replace, replace: "*"}
t { "a\xffb".encode("UTF-16LE", **o).encode("UTF-8") }
t { "<a&'>".encode("UTF-8", xml: :attr) }
t { "x\xff".encode(invalid: :replace) }
t { "x\xff".dup.encode!("UTF-16LE", invalid: :replace).encode("UTF-8") }
t { "é".encode("US-ASCII", undef: :replace) }
t { "é".encode("US-ASCII", fallback: {"é" => "e"}) }
