#pragma once
#include <stdbool.h>
#include <stddef.h>
bool normalize_sample(const char *sample, char *path, size_t capacity);
bool deploy_sample(const char *path);
bool inspect_sample(const char *path);
bool gun_sample(const char *path);
unsigned action_sample(const char *path);
