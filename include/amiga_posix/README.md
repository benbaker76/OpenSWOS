The POSIX headers GGPO-X and the game's own link (`src/p2p_link.c`) ask for, on the Amiga's netplay
build (`make -f Makefile.amiga NETPLAY=1`), and only what they use. C and C++ both. What they declare
is in `src/amiga_bsd.c`, on bsdsocket.library and timer.device (docs/AMIGA_NETPLAY.md).
