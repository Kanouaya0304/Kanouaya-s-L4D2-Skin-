#pragma once
#include <stddef.h>
enum { PLUGIN_PATH_SIZE = 1024 };
wchar_t *plugin_log_path(void);
void log_line(const char *format, ...);
