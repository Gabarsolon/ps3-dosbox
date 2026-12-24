/* C library functions the core uses and the PS3DK newlib does not have. */
#include <string.h>
#include <sys/time.h>
#include <sys/timeb.h>

int ftime(struct timeb *tb)
{
   struct timeval t;
   if (gettimeofday(&t, 0))
      return -1;
   memset(tb, 0, sizeof(*tb));
   tb->time    = t.tv_sec;
   tb->millitm = t.tv_usec / 1000;
   return 0;
}

char *dirname(char *path)
{
   char *slash = path ? strrchr(path, '/') : 0;
   if (!slash)
      return (char*)".";
   if (slash == path)
      slash++;
   *slash = 0;
   return path;
}
