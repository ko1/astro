# Pathname#sub { } のブロックの中の $~ が MatchData（CRuby の path_sub は C なので String#sub の $~ は呼び出し元のもの）・呼んだ後の $~ も（`__caller_backref()` の印、test_pathname の test_sub_matchdata、11/24）
require "pathname"
p Pathname("abc.gif").sub(/\..*/) { $~ }, $~
$~ = nil
p Pathname("abc.gif").sub(/\..*/) { $~[0].upcase }, $~&.[](0)
p Pathname("abc.gif").sub(/c/, "C"), $~
def m = (r = Pathname("x.y").sub(/y/) { $~.pre_match }; [r, $~])
p m, $~
p Pathname("a/b").sub("a", "z"), Pathname("abc").sub(/(b)/, '<\1>')
