#include "app.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>

static s32 fd = -1;

void log_open(void) {
	sysLv2FsMkdir(DATA_DIR, 0777);
	// the log of the time before stays, also when the app starts itself again
	sysLv2FsUnlink(DATA_DIR "/ps3-dosbox-before.log");
	sysLv2FsRename(DATA_DIR "/ps3-dosbox.log", DATA_DIR "/ps3-dosbox-before.log");
	if (sysLv2FsOpen(DATA_DIR "/ps3-dosbox.log", SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &fd, 0666, NULL, 0)) fd = -1;
}

void log_line(const char* fmt, ...) {
	char line[600];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line) - 1, fmt, ap);
	va_end(ap);
	size_t n = strlen(line);
	if (!n || line[n - 1] != '\n') line[n++] = '\n';
	// written directly, so that the lines before a crash are kept
	u64 written;
	if (fd >= 0) sysLv2FsWrite(fd, line, n, &written);
}
