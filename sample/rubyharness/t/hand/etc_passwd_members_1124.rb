# Etc::Passwd は Linux の CRuby と同じ 7 メンバ（BSD の :class メンバが #class を隠していた）・passwd / group の入れ子の繰り返しは RuntimeError「parallel passwd iteration」（test_etc の test_passwd、11/24）
require "etc"
Etc.passwd { begin; Etc.passwd { }; rescue => e; p e.class, e.message; end; break }
Etc.group { begin; Etc.group { }; rescue => e; p e.class, e.message; end; break }
p Etc::Passwd.members, Etc::Group.members
s = Etc.getpwuid; p s.class, s.to_a.map(&:class)
n = 0; Etc.passwd { |x| n += 1; raise unless x.is_a?(Etc::Passwd) && x.uid.is_a?(Integer) }; p n > 0
p Etc.passwd.class
