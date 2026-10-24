# StringIO keeps its state out of the ivars a program sees: instance_variables is [] (CRuby's is C), and a
# singleton method's own @buf / @pos are its own (httpclient's test stubs io.gets with `@buf ||= [...]`)
require "stringio"
s = StringIO.new("ab\ncd\n")
p s.instance_variables, s.gets, s.pos
def s.gets(*) = (@buf ||= ["x\n", "y\n"]).shift
def s.pos = (@pos ||= 41) + 1
p s.gets, s.gets, s.pos, s.read, s.instance_variables
