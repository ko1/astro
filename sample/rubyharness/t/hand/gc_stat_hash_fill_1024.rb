# GC.stat(hash) writes every key into the given Hash and returns it; GC.stat(:key) / unknown key (2026-10-24).
h = {}
r = GC.stat(h)
p r.equal?(h), h.key?(:count), h.key?(:total_allocated_objects), h.key?(:heap_live_slots), h.size == GC.stat.size
h2 = { count: -1, mine: 1 }
GC.stat(h2)
p h2[:count] >= 0, h2[:mine]
p GC.stat(:count).is_a?(Integer), (GC.stat(:no_such_key) rescue $!.class)
