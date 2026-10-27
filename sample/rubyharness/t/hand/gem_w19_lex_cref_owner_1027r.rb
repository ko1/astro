# faraday-httpclient / faraday-net_http_persistent (2026-10-27, 8): a bare constant in a method resolves in the
# classes the method was written in even after WebMock swaps the namespace's constant for its subclass
class KzHC
  class AuthBase; end
  class WWWAuth
    def initialize; @b = BasicAuth.new; end
    def self.mk = BasicAuth
    def blk = [1].map { BasicAuth }.first
    def kw(x: BasicAuth) = x
  end
  class BasicAuth < AuthBase; end
end
KzOrig = KzHC
class KzWM < KzHC; end
Object.send(:remove_const, :KzHC)
Object.const_set(:KzHC, KzWM)
p (KzOrig::WWWAuth.new.instance_variable_get(:@b).class rescue $!.class)
p [(KzOrig::WWWAuth.mk rescue $!.class), (KzOrig::WWWAuth.new.blk rescue $!.class), (KzOrig::WWWAuth.new.kw rescue $!.class)]

module KzNet; class HTTP; end; end
class KzNet::HTTP::Persistent
  DEFAULT_POOL_SIZE = 256
  def initialize(pool_size: DEFAULT_POOL_SIZE) = (@p = pool_size)
  def m = DEFAULT_POOL_SIZE
  def p_ = @p
end
KzOrigHTTP = KzNet::HTTP
class KzWMHTTP < KzNet::HTTP; end
KzNet.send(:remove_const, :HTTP)
KzNet.const_set(:HTTP, KzWMHTTP)
p [(KzOrigHTTP::Persistent.new.p_ rescue $!.class), (KzOrigHTTP::Persistent.new.m rescue $!.class)]

# define_method / alias from elsewhere: the lexical scope is still where the code was written
module KzA; X = :a; def self.blk = proc { X }; end
module KzB; X = :b; end
KzB.define_singleton_method(:x, &KzA.blk)
p KzB.x
class KzP; Y = :p; def y = Y; end
class KzQ < KzP; Y = :q; alias y2 y; end
p [KzQ.new.y, KzQ.new.y2]
class KzOut; Z = :out; class KzIn; def z = Z; end; end
class KzOut2; Z = :out2; end
KzOut2.const_set(:KzIn, KzOut::KzIn)
p KzOut2::KzIn.new.z
