# def (literal).m is a SyntaxError (also through RubyVM::AbstractSyntaxTree.parse, which koruby otherwise does not
# implement), and def (1).m on a variable is a TypeError at the def line.
[%q[def ((1;1)).foo; end], %q[def ((;1)).foo; end], %q[def ((1+1;1)).foo; end], %q[def ((%s();1)).foo; end], %q[def ((%w();1)).foo; end], %q[def ("#{42}").foo; end], %q[def (:"#{42}").foo; end]].each do |s|
  begin; eval(s); p [s, :ok]; rescue SyntaxError => e; p [s, e.message[/singleton method for literals/]]; end
end
x = 1
begin; def (x).foo; end; rescue TypeError => e; p e.message, e.backtrace_locations[0].lineno; end
p((begin; RubyVM::AbstractSyntaxTree.parse(%q[def ([1]).foo; end]); rescue SyntaxError => e; e.message[/singleton method for literals/]; end))
