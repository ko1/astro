# Process.initgroups の引数の検査（StringValueCStr / OBJ2GID）と EPERM の文言（test_process の残り、11/25）
def t; r = yield; p r; rescue Exception => e; p [e.class, e.message]; end
t { Process.initgroups(1, 2) }
t { Process.initgroups("root", 0) }
t { Process.initgroups("nonexistent_user_zz", 0) }
t { Process.initgroups(:root, 0) }
t { Process.initgroups("root", "x") }
t { Process.initgroups("root", nil) }
t { Process.initgroups("root") }
t { Process.initgroups("root", 0, 1) }
t { Process.initgroups("a\0b", 0) }
t { Process.initgroups(Object.new, 0) }
t { o = Object.new; def o.to_str = "root"; Process.initgroups(o, 0) }
t { Process.initgroups("root", 2**70) }
t { Process.initgroups("root", 1.5) }
t { o = Object.new; def o.to_int = 0; Process.initgroups("root", o) }
t { Process.initgroups("root", true) }
t { Process.initgroups(nil, 0) }
t { Process.initgroups("root", "nonexistent_group_zz") }
t { Process.initgroups("root", -1) }
VALS = [2**32-1, 2**32, 2**32+1, -2**31, -2**31-1, -1, 2**62-1, 2**62, -2**62, -2**62-1, 2**63-1, 2**63, 2**64-1, 2**64, -2**63, -2**63-1, -2**63-2, -2**64+1, -2**64, -2**64-1]
VALS.each do |v|
  begin; Process.initgroups("nobody", v); puts "#{v}: ok"; rescue Exception => e; puts "#{v}: #{e.class} #{e.message}"; end
end
