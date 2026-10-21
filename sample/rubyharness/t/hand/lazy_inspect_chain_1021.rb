# Enumerator::Lazy#inspect names its chain: each op wraps the one before it, take / drop / grep show their argument.
p (1..10).lazy, (1..10).lazy.map {}, (1..10).lazy.map {}.select {}, [1,2].lazy.take(3), (1..).lazy.filter_map {}
p (1..3).lazy.grep(1), (1..3).lazy.drop(1).reject {}, (1..3).lazy.take_while {}.drop_while {}, (1..3).lazy.compact
p (1..3).lazy.take_while {}.drop_while {}, (1..3).lazy.compact, (1..3).lazy.grep_v(2) { _1 }
