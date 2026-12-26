#pragma once
extern "C" int Bsd_Errno(void);
#define errno       (Bsd_Errno())
#define EWOULDBLOCK 35
#define ERANGE      34
