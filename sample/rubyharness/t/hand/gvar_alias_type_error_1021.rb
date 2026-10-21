# A typed global assigned through an alias (or $>) names the variable as written in its TypeError.
alias $分列 $;
begin; $分列 = 1; rescue TypeError => e; p e.message; end
alias $区切 $/
begin; $区切 = 1; rescue TypeError => e; p e.message; end
alias $標準出力 $stdout
begin; $標準出力 = Object.new; rescue TypeError => e; p e.message; end
begin; $> = 1; rescue TypeError => e; p e.message; end
alias $一致 $~
begin; $一致 = 1; rescue TypeError => e; p e.message; end
x = eval("class Xほげ; self; end".encode("euc-jp"))
begin; $標準出力 = x.new; rescue TypeError => e; p e.message, e.message.encoding; end
