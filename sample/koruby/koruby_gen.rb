# koruby v2 — ASTroGen extension (slots ABI; docs/v2_design.md §7).
#
# The v2 @eval contract has TWO forms, selected by the declared type
# (v2_design §7.2):
#
#   korb_value x@eval      — no staging: the glue passes the child's result in a
#                        register.  Allowed ONLY for the LAST @eval operand
#                        (no later sibling evaluation can GC it away) and only
#                        when the body consumes it before its first GC point.
#   korb_ref x@eval  — the glue stores the result below the cursor
#                        (staging = rooting) and passes a korb_ref to the
#                        slot.  Survives sibling-eval GCs; fixup-safe reads
#                        via KORB_REF_GET.
#
# slot_count counts only korb_ref children + $tmp slots; register children
# occupy no slot.  Cursor identifier is `slots` (not the framework default
# `sp`) — set via the base `cursor_name` hook.

require 'astrogen'
ASTroGen.value_type = 'korb_value'

class KorubyNodeDef < ASTroGen::NodeDef
  # WALK_<name> visits the NODE operands (pre-order through korb_node_walk: TracePoint's dispatcher swap)
  register_gen_task :walk,
    func_typedef: "typedef bool (*node_walk_fn_t)(struct Node *n, void *a); typedef void (*node_walk_func_t)(struct Node *n, node_walk_fn_t fn, void *a);",
    func_prefix: "WALK_",
    kind_field: "node_walk_func_t walk_func"

  # EXPERIMENT KORB_BONSAI: LABEL_<name> prints the node's own readable operands (symbols, embedded values, strings)
  register_gen_task :label,
    func_typedef: "struct korb_vm; typedef void (*node_label_func_t)(FILE *fp, struct Node *n, const struct korb_vm *vm);",
    func_prefix: "LABEL_",
    kind_field: "node_label_func_t label_func"

  # PROF_<name>: the profile walk of one node (docs/profile_spec.md §7: the names for Hn, the shape, the children in order)
  register_gen_task :prof,
    func_typedef: "struct korb_prof_walk; typedef void (*node_prof_func_t)(struct Node *n, struct korb_prof_walk *w);",
    func_prefix: "PROF_",
    kind_field: "node_prof_func_t prof_func"

  def build_prof
    <<~C__
    // This file is auto-generated from #{@file}.
    // profile walk (docs/profile_spec.md)

    #{@nodes.map{|name, n| n.build_prof_func}.join("\n")}
    C__
  end

  def build_label
    <<~C__
    // This file is auto-generated from #{@file}.
    // node operand labels for the bonsai dump — EXPERIMENT KORB_BONSAI
    void korb_label_sym(FILE *fp, const struct korb_vm *vm, korb_id id);
    void korb_label_syms(FILE *fp, const struct korb_vm *vm, const uint32_t *ids, uint32_t cnt);
    void korb_label_value(FILE *fp, const struct korb_vm *vm, korb_value v);
    void korb_label_cstr(FILE *fp, const char *s);
    void korb_label_double(FILE *fp, double d);

    #{@nodes.map{|name, n| n.build_label_func}.join("\n")}
    C__
  end

  def build_walk
    <<~C__
    // This file is auto-generated from #{@file}.
    // NODE operand walkers (korb_node_walk)

    #{@nodes.map{|name, n| n.build_walk_func}.join("\n")}
    C__
  end

  # the header up to its last `)` (the base's greedy `(.+)\(` would split at a paren inside the operands)
  def parse_def_head(lines, option)
    head = lines.shift
    raise "illformed node header: #{head}" unless /^([^(]+)\((.+)\)$/ =~ head
    self.class::Node.new($1, $2, option)
  end

  # `NODE_DEF @pg_variant`: a second node <name>_pg with the same operands + `NODE *cond, NODE *body`.  Its text is the hit
  # (cond true: the method's body node; a body that does not cover the case answers KORB_UNDEF), then the base past its
  # staging (STAGED_<name>, build_dispatch): one out-of-line call, the send's text stays the base's alone.
  # The parser makes only the base; the bake turns one into its variant in place (korb_pg_make, build_alloc).
  def parse_def(lines, option)
    return super unless option.to_s.include?('@pg_variant')
    option = option.sub('@pg_variant', '').strip
    raise "illformed node header: #{lines[0]}" unless /^([^(]+)\((.+)\)$/ =~ lines[0].chomp
    name, fields = $1, $2
    out = super(lines, option)
    b = @nodes[name]
    raise "#{name}: @pg_variant needs an @eval_all operand" unless b.children_op
    b.pg_variant = "#{name}_pg"
    unused = b.operands.map { "(void)#{it.children? ? "#{it.name}_cnt" : it.name};" }.join(' ')
    v = super(["#{name}_pg(#{fields}, NODE *cond, NODE *body)\n", "{\n",
               "    #{unused}\n",
               "    { const RESULT pg_t_ = EVAL_ARG(c, cond); if (LIKELY(pg_t_.value == KORB_TRUE)) { const RESULT pg_r_ = EVAL_ARG(c, body); if (LIKELY(pg_r_.value != KORB_UNDEF)) return pg_r_; } }\n",
               "    return STAGED_#{name}(c, n, slots);\n", "}\n"], option)
    @nodes["#{name}_pg"].pg_base = name
    "#{out}\n#{v}"
  end

  # the base past its staging: what its dispatcher does once the children are in their slots (a variant is its base's prefix)
  def build_dispatch
    staged = @nodes.values.select(&:pg_variant).map do |b|
      <<~C
      __attribute__((noinline, no_stack_protector)) RESULT
      STAGED_#{b.name}(CTX *c, NODE *n, korb_value *slots)
      {
          const uint32_t _cnt = n->u.#{b.name}.#{b.children_op.name}_cnt;
          return EVAL_#{b.name}(c, n, slots, #{b.eval_all_dispatch_body_args.sub(/\A,\s*/, '')});
      }
      C
    end
    # the host's alone: a copy in an SD would hold one bindable call (korb_entry_call) for every site of that SD
    "#{super}\n#ifndef NODE_SKIP_COLD\n#{staged.join("\n")}#endif\n"
  end

  def build_head
    h = self.class::Node.pool_mode? ? super : "#{super}\n#undef ASTRO_NODEHEAD_POOL\n"   # without holes there is no _desc and no relocation to weave from
    "#{h}\n#{@nodes.values.select(&:pg_variant).map { "RESULT STAGED_#{it.name}(CTX *c, NODE *n, korb_value *slots);\n" }.join}"
  end

  def build_alloc
    pg = @nodes.values.select(&:pg_variant)
    arms = pg.map do |b|
      v = b.pg_variant
      <<~C
          if (n->head.kind == &kind_#{b.name} && n->head.flags.pg_room) {
              _Static_assert(offsetof(struct #{v}_struct, cond) == sizeof(struct #{b.name}_struct), "#{v} = #{b.name} + cond, body");
              n->u.#{v}.cond = cond; n->u.#{v}.body = body;
              n->head.kind = &kind_#{v}; n->head.dispatcher = DISPATCH_#{v}; n->head.dispatcher_name = "DISPATCH_#{v}";
          } else
      C
    end
    <<~C__
    #{super}
    // @pg_variant: a base node becomes its variant in place (a base is allocated at the variant's size)
    bool
    korb_pg_make(NODE *const n, NODE *const cond, NODE *const body)
    {
    #{arms.join}    return false;
    #ifdef ASTRO_NODEHEAD_PARENT
        cond->head.parent = n; body->head.parent = n;
    #endif
        n->head.flags.has_hash_value = false;
        return true;
    }
    // a base's cache and staged count (receiver included)
    struct korb_inlcache *
    korb_pg_site_ic(NODE *const n, uint32_t *const cnt)
    {
    #{pg.map { |b| ic = b.pg_cache_op or raise "#{b.name}: @pg_variant needs a cache"; "    if (n->head.kind == &kind_#{b.name}) { *cnt = n->u.#{b.name}.#{b.children_op.name}_cnt; return &n->u.#{b.name}.#{ic.name}; }\n" }.join}    return NULL;
    }
    // the base kind of a variant, or NULL
    const struct NodeKind *
    korb_pg_base(const struct NodeKind *const k)
    {
    #{pg.map { "    if (k == &kind_#{it.pg_variant}) return &kind_#{it.name};\n" }.join}    return NULL;
    }
    C__
  end


  class Node < ASTroGen::NodeDef::Node
    def result_type = "RESULT"
    attr_accessor :pg_variant, :pg_base   # @pg_variant: the base's variant name / the variant's base name
    attr_reader :operands
    def pg_cache_op = @operands.find { it.ref? && it.type.include?('korb_inlcache') }

    # `NODE_DEF @kind_profile(ty[, type])` (docs/profile_spec.md §3.2): the slot is a storageless operand added last
    # (korb_tyhint_t = operand kinds; korb_sitehint_t = a send site's cache category, PGSITE)
    def initialize(name, fields_str, option)
      kinds = option.to_s.scan(/@kind_profile\((\w+)(?:,\s*(\w+))?\)/)
      fields_str = [fields_str, *kinds.map { |nm, ty| "#{ty || 'korb_tyhint_t'} #{nm}" }].join(', ')
      super(name, fields_str, option&.gsub(/@kind_profile\([^)]*\)/, '')&.strip)
      # the type decides how an operand is treated; an old untyped spelling would silently become a structural constant
      @operands.each do |op|
        raise "#{name}.#{op.name}: #{op.type} — use korb_line / korb_flink (the type decides, not the name)" if %w[line flink].include?(op.name) && !op.typed
      end
    end

    # EXPERIMENT KORB_BONSAI: a trace build (KORB_BONSAI_TRACE=1, the wasm viewer) samples every Nth dispatch
    def dispatch_prologue = "#if KORB_BONSAI_TRACE\n    c->vm->bonsai_last = n;\n    if (UNLIKELY(--c->vm->bonsai_left == 0)) korb_bonsai_sample(c, n);\n#endif\n"

    def build_label_func
      lines = @operands.filter_map do |op|
        next if op.storageless? || op.ref? || op.node? || op.children?
        fld = "n->u.#{@name}.#{op.name}"
        if op.typed
          (l = op.typed_c(:label, fld, @name)) && "    #{l}"
        elsif op.storage_type == 'korb_value'
          "    korb_label_value(fp, vm, #{fld});"
        elsif op.storage_type == 'double'
          "    korb_label_double(fp, #{fld});"
        elsif op.storage_type =~ /\Aconst char \*\z/
          "    korb_label_cstr(fp, #{fld});"
        end
      end
      <<~C
      static void
      LABEL_#{name}(FILE *fp, NODE *n, const struct korb_vm *vm)
      {
          (void)fp; (void)n; (void)vm;
      #{lines.join("\n")}
      }
      C
    end

    # %{op:<type>} in an hn statement: the field of this node's one operand of that type (paired by type, not by node)
    def prof_sibling(s) = s.gsub(/%\{op:([^}]+)\}/) do
      ty = $1
      sib = @operands.select { it.type == ty }
      raise "#{@name}: #{s} needs one #{ty} operand, has #{sib.size}" unless sib.size == 1
      "n->u.#{@name}.#{sib[0].name}"
    end

    # the typed operands' names go into Hn (OPERAND_TYPES prof)
    def build_prof_func
      # a korb_armhint_t operand (PGARM) is D from the counts of this node's @count_profile children: the slot index of
      # each is kept (their subtrees' slots sit between), and an @eval child counted first is the node's own count
      arm = @operands.find { it.type == 'korb_armhint_t' }
      cnts = @operands.select { it.node? && it.count_profile? }
      raise "#{@name}: korb_armhint_t needs two @count_profile children, the second lazy (an @eval first one = the node's own count)" if arm && (cnts.size != 2 || cnts[1].child?)
      ci = -1
      lines = @operands.filter_map do |op|
        # @kind_profile (docs/profile_spec.md §3.2): a korb_tyhint_t operand is this node's kind slot
        next "    korb_prof_kind(w, n);" if op.type == 'korb_tyhint_t'
        next "    korb_prof_site(w, n);" if op.type == 'korb_sitehint_t'
        next "    korb_prof_arm(w, n, _ai, 2, #{cnts[0].child? ? 'true' : 'false'});" if arm && op.type == 'korb_armhint_t'
        next if op.storageless?
        next if @pg_base && %w[cond body].include?(op.name)   # the walk is the base's: P's slots do not move when a site is turned
        fld = "n->u.#{@name}.#{op.name}"
        if op.children?
          "    for (uint32_t _i = 0; _i < #{fld}_cnt; _i++) korb_prof_child(w, #{fld}[_i]);"
        elsif op.node? && op.count_profile?
          "    #{arm ? "_ai[#{ci += 1}] = w->nslots; " : ''}korb_prof_count_child(w, #{fld});"
        elsif op.node?
          "    korb_prof_child(w, #{fld});"
        elsif op.compiled_const?
          "    #{prof_sibling(op.compiled_c(:hn, fld))}"
        elsif op.typed
          (pr = op.typed_c(:hn, fld, @name)) && "    #{prof_sibling(pr)}"
        end
      end
      <<~C
      static void
      PROF_#{name}(NODE *n, struct korb_prof_walk *w)
      {
          (void)n; (void)w;
      #{arm ? "    uint32_t _ai[2] = {0, 0};\n" : ''}#{lines.join("\n")}
      }
      C
    end

    def build_walk_func
      lines = @operands.filter_map do |op|
        fld = "n->u.#{@name}.#{op.name}"
        if op.children?
          "    for (uint32_t _i = 0; _i < #{fld}_cnt; _i++) korb_node_walk(#{fld}[_i], fn, a);"
        elsif op.node?
          "    korb_node_walk(#{fld}, fn, a);"
        end
      end
      <<~C
      static void
      WALK_#{name}(NODE *n, node_walk_fn_t fn, void *a)
      {
          (void)n; (void)fn; (void)a;
      #{lines.join("\n")}
      }
      C
    end

    # Pool mode (docs/idea_code_store.md §2.4): site-specific operands come from
    # the SD instance's hole table.  `KORUBY_POOL=0` at codegen restores the
    # runtime NODE references (A/B only).
    def self.pool_mode? = ENV['KORUBY_POOL'] != '0'

    # Dispatcher signature: (CTX *c, NODE *n, korb_value *slots)
    def common_param_count = 3

    def cursor_name = "slots"

    def child_dispatch_args(slot, field)
      "c, #{field}, slots"
    end

    # Claim our slot area on entry (child-self-advance): `slots` from the
    # parent is the parent's top; advance by slot_count so our staged
    # children / $tmps live at negative offsets below our own cursor.
    def slot_area_prologue
      slot_count > 0 ? "slots += #{slot_count};" : ""
    end

    def ref_children = @operands.select { |op| op.child? && op.type == 'korb_ref' }
    def reg_children = @operands.select { |op| op.child? && op.type == 'korb_value' }

    # slot_count = staged (korb_ref) children + $tmp slots.  Register
    # children are excluded — they never touch the slot area.
    def children_op = @operands.find(&:children?)

    # @framehdr: the node reserves the callee's header cells (and so stores the
    # frame link itself, from a hole its cursor advance allocates).
    def framehdr? = @option.include?('@framehdr')
    # the operand a @framehdr node stores into the callee's link cell (OPERAND_TYPES frame_link)
    def frame_link_op = @operands.find { |op| op.typed&.frame_link }

    # Operands whose type reads them lazily (OPERAND_TYPES lazy): EVAL_<node>_H takes a hole ref (node.h KORB_FLINK_GET).
    def lazy_ops = @operands.select { |op| op.typed && op.sd_binding == :lazy }
    def lazy_flink? = !lazy_ops.empty?
    def sd_eval_name = lazy_flink? ? "EVAL_#{@name}_H" : "EVAL_#{@name}"

    # The _H twin of EVAL_<node>: the same body with each lazy operand read at each use; SD translation units only.
    def build_eval_body
      s = super
      s = arm_variants(s) if arm_op
      return s unless lazy_flink?
      h = s.sub("EVAL_#{@name}(", "EVAL_#{@name}_H(")
      lazy_ops.each do |op|
        lz = op.typed.lazy
        h = h.sub(/\b#{Regexp.escape(op.type)} #{op.name}\b/, "#{lz[:ref]} #{op.name}")
        raise "lazy #{op.name}: #{@name}" unless h.include?("#{lz[:ref]} #{op.name}")
        # each use of the operand reads the hole; a member of the same name (`e->mid`) is not the operand
        sig, body = h.split("\n{\n", 2)
        h = "#{sig}\n{\n#{body.gsub(/(?<!->)(?<![.\w])#{op.name}\b/) { "#{lz[:get]}(#{op.name})" }}"
      end
      "#{s}\n#if defined(ASTRO_SD_PATCH) || defined(ASTRO_SD_POOL)\n#{h}\n#endif"
    end

    # PGARM: the node's korb_armhint_t operand (a storageless D slot, KORB_ARM in its body)
    def arm_op = @operands.find { it.type == 'korb_armhint_t' }

    # The body again as EVAL_<node>_A1 / _A2, with KORB_ARM(arm, x) the expectation x == 1 / x == 0 (node.h); the SD of a site
    # with the hint calls that one, so gcc sees __builtin_expect straight in the branch (all in one place, 3 copies of the text)
    def arm_variants(s)
      out = [s]
      [[1, 1], [2, 0]].each do |h, e|
        out << "#undef KORB_ARM\n#define KORB_ARM(arm, x) __builtin_expect(!!(x), #{e})\n#{s.sub("EVAL_#{@name}(", "EVAL_#{@name}_A#{h}(")}"
      end
      out << "#undef KORB_ARM\n#define KORB_ARM(arm, x) (!!(x))"
      out.join("\n")
    end

    # The base suffixes (@ref / @eval_all / @eval_seq / @eval) plus `@count_profile`.
    def operand_suffix_re = /(?:@ref|@eval_all|@eval_seq|@eval)?(?:@count_profile)?/

    def parse_operands(str)
      str.split(',').each do
        raise "removed annotation (the type decides: korb_id / korb_id_list / korb_lit): #{it.strip}" if it =~ /@sym\b|@serialize\(/
      end
      super
      # `@eval_seq@count_profile` counts the tail's dispatches (each link's, as master's `NODE *b@count_profile`)
      if (op = seq_op)
        @operands.find { it.seq_link? && it.name == 'tail' }.count_profile = op.count_profile?
      end
      @operands
    end

    # @eval_seq (lib/astrogen.rb): CHECK propagates a non-NORMAL RESULT without reading the value
    def seq_check(call) = "CHECK(#{call})"
    def seq_return_expr(name) = "RESULT_OK(#{name})"
    # gcc 15's SRA of the RESULT turns the last statement's jmp into a call, so a long chain eats the C stack
    def seq_dispatch_attrs = '__attribute__((optimize("no-tree-sra"))) '

    def compute_slot_count
      return super if children_op
      validate_children!
      tmp_names = []
      child_names = @operands.select(&:child?).map(&:name)
      scan_body(@body || "") do |match|
        next unless match.start_with?('$')
        name = match[1..]
        if child_names.include?(name)
          raise "#{@name}: $#{name} — @eval operands are accessed via their parameter, not $slots"
        end
        tmp_names << name unless tmp_names.include?(name)
      end
      ref_children.size + tmp_names.size
    end

    # A register (korb_value) child must be the last @eval: any later sibling
    # evaluation could GC while the value sits unrooted in a register.
    def validate_children!
      children = @operands.select(&:child?)
      children.each_with_index do |op, i|
        next unless op.type == 'korb_value'
        unless i == children.size - 1
          raise "#{@name}: `korb_value #{op.name}@eval` must be the last @eval " \
                "(later siblings may GC) — use korb_ref"
        end
      end
      bad = children.find { |op| !%w[korb_value korb_ref].include?(op.type) }
      raise "#{@name}: @eval type must be korb_value or korb_ref (got #{bad.type})" if bad
    end

    # Staged-child cell expression (negative offset below the advanced
    # cursor).  `slot` is the index among REF children only.
    def child_storage_expr(slot)
      "slots[#{slot - slot_count}]"
    end

    def child_storage_decl(slot)
      ""
    end

    # $name substitution: REF children get slots 0..K-1 (declaration order),
    # $tmps K..; register children are rejected in compute_slot_count.
    def substitute_sp_slots(body)
      slot_map = {}
      ref_children.each_with_index { |op, i| slot_map[op.name] = i }
      tmp_idx = ref_children.size
      scan_body(body) do |match|
        next unless match.start_with?('$')
        name = match[1..]
        unless slot_map.key?(name)
          slot_map[name] = tmp_idx
          tmp_idx += 1
        end
      end

      total_slots = slot_count
      new_body = body.gsub(/
        (
          "(?:[^"\\]|\\.)*"
          | '(?:[^'\\]|\\.)*'
          | \/\/[^\n]*
          | \/\*.*?\*\/
          | \$\w+
        )
      /xm) do |m|
        if m.start_with?('$')
          name = m[1..]
          slot = slot_map[name]
          raise "unknown slot $#{name} in #{@name}" unless slot
          "#{cursor_name}[#{slot - total_slots}]"
        else
          m
        end
      end

      [new_body, total_slots]
    end

    # ---- DISPATCH glue (v2_design §7.3): staging = rooting -------------
    #
    # For each @eval in declaration order:
    #   korb_ref — `slots[off] = UNWRAP(dispatch(child));`  (staged)
    #   korb_value     — `korb_value _c<i> = UNWRAP(dispatch(child));` (register)
    # Body args: KORB_REF_AT(&slots[off]) / _c<i>.
    #
    # @eval_all (lib/astrogen.rb builds the loop / unroll): the children are
    # staged into the `_cnt` slots below the advanced cursor; the body gets
    # only the count and reads the values from `slots`.
    def eval_all_param(op) = "uint32_t #{op.name}_cnt"
    def eval_all_body_arg(op) = "_cnt"
    def eval_all_sd_body_arg(op) = 'fprintf(fp, "        %u", _cnt);'
    def eval_all_slot = "slots[(intptr_t)_i - (intptr_t)_cnt]"
    def eval_all_sd_slot = ["slots[%d]", "(int)_i - (int)_cnt"]
    # the SD's EVAL may be its own SD's twin (korb_sdi)
    def eval_all_sd_eval_name_expr = "korb_sdi_eval_name(n, \"#{sd_eval_name}\")"

    def eval_all_dispatch_prologue(kids)
      # @framehdr: reserve KORB_FRAME_HDR meta cells BELOW the staged children
      # (the callee frame's EP / link / identity at base[-2]/base[-3]/base[-4]).
      # The cursor advances by cnt+HDR but only cnt children are dispatched.
      framehdr = @option.include?('@framehdr')
      hdr = framehdr ? ' + KORB_FRAME_HDR' : ''
      # Only the link (base[-3]) is written here: the EP and the identity are the
      # callee entry's (korb_ep_set / korb_id_set).  While this site's arguments
      # are evaluated the cells hold a previous occupant's values; nothing reads
      # them (a frame's env is found through its EP and closed by its exit), and
      # a stale EP was valid when written (every GC zeroes the range above the top).
      lk = frame_link_op
      link = lk ? "n->u.#{@name}.#{lk.name}" : '0'
      zero = framehdr ? "\n          slots[-(intptr_t)_cnt - 2] = #{link};" : ''
      "slots += _cnt#{hdr};#{zero}"
    end

    # @tailcall: gcc 15's SRA of the inlined EVAL's RESULT turns its last `return EVAL_ARG` into a call, so a long
    # chain (node_seq) eats the C stack; without SRA it is a jmp
    def build_eval_dispatch
      return super if seq_op
      c = !children_op && @operands.any? { it.child? || it.typed&.get } ? build_eval_dispatch_1 : super
      return c unless @option.include?('@tailcall')
      c.sub(/^static __attribute__\(\(no_stack_protector\)\) /) { "#{$&}__attribute__((optimize(\"no-tree-sra\"))) " }
    end

    def build_eval_dispatch_1
      child_ops = @operands.select(&:child?)

      ref_slot = {}
      ref_children.each_with_index { |op, i| ref_slot[op.name] = i }

      stage_stmts = child_ops.map do |op|
        field = "n->u.#{@name}.#{op.name}"
        call = "UNWRAP((*#{field}->head.dispatcher)(#{child_dispatch_args(nil, field)}))"
        if op.type == 'korb_ref'
          "    #{child_storage_expr(ref_slot[op.name])} = #{call};"
        else
          "    korb_value _c_#{op.name} = #{call};"
        end
      end.join("\n")

      body_args = comma_operands(@operands.map do |op|
        if op.child?
          if op.type == 'korb_ref'
            "KORB_REF_AT(&#{child_storage_expr(ref_slot[op.name])})"
          else
            "_c_#{op.name}"
          end
        elsif op.storageless?
          op.dispatch_default_expr
        elsif op.ref?
          "&n->u.#{@name}.#{op.name}"
        elsif op.node?
          op.dispatch_node_args(@name)
        elsif op.typed
          op.typed_value("n->u.#{@name}.#{op.name}")   # korb_lit: the field itself, or a read through the cell
        else
          "n->u.#{@name}.#{op.name}"
        end
      end)

      advance = slot_area_prologue.empty? ? "" : "    #{slot_area_prologue}\n"
      <<~C
      static __attribute__((no_stack_protector)) #{result_type}
      DISPATCH_#{@name}(#{@prefix_args.join(', ')})
      {
      #{dispatch_prologue}#{advance}#{stage_stmts}
          return EVAL_#{@name}(#{prefix_call_args.join(', ')}#{body_args});
      }
      C
    end

    # Allocator: identical to the base, but @eval_all operands need two field
    # assignments (array ptr + count) — done via Operand#alloc_assignment.
    # nodes live in the VM's arena (node.c); the embed builders (--build) have `CTX *_ectx`
    def alloc_ctx_param = "struct korb_node_arena *na"
    def alloc_ctx_arg = "na"
    def alloc_ctx_emit = "_ectx->vm->node_arena"

    def build_allocator
      # @ref fields as KORB_REF_INIT does them (an inline cache starts empty, not zeroed: its 0 is a class's klass word)
      unless children_op
        # korb_lit: the cell learns its node (released when the node's unit dies) and the field to fill
        own = @operands.select { it.typed&.own }.map { "    #{it.typed_c(:own, "_n->u.#{@name}.#{it.name}", @name)}\n" }.join
        return super.gsub(/memset\(&(_n->u\.[\w.]+), 0, sizeof\(\1\)\);/) { "KORB_REF_INIT(&#{$1});" }.sub(/^    OPTIMIZE\(_n\);/) { own + $& }
      end
      alloc_ops = @operands.reject { |o| o.ref? || o.storageless? }
      ref_ops = @operands.select(&:ref?)
      sname = "#{@name}_struct"
      # @pg_variant: room to become the variant in place, only in a run that has a profile (node.c)
      size = "sizeof(struct #{sname})"
      size = "(node_pg_room(na) ? sizeof(struct #{@pg_variant}_struct) : #{size})" if @pg_variant
      room = @pg_variant ? "    _n->head.flags.pg_room = node_pg_room(na);\n" : ''
      <<~C
      NODE *
      ALLOC_#{name}(#{alloc_params}) {
          NODE *_n = #{alloc_node_allocate("sizeof(struct NodeHead) + #{size}")};
          _n->head.dispatcher = #{alloc_dispatcher_expr};
          _n->head.dispatcher_name = "DISPATCH_#{@name}";
          _n->head.kind = &kind_#{@name};
      #{room}#ifdef ASTRO_NODEHEAD_SLOT_COUNT
          _n->head.slot_count = #{slot_count};
      #endif
      #ifdef ASTRO_NODEHEAD_PARENT
          _n->head.parent = NULL;
      #endif
      #ifdef ASTRO_NODEHEAD_JIT_STATUS
          _n->head.jit_status = JIT_STATUS_Unknown;
      #endif
      #ifdef ASTRO_NODEHEAD_DISPATCH_CNT
          _n->head.dispatch_cnt = 0;
      #endif
          _n->head.flags.has_hash_value = false;
          _n->head.flags.is_specialized = false;
          _n->head.flags.is_specializing = false;
          _n->head.flags.is_dumping = false;
          _n->head.flags.no_inline = #{no_inline? ? true : false};
      #{alloc_ops.map { it.alloc_assignment(name) }.join("\n")}
      #{ref_ops.map { "    KORB_REF_INIT(&_n->u.#{name}.#{it.name});" }.join("\n")}
          OPTIMIZE(_n);
          if (OPTION.record_all) code_repo_add(NULL, _n, false);
          return _n;
      }
      C
    end

    # Structural hash: a @eval_all node also hashes its own-SD bit (korb_sdi)
    # One H (h1proto): the hints D put on the node (0 merges nothing: an unannotated tree hashes as before) and the cold mark
    def build_hash_func
      extra = @operands.select(&:tyhint?).map { "    { const uint32_t _x = #{it.hint_fn}(n); if (_x) h = hash_merge(h, hash_uint32(_x)); }\n" }.join
      extra << "    if (n->head.flags.sd_inl) h = hash_merge(h, hash_uint32(0x5d10u + n->head.flags.sd_inl));   /* its own SD (korb_sdi) */\n" if children_op
      extra << "    if (n->head.flags.pg_cold) h = hash_merge(h, hash_uint32(0xc01dc01du));   /* the parent's SD reaches it indirectly */\n"
      super.sub(/^    return h;$/) { "#{extra}#{$&}" }
    end

    # SD prologue of a @eval_all node: the DISPATCH cursor advance with the
    # count baked.  @framehdr nodes must reserve KORB_FRAME_HDR meta cells
    # below the staged children and write the link, exactly like the
    # interpreted dispatcher (eval_all_dispatch_prologue).
    def eval_all_sd_prologue_emitter(kids)
      return 'fprintf(fp, "    slots += %u;\\n", _cnt);' unless @option.include?('@framehdr')
      # The frame link is the FIRST hole this SD allocates, so it is
      # emitted here, before the children's — hole order is allocation
      # order and the desc table is written from the same accumulator.
      # KORUBY_FLINK=0 at codegen: store the plain zero the frame link
      # replaced, everything else unchanged — an A/B for the store alone.
      lk = frame_link_op
      link_emit = if lk && ENV['KORUBY_FLINK'] != '0'
                    if pool_mode?
                      # The link goes to memory as an immediate: a
                      # register-materialized hole (movabs, 10 bytes)
                      # would cost more code than the zero store it
                      # replaces, which shows up as I-cache in tight
                      # loops.  korb_flink_make keeps the baked value
                      # inside the signed 32-bit form this needs.
                      'const uint32_t _flink_hole = astro_hole_alloc(_hf, &_h, ASTRO_HOLE_EMIT, "u.' + @name + '.' + lk.name + '", -1);' + "\n" +
                      '          fprintf(fp, "    HOLE_STORE32(%u, slots[-(intptr_t)%u - 2]);\\n", _flink_hole, _cnt);'
                    else
                      'fprintf(fp, "    slots[-(intptr_t)%u - 2] = %" PRIu64 "U;\\n", _cnt, n->u.' + @name + '.' + lk.name + ');'
                    end
                  else
                    'fprintf(fp, "    slots[-(intptr_t)%u - 2] = 0;\\n", _cnt);'
                  end
      'fprintf(fp, "    slots += %u + KORB_FRAME_HDR;\\n", _cnt);' + "\n" +
      '          ' + link_emit
    end

    def sd_prelude_emitter
      s = @operands.filter_map { _1.site_fn_def(@name) }
      s.empty? ? '' : "{ #{s.join(' ')} }\n            "
    end

    # ---- SD emission: same shape, children direct-called by SD name ----
    def build_specializer
      return super if seq_op || children_op
      child_ops = @operands.select(&:child?)
      ref_slot = {}
      ref_children.each_with_index { |op, i| ref_slot[op.name] = i }
      # Base Operand#build_specializer (for @eval) interpolates
      # `@owner.child_storage_expr(@sp_slot)` — feed it the REF slot index;
      # register children are handled inline below and never consult it.
      child_ops.each { |op| op.sp_slot = ref_slot[op.name] || 0 }

      child_nodes = []
      args = []
      @operands.each do |op|
        if op.child? && op.type == 'korb_value'
          child_nodes << "    SPECIALIZE(fp, n->u.#{@name}.#{op.name});"
          args << "    fprintf(fp, \"        _c_#{op.name}\");"
        else
          cn, arg = op.build_specializer(@name)
          child_nodes << cn if cn
          args << arg
        end
      end

      setup_emitters = child_ops.map do |op|
        field = "n->u.#{@name}.#{op.name}"
        if op.type == 'korb_ref'
          lhs = child_storage_expr(ref_slot[op.name])
        else
          lhs = "korb_value _c_#{op.name}"
        end
        child_call_emitter(lhs, nil, field, "u.#{@name}.#{op.name}")
      end
      unless slot_area_prologue.empty?
        setup_emitters.unshift("    fprintf(fp, \"    #{slot_area_prologue}\\n\");")
      end

      decls = @operands.find_all(&:node?).map do |op|
        field_name = "n->u.#{@name}.#{op.name}"
        # a no_inline child is called through its dispatcher in either mode: no decl (its name may not be set yet)
        cond = "#{field_name} && !#{field_name}->head.flags.no_inline"
        "    if (#{cond}) { fprintf(fp, \"static inline #{result_type} %s(#{sd_inline_decl_params});\\n\", #{field_name}->head.dispatcher_name); }"
      end

      if @option.include? '@noinline'
        return <<~C
        static void
        SPECIALIZE_#{@name}(FILE *fp, NODE *n, bool is_public)
        {
            /* do nothing */
        }
        C
      end

      <<~C
      static void
      SPECIALIZE_#{@name}(FILE *fp, NODE *n, bool is_public)
      {
      #{ child_nodes.join("\n") }
          const char *dispatcher_name = alloc_dispatcher_name(n);
          n->head.dispatcher_name = dispatcher_name;
      #{sd_pool_open}
          if (astro_emit_sd_comments_p()) {
              fprintf(fp, "// ");
              DUMP(fp, n, true);
              fprintf(fp, "\\n");
          }

      #{ decls.join("\n") }

          #{sd_prelude_emitter}if (!is_public) fprintf(fp, "static inline #{pool_mode? ? 'ASTRO_SD_INLINE_ATTR ' : ''}#{@option.include?('@always_inline') ? '__attribute__((always_inline)) ' : ''}");
          fprintf(fp, "__attribute__((no_stack_protector)) #{result_type}\\n");
      #{sd_signature_emitter}
          fprintf(fp, "{\\n");
      #{sd_pool_prologue_emitter}
      #{ setup_emitters.join("\n        ") }
      #{
        if args.empty?
          '          fprintf(fp, "    return EVAL_' + @name + '(' + prefix_call_args.join(', ') + ');\\n");'
        else
          <<~INNER.chomp
                  fprintf(fp, "    return #{sd_eval_name}#{arm_op ? '%s' : ''}(#{prefix_call_args.join(', ')}, \\n"#{arm_op ? ", korb_arm_sfx(korb_armhint_of(n))" : ''});
              #{ args.join("\n    fprintf(fp, \",\\n\");\n") }
                  fprintf(fp, "\\n    );\\n");
          INNER
        end
      }
          fprintf(fp, "}\\n\\n");
      #{sd_pool_close}}
      C
    rescue ASTroGen::NodeDef::UnsupportedOperand
      "#define SPECIALIZE_#{@name}  NULL\n"
    end

    class Operand < ASTroGen::NodeDef::Node::Operand
      # `@eval_all` / `@eval_seq` are lib/astrogen.rb's (the values of a
      # @eval_all go to the slots below the cursor, see eval_all_slot).
      def initialize(type, name)
        # `@count_profile` (docs/profile_spec.md §3.1): the profile counts this child's dispatches on its own
        @count_profile = name.end_with?('@count_profile')
        name = name.sub(/@count_profile$/, '') if @count_profile
        @compiled_const = type.match?(/\bCOMPILED_CONST\b/)
        type = type.sub(/\bCOMPILED_CONST\s+/, '') if @compiled_const
        super(type, name)
        raise "#{name}: COMPILED_CONST needs @ref and a COMPILED_TYPES row (#{@type})" if @compiled_const && !(ref? && COMPILED_TYPES[@type])
      end

      # ---- `COMPILED_CONST T *x@ref` (docs/profile_spec.md §13, user 2026-12-10): the interp reads and writes the node's
      # cache; an SD bound while `on` holds gets a constant copy of it, otherwise the cache as any @ref.  By type:
      #   on:     C condition on the field %{f}: the copy is in force (a cache filled from P, never written again)
      #   hash:   H's part, 0 when not on (the body keeps its H; off_ref: it keeps a plain @ref operand's, which merges 0)
      #   hn:     the profile walk's statement (%{op:<type>} as OPERAND_TYPES' hn)
      #   holes:  the copy's fields that differ per run (pool: equal holes, KORUBY_POOL=0: read from the node), each paired with
      #   consts: the fields baked as numbers (in H); a pair whose const is `unused` is not tested (its hole field is 0)
      #   fixed:  the other fields' values
      #   sck:    the copy carries the cache's `sck` as a number, and at a LEAD site `home` (§13.7): the hole that holds the
      #           node's cache address, passed as that hole's address so only the miss reads it (KORUBY_POOL=0: the address)
      COMPILED_TYPES = {
        'struct korb_ivgcache *' => {
          on: '(%{f}.flags & KORB_IVG_FROM_P)', hash: 'korb_ivg_hash(&%{f})',
          hn: 'korb_prof_ivg(w, &%{f}, %{op:korb_id});',
          holes: %w[shape_id shape_id2 shape_id3 shape_id4], consts: %w[slot slot2 slot3 slot4], unused: 'KORB_SHAPE_NONE',
          sck: true, fixed: { 'flags' => 'KORB_IVG_FROM_P' } },
        # opt_holes: a field that is 0 or differs per run (0 is baked, in H by the type's hash)
        'struct korb_ivcache *' => {
          on: '(%{f}.flags & KORB_IVC_FROM_P)', hash: 'korb_ivc_hash(&%{f})',
          hn: 'korb_prof_ivc(w, &%{f}, %{op:korb_id});',
          holes: %w[shape_id], consts: %w[slot], unused: 'KORB_SHAPE_NONE', opt_holes: %w[from_shape],
          sck: true, fixed: { 'flags' => 'KORB_IVC_FROM_P' } },
        # fn_holes: a field that is a function, called directly (a function hole, idea_code_store.md §2.4.7; in H only as
        #           the hole's ordinal); nums: fields baked as numbers (in H by the type's hash); live: the copy's field for
        #           the node's cache, which everything else is read from; pool_only: KORUBY_POOL=0 passes the cache itself
        # site_fn:  a fn hole the copy does not hold itself: `def` (a C macro, given the SD's name, the hole's ordinal and
        #           `nums`) defines a function of the site before the node's SD function, `ref` is the copy's field
        'struct korb_inlcache *' => {
          on: '(korb_ic_bake_p(n, &%{f}))', hash: 'korb_ic_hash(n, &%{f})',
          hn: 'korb_prof_ic(w, n, &%{f}, %{op:korb_id});',
          holes: [], consts: [], fn_holes: %w[cfn], nums: %w[cblk], live: 'home', pool_only: true, fixed: { 'baked' => '1' },
          off_ref: true, site_fn: { 'cfn' => { def: 'KORB_CFN_SITE_DEF', ref: 'KORB_CFN_SITE_REF', nums: %w[cblk] } } },
      }.freeze
      def compiled_const? = @compiled_const
      # the statement that prints the copy's field for fn hole `h` (ordinal _e, hole _k)
      def site_fn_ref(h)
        sf = (compiled[:site_fn] || {})[h]
        sf ? "fprintf(fp, \".#{h} = #{sf[:ref]}(%s, %u, %u), \", dispatcher_name, _k, _e);"
           : "fprintf(fp, \".#{h} = HOLE_EQ_FN(%u, %u), \", _k, _e);"
      end
      # site_fn: prints `<def>(<SD name>, <the fn hole's ordinal>, <nums...>)` before the node's SD function
      def site_fn_def(node_name)
        return nil unless compiled_const? && compiled[:site_fn] && !(compiled[:pool_only] && !pool_mode?)
        f = "n->u.#{node_name}.#{name}"
        compiled[:site_fn].map do |h, r|
          nums = r[:nums].map { ", (unsigned)#{f}.#{_1}" }.join
          "if #{compiled_c(:on, f)} fprintf(fp, \"#{r[:def]}(%s, %u#{', %u' * r[:nums].size})\\n\", dispatcher_name, astro_hole_fn_ord(&#{f}.#{h})#{nums});"
        end.join(" ")
      end
      def compiled = COMPILED_TYPES[@type]
      def compiled_c(key, f) = compiled[key].gsub('%{f}', f)

      # the SD's argument: the constant copy when `on`, else what any @ref of the type passes
      def compiled_arg(node_name)
        @compiled_inner = true
        _, other = build_specializer(node_name)
        @compiled_inner = false
        r = compiled
        return other if r[:pool_only] && !pool_mode?
        f = "n->u.#{node_name}.#{self.name}"
        st = @type.sub(/\s*\*\s*\z/, '')
        lines = ["        fprintf(fp, \"        &(#{st}){\");"]
        # a hole of the copy is an equal hole (idea_code_store.md §2.4.6): the type's hash took the same ordinal
        eq_hole = lambda do |h, more_fmt, more_arg|
          path = "u.#{node_name}.#{self.name}.#{h}"
          "{ const uint32_t _e = astro_hole_eq_ord(#{f}.#{h}); const uint32_t _k = astro_hole_alloc_eq(_hf, &_h, \"#{path}\", _e); " \
            "fprintf(fp, \".#{h} = HOLE_EQ_U32(%u, %u), #{more_fmt}\", _k, _e#{more_arg}); }"
        end
        r[:holes].zip(r[:consts]).each do |h, k|
          lines << "        if (#{f}.#{k} == #{r[:unused]}) fprintf(fp, \".#{h} = 0, .#{k} = #{r[:unused]}, \");"
          lines << (pool_mode? ? "        else #{eq_hole.(h, ".#{k} = %d, ", ", (int)#{f}.#{k}")}"
                               : "        else fprintf(fp, \".#{h} = #{f}.#{h}, .#{k} = %d, \", (int)#{f}.#{k});")
        end
        (r[:opt_holes] || []).each do |h|
          lines << "        if (#{f}.#{h} == 0) fprintf(fp, \".#{h} = 0, \");"
          lines << (pool_mode? ? "        else #{eq_hole.(h, '', '')}" : "        else fprintf(fp, \".#{h} = #{f}.#{h}, \");")
        end
        (r[:fn_holes] || []).each do |h|   # its own ordinal: the field's address (the type's hash took the same)
          lines << "        { const uint32_t _e = astro_hole_fn_ord(&#{f}.#{h}); " \
                   "const uint32_t _k = astro_hole_alloc_eq(_hf, &_h, \"u.#{node_name}.#{self.name}.#{h}\", _e); " \
                   "#{site_fn_ref(h)} }"
        end
        (r[:nums] || []).each { |h| lines << "        fprintf(fp, \".#{h} = %u, \", (unsigned)#{f}.#{h});" }
        if r[:live]
          lines << "        fprintf(fp, \".#{r[:live]} = (#{@type})HOLE_PTR(%u), \", astro_hole_alloc(_hf, &_h, ASTRO_HOLE_ADDR, \"u.#{node_name}.#{self.name}\", -1));"
        end
        if r[:sck]
          home = pool_mode? ? ["P + %u", ", astro_hole_alloc(_hf, &_h, ASTRO_HOLE_ADDR, \"u.#{node_name}.#{self.name}\", -1)"] : ["&#{f}", '']
          lines << "        if (#{f}.sck & KORB_SCK_LEAD) fprintf(fp, \".home = #{home[0]}, \"#{home[1]});"
          lines << "        fprintf(fp, \".sck = %uu, \", (unsigned)#{f}.sck);"
        end
        lines << "        fprintf(fp, \"#{r[:fixed].map { |k, v| ".#{k} = #{v}" }.join(', ')}}\");"
        "    if #{compiled_c(:on, f)} {\n#{lines.join("\n")}\n    } else {\n#{other}\n    }"
      end

      # ---- Operand types that decide their own handling (todo.md, user 2026-12-08 「型でわける」) ----
      # Each row states all four: how the value persists (--build: dump → load), what it adds to the profile key Hn,
      # how it is stored at run time and what GC does with it, and how an SD binds it (bind / nopool).
      # Templates: %{f} the NODE field, %{v} the value (get applied to %{f}), %{n} the list's length (LIST_LEN),
      # %{name} the operand's name.
      #   persist: prints the ALLOC argument that rebuilds the value at load (the dump); load: what that does
      #   hn:      the Hn statement, or :none
      #   field:   the NODE field's C type (default: the type); body: the type EVAL takes (default: the type)
      #   get:     the value from the field; gc: :none, or what roots the value; own: the allocator's statement for it
      #   bind:    the SD's binding with pool holes (:hole, `hole` = its argument, [cond, then, else] picks by #if);
      #   nopool:  the same without holes (KORUBY_POOL=0).  :node reads the NODE at run time.  The structure hash
      #            follows from these (sd_binding / typed_hash_call): left out only when never baked as a constant.
      #            :const bakes the value into the SD (`const` = [format, argument]), so it must be in the hash (`hash`).
      #   frame_link: a @framehdr node stores it into the callee's link cell right after advancing the cursor, and the SD
      #            binds that same hole (`frame_link` = its argument); KORUBY_FLINK=0 at codegen falls back to `bind`
      #   lazy:    a non-@framehdr node's SD passes a hole ref ({ref: param type, get: read macro, hole: argument}) and
      #            EVAL_<node>_H reads it at each use, so a hot path that never uses it never loads it
      #   label / dump: the bonsai label (:none) and DUMP's text
      TypeRule = Struct.new(:persist, :load, :hn, :field, :body, :get, :gc, :own, :bind, :hole, :nopool, :const, :hash,
                            :frame_link, :lazy, :label, :dump, keyword_init: true)
      OPERAND_TYPES = {
        # an interned symbol ID (typedef uint32_t)
        'korb_id' => TypeRule.new(
          persist: 'koruby_emit_intern(fp, %{f});', load: 'korb_intern by name (0 stays 0)',
          hn:      'korb_prof_sym(w, %{f});',
          gc:      :none,
          bind:    :hole, hole: 'HOLE_U32(%u)', nopool: :node,
          lazy:    { ref: 'korb_u32_ref', get: 'KORB_U32_GET', hole: 'KORB_U32_HOLE(%u)' },
          label:   'korb_label_sym(fp, vm, %{f});',
          dump:    'fprintf(fp, "%u", %{f});'),
        # %{n} IDs packed as uint32 in a const char * (typedef); allocated with the AST
        'korb_id_list' => TypeRule.new(
          persist: 'koruby_emit_syms(fp, %{f}, %{n});', load: 'korb_embed_syms interns each name',
          hn:      'korb_prof_syms(w, (const uint32_t *)(const void *)%{f}, %{n});',
          gc:      :none,
          bind:    :hole, hole: '(const char *)HOLE_PTR(%u)', nopool: :node,
          label:   'korb_label_syms(fp, vm, (const uint32_t *)(const void *)%{f}, %{n});',
          dump:    'astro_fprintf_cstr(fp, %{f});'),
        # node_binding's scope table [L, ns..., (id, depth, slot)*%{n}]: only the first of each triple is an ID
        'korb_id_scope' => TypeRule.new(
          persist: 'koruby_emit_binding_scope(fp, %{f}, %{n});', load: 'korb_embed_binding_scope interns the IDs only',
          hn:      :none,
          gc:      :none,
          bind:    :hole, hole: '(const char *)HOLE_PTR(%u)', nopool: :node,
          label:   :none,
          dump:    'astro_fprintf_cstr(fp, %{f});'),
        # a literal object made at load (docs/literal_serialize.md): with a pinned space the field is the value,
        # without it the address of its cell in the VM's literal table
        'korb_lit' => TypeRule.new(
          persist: 'koruby_emit_serialized(fp, "korb_lit", korb_lit_dump, %{v});', load: 'korb_lit_cell, filled by korb_lit_load',
          hn:      :none,
          field:   'korb_lit_slot_t', body: 'korb_value', get: 'KORB_LIT_GET(%{f})',
          gc:      'the literal table cell roots it (released with the node unit)', own: 'korb_lit_own(&%{f}, _n);',
          bind:    :hole, hole: ['ARO_GC_HAS_PIN_SPACE', '(korb_value)HOLE_U64(%u)', '*(korb_value *)HOLE_PTR(%u)'],
          nopool:  :node,
          label:   'korb_label_value(fp, vm, %{v});',
          dump:    'fputs("<%{name}>", fp);'),
        # the address of a site's class cell; only nodes made at bake have one (never persisted)
        'korb_cell' => TypeRule.new(
          persist: 'fputs("NULL", fp);', load: 'not persisted: the bake makes the node',
          hn:      :none,
          gc:      :none,
          bind:    :hole, hole: '(korb_cell)HOLE_PTR(%u)', nopool: :node,
          label:   :none,
          dump:    'fputs("<cell>", fp);'),
        # a source line for diagnostics (raise sites, warnings): out of the hash so nodes on different lines share SDs
        'korb_line' => TypeRule.new(
          persist: 'fprintf(fp, "%uU", %{f});', load: 'the number',
          hn:      :none,
          gc:      :none,
          bind:    :hole, hole: 'HOLE_U32(%u)', nopool: :node,
          lazy:    { ref: 'korb_u32_ref', get: 'KORB_U32_GET', hole: 'KORB_U32_HOLE(%u)' },
          label:   :none,
          dump:    'fprintf(fp, "%u", %{f});'),
        # the frame link word (context.h, korb_flink_make: line + distance to the enclosing frame); depends on the
        # enclosing frame's layout, so a hole in pool mode; KORUBY_POOL=0 bakes it and hashes it
        'korb_flink' => TypeRule.new(
          persist: 'fprintf(fp, "%lluULL", (unsigned long long)%{f});', load: 'the number',
          hn:      :none,
          gc:      :none,
          bind:    :hole, hole: '(uint64_t)HOLE_U64(%u)',
          nopool:  :const, const: ['(korb_value)%lluULL', '(unsigned long long)%{f}'], hash: 'hash_uint64(%{f})',
          frame_link: '(korb_value)HOLE_U64(%u)',
          lazy:    { ref: 'korb_flink_ref', get: 'KORB_FLINK_GET', hole: 'KORB_FLINK_HOLE(%u)' },
          label:   :none,
          dump:    'fprintf(fp, "%lluULL", (unsigned long long)%{f});'),
      }.freeze
      OPERAND_TYPES.each do |ty, r|
        %i[persist load hn gc bind nopool label dump].each { |k| raise "OPERAND_TYPES #{ty}: no #{k}" if r[k].nil? }
        raise "OPERAND_TYPES #{ty}: bind :hole needs hole" if r.bind == :hole && !r.hole
        raise "OPERAND_TYPES #{ty}: :const needs const and hash" if [r.bind, r.nopool].include?(:const) && !(r.const && r.hash)
      end

      # the length of a list-typed operand, from the node's other operands
      LIST_LEN = {
        %w[node_call_kw kw_syms]   => 'n->u.node_call_kw.argv_cnt - 1U - n->u.node_call_kw.pos_argc',
        %w[node_send_kw kw_syms]   => 'n->u.node_send_kw.argv_cnt - 1U - n->u.node_send_kw.pos_argc',
        %w[node_undef mids]        => 'n->u.node_undef.cnt',
        %w[node_binding nest_syms] => 'n->u.node_binding.nest_cnt',
        %w[node_nesting name_syms] => 'n->u.node_nesting.name_cnt',
        %w[node_binding name_syms] => 'n->u.node_binding.name_cnt',
      }.freeze

      def typed = OPERAND_TYPES[@type]

      # a typed operand's template, filled for the field `f` of node `node_name` (nil when the type has none)
      def typed_c(key, f, node_name)
        t = typed[key]
        return nil if t.nil? || t == :none
        if t.include?('%{n}')
          n = LIST_LEN[[node_name.to_s, self.name]] or raise "#{node_name}.#{self.name}: #{@type} has no length in LIST_LEN"
          t = t.gsub('%{n}', n.include?(' ') ? "(#{n})" : n)
        end
        t.gsub('%{v}', typed_value(f)).gsub('%{f}', f).gsub('%{name}', self.name)
      end

      def typed_value(f) = typed&.get ? typed.get.gsub('%{f}', f) : f

      # The one place the hash and the SD agree: how this mode binds the value, and so whether the hash may leave it out
      def sd_binding
        return typed.nopool unless pool_mode?
        return :frame_link if typed.frame_link && @owner.framehdr? && ENV['KORUBY_FLINK'] != '0'
        return :lazy if typed.lazy && !@owner.framehdr?
        typed.bind
      end
      HOLE_BINDINGS = %i[hole frame_link lazy].freeze
      def typed_hash_call(val)
        b = sd_binding
        return '0' if HOLE_BINDINGS.include?(b) || b == :node
        raise "#{@owner&.name}.#{name}: #{@type} is bound as #{b.inspect} but has no hash" unless b == :const && typed.hash
        typed.hash.gsub('%{f}', val)
      end

      # the SD's argument, as sd_binding says
      def typed_hole_arg(node_name)
        f = "n->u.#{node_name}.#{self.name}"
        one = ->(h) { "    fprintf(fp, \"        #{h}\", astro_hole_alloc(_hf, &_h, ASTRO_HOLE_EMIT, \"u.#{node_name}.#{self.name}\", -1));" }
        case sd_binding
        when :node
          "    fprintf(fp, \"        #{typed_value(f)}\");"
        when :const
          "    fprintf(fp, \"        #{typed.const[0]}\", #{typed.const[1].gsub('%{f}', f)});"
        when :frame_link   # the hole the cursor advance allocated (build_children_specializer)
          "    fprintf(fp, \"        #{typed.frame_link}\", _flink_hole);"
        when :lazy
          one[typed.lazy[:hole]]
        when :hole
          h = typed.hole
          h.is_a?(Array) ? "#if #{h[0]}\n#{one[h[1]]}\n#else\n#{one[h[2]]}\n#endif" : one[h]
        else
          raise "#{node_name}.#{self.name}: #{@type} has no SD binding #{sd_binding.inspect}"
        end
      end

      def count_profile? = @count_profile
      attr_writer :count_profile
      # `korb_tyhint_t ty` is storageless — the interp's slot in DISPATCH, korb_tyhint_of(n) (D) baked by SPECIALIZE and in H
      def tyhint? = %w[korb_tyhint_t korb_sitehint_t korb_armhint_t].include?(@type)   # EXPERIMENT PGSITE / PGARM: the site and arm hints ride the same path
      def hint_fn = { 'korb_sitehint_t' => 'korb_sitehint_of', 'korb_armhint_t' => 'korb_armhint_of' }.fetch(@type, 'korb_tyhint_of')
      def storageless? = tyhint? || super
      def dispatch_default_expr = tyhint? ? (@type == 'korb_tyhint_t' ? 'KORB_DISPATCH_KIND(n)' : '0') : super

      def storage_type = typed&.field || super

      def eval_param
        return "#{typed.body} #{name}" if typed&.body
        super
      end

      def hash_stmt(node_name, kind)
        return super unless compiled_const?
        return "    h = hash_merge(h, #{compiled_c(:hash, "n->u.#{node_name}.#{@name}")});" if compiled[:off_ref]
        "    { const node_hash_t _x = #{compiled_c(:hash, "n->u.#{node_name}.#{@name}")}; if (_x) h = hash_merge(h, _x); }"
      end

      def hash_call(val, kind: :horg)
        return '0' if tyhint?   # merged by build_hash_func only when D set it
        return typed_hash_call(val) if typed   # out of the hash unless sd_binding bakes it
        case @type
        when 'struct korb_callcache *', 'struct korb_ivcache *', 'struct korb_ivgcache *', 'struct korb_cvcache *', 'struct korb_constcache *', 'struct korb_gvarcache *', 'struct korb_cpcache *', 'struct korb_fscache *', 'struct korb_inlcache *', 'struct korb_supcache *', 'struct korb_oncecell *', 'struct korb_oncecell *'
          '0'   # mutable runtime cache — not part of structure
        when 'korb_value'
          # Symbol literals are runtime-ref'd by the SD (build_specializer), so
          # exclude the per-process ID from the hash: structurally identical
          # sym lits share one SD and the store binds across intern orders.
          return super if child?
          "(SYMBOL_P(#{val}) ? hash_uint64(0xCu) : hash_uint64((uint64_t)(uintptr_t)(#{val})))"
        else
          super
        end
      end

      def build_dumper(node_name)
        return super if children?
        return "        #{typed_c(:dump, "n->u.#{node_name}.#{name}", node_name)}" if typed
        case @type
        when 'struct korb_callcache *', 'struct korb_ivcache *', 'struct korb_ivgcache *', 'struct korb_cvcache *', 'struct korb_constcache *', 'struct korb_gvarcache *', 'struct korb_cpcache *', 'struct korb_fscache *', 'struct korb_inlcache *', 'struct korb_supcache *', 'struct korb_oncecell *'
          "        fprintf(fp, \"<cc>\");"
        else
          super
        end
      end

      CACHE_TYPES = ['struct korb_callcache *', 'struct korb_ivcache *', 'struct korb_ivgcache *', 'struct korb_cvcache *', 'struct korb_constcache *', 'struct korb_gvarcache *', 'struct korb_cpcache *', 'struct korb_fscache *',
                     'struct korb_inlcache *', 'struct korb_supcache *', 'struct korb_oncecell *'].freeze

      # Pool mode: everything the SD used to read from the NODE at runtime.
      # (Symbol literals are decided at emission time — see build_specializer.)
      def hole?
        return HOLE_BINDINGS.include?(sd_binding) if typed
        return false if child? || children? || eval_seq?
        CACHE_TYPES.include?(@type) ||
          %w[void\ * const\ char\ * korb_value].include?(@type) || node?
      end

      def build_specializer(name)
        return nil, compiled_arg(name) if compiled_const? && !@compiled_inner
        return nil, "    fprintf(fp, \"        %uu\", (unsigned)#{hint_fn}(n));" if tyhint?
        return nil, typed_hole_arg(name) if typed
        # Bare korb_value operand (node_lit): Symbol literals are per-process
        # interned IDs, so baking the raw bits breaks any consumer with a
        # different intern order (--build exes rebuild the AST without
        # parsing).  Runtime-ref symbols (a hole in pool mode); other
        # immediates bake as constants.
        if !child? && @type == 'korb_value'
          sym_ref = if pool_mode?
            "        fprintf(fp, \"        (korb_value)HOLE_U64(%u)\", astro_hole_alloc(_hf, &_h, ASTRO_HOLE_EMIT, \"u.#{name}.#{self.name}\", -1));\n"
          else
            "        fprintf(fp, \"        n->u.#{name}.#{self.name}\");\n"
          end
          return nil,
            "    if (SYMBOL_P(n->u.#{name}.#{self.name}))\n" +
            sym_ref +
            "    else\n" \
            "        fprintf(fp, \"        (korb_value)0x%lxL\", (long)n->u.#{name}.#{self.name});"
        end
        # Pool mode: the base class routes every hole? operand (caches,
        # void *, byte arrays, lazy children) to HOLE_*; typed operands returned above.
        return super if pool_mode? && !(child? && @type == 'korb_ref')
        # Staged (korb_ref) @eval: the EVAL arg is a korb_ref to the
        # staging cell, mirroring the DISPATCH glue (the base default
        # would pass the bare cell expression).
        if child? && @type == 'korb_ref'
          cn = "    SPECIALIZE(fp, n->u.#{name}.#{self.name});"
          arg = "    fprintf(fp, \"        KORB_REF_AT(&#{owner.child_storage_expr(sp_slot)})\");"
          return cn, arg
        end
        case @type
        when 'struct korb_callcache *', 'struct korb_ivcache *', 'struct korb_ivgcache *', 'struct korb_cvcache *', 'struct korb_constcache *', 'struct korb_gvarcache *', 'struct korb_cpcache *', 'struct korb_fscache *', 'struct korb_inlcache *', 'struct korb_supcache *', 'struct korb_oncecell *'
          # @ref operand stored inline in the union; pass its address.
          return nil, "    fprintf(fp, \"        &n->u.#{name}.#{self.name}\");"
        when 'const char *'
          # String literal bytes may contain NULs; astro_fprint_cstr would
          # truncate (docs: feedback_astro_cstr_truncation).  Always emit a
          # runtime reference instead of baking the literal.
          return nil, "    fprintf(fp, \"        n->u.#{name}.#{self.name}\");"
        when 'void *'
          # Per-process pointer (parse-built descriptor arrays): the base
          # class bakes NULL, which forced every such node to be @noinline —
          # and a @noinline node dispatches its CHILDREN through the
          # interpreter even inside AOT code (optcarrot: massign rhs ~3%).
          # The hash already folds void* to a constant, so reference the
          # node field at runtime instead.
          return nil, "    fprintf(fp, \"        n->u.#{name}.#{self.name}\");"
        else
          super
        end
      end

      # --build embedding (_embed.c).  The framework default covers scalars and
      # NODE* children; everything koruby adds on top — symbol IDs, NUL-bearing
      # byte arrays, @eval_all, and the parse-built structures behind `void *`
      # operands — routes through the hand-written koruby_emit_* helpers
      # (node_embed.c), whose printed expressions re-intern via `_ectx` at exe
      # startup (the builder is emitted with a `CTX *_ectx` parameter).

      # const char* byte buffers (may contain NULs) with their length field.
      BYTES_LEN = {
        %w[node_str bytes]        => 'len',
        %w[node_str_frozen bytes] => 'len',
        %w[node_str_chilled bytes] => 'len',
        %w[node_str_frozen_dbg bytes] => 'len',
        %w[node_str_chilled_dbg bytes] => 'len',
        %w[node_str_freeze_lit bytes] => 'len',
        %w[node_str_enc bytes]    => 'len',
        %w[node_aref_str bytes]   => 'len',
        %w[node_regexp bytes]     => 'len',
      }.freeze

      # void* operands → emit helper + optional count expression (%{f} = field).
      VOIDP_EMIT = {
        %w[node_def opt_defaults] =>
          ['koruby_emit_opt_defaults', 'n->u.node_def.params_cnt - n->u.node_def.req_cnt'],
        %w[node_singleton_def opt_defaults] =>
          ['koruby_emit_opt_defaults', 'n->u.node_singleton_def.params_cnt - n->u.node_singleton_def.req_cnt'],
        %w[node_entry opt_defaults] =>
          ['koruby_emit_opt_defaults', 'n->u.node_entry.params_cnt - n->u.node_entry.req_cnt'],
        %w[node_def kw_info]              => ['koruby_emit_kw_info', nil],
        %w[node_singleton_def kw_info]    => ['koruby_emit_kw_info', nil],
        %w[node_entry kw_info]            => ['koruby_emit_kw_info', nil],
        %w[node_def param_info]           => ['koruby_emit_param_info', nil],
        %w[node_singleton_def param_info] => ['koruby_emit_param_info', nil],
        %w[node_entry param_info]         => ['koruby_emit_param_info', nil],
        %w[node_def locals_info]           => ['koruby_emit_locals_info', nil],
        %w[node_singleton_def locals_info] => ['koruby_emit_locals_info', nil],
        %w[node_entry locals_info]         => ['koruby_emit_locals_info', nil],
        %w[node_entry destructure_spec] =>
          ['koruby_emit_u8s', 'n->u.node_entry.destr_len'],
        %w[node_entry cap_ns]     => ['koruby_emit_u16s', 'n->u.node_entry.cap_depth'],
        %w[node_massign offsets]  => ['koruby_emit_i32s', 'n->u.node_massign.ntargets'],
        %w[node_massign_splat offsets] =>
          ['koruby_emit_i32s', 'n->u.node_massign_splat.npre + 1U + n->u.node_massign_splat.npost'],
        %w[node_massign_het descs] => ['koruby_emit_het_descs', 'n->u.node_massign_het.nt'],
        %w[node_attr descs]        => ['koruby_emit_attr_descs', 'n->u.node_attr.count'],
        %w[node_attr names]        => ['koruby_emit_syms', 'n->u.node_attr.nnames'],
        %w[node_match_pred desc]   => ['koruby_emit_pat', nil],
        %w[node_match_req desc]    => ['koruby_emit_pat', nil],
      }.freeze

      def build_emit_ast(node_name)
        return super if ref? || storageless?
        field = "n->u.#{node_name}.#{self.name}"
        if children?
          # Prints BOTH ALLOC args (array expr + count) — @eval_all is the sole
          # operand contributing two parameters.
          return "    koruby_emit_children(fp, #{field}, #{field}_cnt);"
        end
        return "    #{typed_c(:persist, field, node_name)}" if typed
        case storage_type
        when 'korb_value'
          "    koruby_emit_value(fp, #{field});"
        when 'const char *'
          if (len = BYTES_LEN[[node_name, self.name]])
            "    koruby_emit_cstr_len(fp, #{field}, n->u.#{node_name}.#{len});"
          else
            super   # NUL-terminated diagnostic strings (what / name)
          end
        when 'void *'
          helper, cnt = VOIDP_EMIT[[node_name, self.name]]
          unless helper
            raise ASTroGen::NodeDef::UnsupportedOperand,
                  "void * #{node_name}.#{self.name} has no embed emitter"
          end
          cnt ? "    #{helper}(fp, #{field}, #{cnt});" : "    #{helper}(fp, #{field});"
        else
          super
        end
      end
    end
  end
end
