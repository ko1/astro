# `return` in eval with TOPLEVEL_BINDING is a top-level return wherever the eval runs: the script ends here
def m
  eval("return 1", TOPLEVEL_BINDING)
  p :not_reached_in_m
  2
end
p :before
m
p :not_reached
