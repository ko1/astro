# Regexp.new's timeout: keyword with a Regexp source (no "flags ignored": css_parser's Regexp.new(/.../x, timeout: 5)),
# after a positional options argument, converted to a Float and checked.
def t(*a, **k) = (r = Regexp.new(*a, **k); [r.inspect, r.timeout]) rescue [$!.class, $!.message]
p t(/a/x, timeout: 1)
p t(/a/x, timeout: nil)
p t(/a/, "i", timeout: 2)
p t("a", "i", timeout: 2)
p t("a", timeout: 2)
p t("a", timeout: 1r/2)
p t("a", timeout: 0)
p t("a", timeout: -1)
p t("a", timeout: "1")
p t(/a/, foo: 1)
p t(/a/, nil)
p t(/a/, nil, timeout: 3)
