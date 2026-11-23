# メソッドの中で引数の正規表現に === / case-when すると、その $~ が呼び出し元のフレームに漏れていた（test_parse の test_global_variable）
def aw(pat)
  r = yield
  pat === "warning: not initialized"
  r
end
def t1
  aw(/not initialized/) { 1 }
  p $&
end
t1
def t2
  aw(/not initialized/) { eval("1") }
  p $&
end
t2
def t3
  x = aw(/not initialized/) { eval('$-x') }
  p $&
end
t3
def a1(pat) = (pat === "xx not initialized"; 1)
def t1; a1(/not init/); p $&; end; t1
def a2(pat); pat === "xx not initialized"; 1; end
def t2; a2(/not init/); p $&; end; t2
def a3(pat); pat =~ "xx not initialized"; 1; end
def t3; a3(/not init/); p $&; end; t3
def a4(pat); pat.match?("xx"); /not/ === "xx not initialized"; 1; end
def t4; a4(/not init/); p $&; end; t4
def a5(pat) = (yield; pat =~ "xx not initialized"; 1)
def t5; a5(/not init/) { }; p $&; end; t5
def a6(pat); case "xx not initialized" when pat then 1 end; end
def t6; a6(/not init/); p $&; end; t6
def a7; case "xx not initialized" when /not i/ then 1 end; end
def t7; a7; p $&; end; t7
def t8; /no/ === "xx not"; p $&; end; t8
def t9(pat); pat === "xx not"; p $&; end; t9(/x no/)
def t10; a1(/not init/); [1].each { p $& }; end; t10
