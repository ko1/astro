# `module A::B::C` checks each written step for a private constant (a lexical `module B::C` inside A stays legal)
module TM; class PC; end; private_constant :PC; module Open; end; end
p (eval("class TM::PC; end") rescue $!.class)
p (eval("module TM::PC::X; end") rescue [$!.class, $!.message])
p (eval("module ::TM::PC::X; end") rescue [$!.class, $!.message])
module TM; module PC::Y; end; class PC::Z; end; end
p TM.const_get(:PC)::Y, (eval("class TM::Open::W; end; TM::Open::W") rescue $!)
module Outer; module In; end; private_constant :In; module In::Q; end; class In::R; end; p In::Q; end
p (eval("module Outer::In::S; end") rescue [$!.class, $!.message])
