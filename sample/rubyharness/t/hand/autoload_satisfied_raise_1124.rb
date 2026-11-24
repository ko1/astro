# autoload の登録があっても、本物の定数が入れば autoload? は nil（ファイルを直接 require して定義の後で raise した場合も、定数を直接代入した場合も）。読み込み中は他のスレッドにはまだ path（11/24）
module AlSpec1124; end
path = File.expand_path("al_fixture/def_then_raise_1124.rb", __dir__)
AlSpec1124.autoload :Defined, path
p AlSpec1124.autoload?(:Defined) == path
p((require path rescue [$!.class, $!.message]))
p AlSpec1124.autoload?(:Defined), AlSpec1124::Defined.name
Object.autoload :AlBar1124, "/nonexistent/al_bar"
p Object.autoload?(:AlBar1124)
AlBar1124 = 1
p Object.autoload?(:AlBar1124), AlBar1124
