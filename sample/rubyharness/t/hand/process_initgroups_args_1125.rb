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
