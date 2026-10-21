# $_ is per method frame like $~ (CRuby svar); a block reads its home's, the main top level included.
def m
  $_ = "in m"
  $_
end
$_ = "main"
p m, $_
def n = [1].each { $_ = "blk" }
n; p $_
require "stringio"
def r(io) = io.gets
r(StringIO.new("line\n")); p $_
io = StringIO.new("x\ny\n"); io.gets; p $_
p(proc { $_ = "pr" }.call, $_)

$_ = "top"
require "json"
p $_
def m2(io) = (io.gets; yield; $_)
p m2(StringIO.new("a\n")) { p [:blk, $_] }, $_
def m3 = [1, 2].map { $_ = "b#{_1}" }.then { $_ }
p m3, $_
t = Thread.new { $_ = "th"; $_ }
p t.value, $_
def m4(io) = io.each_line.map { $_ }
p m4(StringIO.new("q\nr\n")), $_
def m5(io) = (io.readline; $_)
p m5(StringIO.new("z\n")), $_
pr = proc { $_ }
def m6(pr) = ($_ = "m6"; pr.call)
p m6(pr)

def m(s) = (s =~ /a/; yield)
"zz" =~ /z/
m("a") { p $~[0] }
pr = proc { $~[0] }
def m6(pr) = ("q" =~ /q/; pr.call)
p m6(pr)
def outer
  "o" =~ /o/
  m("a") { p $~[0] }
  m6(proc { $~[0] }).then { p _1 }
end
outer
