# --disable-gems: RbConfig / CROSS_COMPILING / MonitorMixin は require するまで無い（CRuby）
require "rbconfig"
src = <<~'R'
  p [defined?(RbConfig), defined?(CROSS_COMPILING), defined?(MonitorMixin), defined?(Monitor)]
  p require("rbconfig")
  p [defined?(RbConfig), defined?(CROSS_COMPILING), RbConfig::CONFIG["ruby_version"].class]
  p require("rbconfig")
  p require("monitor.so"), defined?(MonitorMixin)
  p require("monitor"), defined?(MonitorMixin), require("monitor"), require("monitor.rb")
  p $LOADED_FEATURES.grep(/rbconfig/).size
R
IO.popen([RbConfig.ruby, "--disable-gems", "-e", src], err: File::NULL) { |io| print io.read }
p $?.success?
