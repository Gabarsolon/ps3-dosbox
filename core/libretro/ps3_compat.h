#ifndef PS3_COMPAT_H
#define PS3_COMPAT_H
/* The PS3DK headers remove the usual names of the seconds members of struct
   stat, because they also occur in sysFSStat. Bring them back afterwards. */
#include <sys/stat.h>
#include <lv2/sysfs.h>
#define st_atime st_atim.tv_sec
#define st_mtime st_mtim.tv_sec
#define st_ctime st_ctim.tv_sec
#endif
