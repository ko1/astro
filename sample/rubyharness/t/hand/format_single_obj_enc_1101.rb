# "fmt" % obj with one non-Array object: the result keeps the format's encoding (2026-11-01:
# the format's slot was overwritten by the argument, so its encoding came from the object). vs ruby.
o = Object.new
def o.to_s = "x"
p(("%s".encode("EUC-JP") % o).encoding)
p(("%s".b % o).encoding)
p(("é%s" % o).encoding, "é%s" % o)
p("%s".encode("UTF-16LE") % o) rescue p $!
class TA; def to_ary = [1, 2]; end
p("%d-%d" % TA.new)
class TI; def to_int = 42; end
p("%d" % TI.new, ("%x".encode("EUC-JP") % TI.new).encoding)
