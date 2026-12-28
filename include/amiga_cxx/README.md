The C++ library for the Amiga's build of GGPO-X (`make -f Makefile.amiga NETPLAY=1`), and only that:
the toolchain has a C++ compiler and no libstdc++. What GGPO-X uses of each header, nothing more
(docs/AMIGA_NETPLAY.md). The C names are `include/amiga_libc`'s; the sockets are `src/amiga_bsd.c`'s.
