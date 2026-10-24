# the line of a NoMethodError from an operator on a plain object (sent with the site's line, not 0), and of a
# NoMatchingPatternError from `case/in` without else (the `case` line) and `x => pat`
def bt
  yield
rescue Exception => e
  p [e.class, e.backtrace[0]]
end
o = Object.new
bt { o + 1 }
bt { o < 1 }
bt { o / 2 }
bt { o >= 1 }
bt { o * 3 }
x = 1
bt { x => String }
bt {
  case x
  in String then 1
  end
}
bt { {a: 1} => {b:} }
