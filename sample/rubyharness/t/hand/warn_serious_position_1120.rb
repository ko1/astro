# "may cause serious problems" warnings: the `undef` keyword form carries file:line (the method-call forms do not yet: todo.md).
$stderr = $stdout
class W1; undef __send__; end
class W4; undef initialize; end
class W9
  undef __id__
end
