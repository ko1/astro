# class_variable_* on a singleton class: its own table first, then the attached class (CRuby's cvar_front_klass).
class C; @@z = 3; end
sc = C.singleton_class
p sc.class_variable_get(:@@z), sc.class_variables, sc.class_variable_defined?(:@@z)
sc.class_variable_set(:@@z, 9)
p C.class_variable_get(:@@z), sc.class_variables(false)
sc.class_variable_set("@@x", 1)
p sc.class_variables, sc.class_variables(false), C.class_variables, sc.class_variable_get("@@x"), C.class_variable_defined?(:@@x)
o = Object.new
os = o.singleton_class
os.class_variable_set(:@@q, 1)
p os.class_variables, Object.class_variables.include?(:@@q)
