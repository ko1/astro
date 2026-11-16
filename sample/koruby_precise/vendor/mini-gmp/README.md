# Vendored from GMP 6.3.0 (mini-gmp/)

The `BIGNUM=minigmp` backend (builtins/bignum_minigmp.h) uses mini-gmp, a small subset of GMP that needs nothing else. It is the arbitrary-precision Integer for builds that cannot bring in libgmp, such as wasm32 (wasi/, the AST bonsai `koruby.wasm`).

| file | used for |
|---|---|
| `mini-gmp.c` / `mini-gmp.h` | mpz (Integer) |
| `mini-mpq.c` / `mini-mpq.h` | mpq (inside Rational) |
| `README` | mini-gmp's own README |

Copied unchanged from `mini-gmp/` of gmp-6.3.0.tar.xz (sha256 `a3c2b80201b89e68616f4ad30bc66aee4927c3ce50e33929ca819d5c43538898`, from ftp.gnu.org/gnu/gmp/).

## License

mini-gmp is part of the GNU MP Library, licensed under **LGPLv3+ or GPLv2+** (see the header of each file). The full texts sit beside it: `COPYING.LESSERv3` (LGPLv3), `COPYINGv3` (GPLv3, which LGPLv3 builds on) and `COPYINGv2` (GPLv2).

A binary that links it statically, such as `wasi/bonsai/koruby.wasm`, is an LGPLv3 "Combined Work". This repository ships the complete source, including this directory, and the build steps (`make -C wasi bonsai`), so anyone can rebuild it with a modified mini-gmp.
