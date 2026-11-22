# "may cause serious problems" from undef_method / alias_method carries the caller's file:line (CRuby)
$VERBOSE = true
def Warning.warn(m, **) = puts(m.sub(/\A.*\//, ""))
class KzS1; undef_method :object_id; end
class KzS2; def __send__ = 1; end
class KzS3; define_method(:__id__) {}; end
class KzS4; alias_method :object_id, :to_s; end
o = Object.new; def o.object_id = 1
class KzS5; attr_reader :object_id; end
undef :zz_nope rescue p $!.class
