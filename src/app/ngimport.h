/* GΔGE game import (see ngimport.c) */
#ifndef NGIMPORT_H
#define NGIMPORT_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { int added, known, broken, foreign, packages; } ngi_stats;
typedef void (*ngi_log_fn)(void *ctx, const char *msg);
/* the library folder in use, "<drive>/GAGE/games": E:, F:, else C:/Data; created if missing */
const char *ngi_library(void);
const char *ngi_games_dir(int i);
void ngi_scan_library(ngi_stats *st, ngi_log_fn log, void *ctx);
/* free bytes on the drive of a path, -1 = unknown */
typedef double (*ngi_free_fn)(const char *path);
void ngi_set_free(ngi_free_fn f);
/* walk the roots (NULL-terminated), copy every game found into dest/<Game>/ */
void ngi_scan(const char *const *roots, const char *dest, ngi_stats *st, ngi_log_fn log, void *ctx);
/* one file or folder the user chose */
int ngi_import_file(const char *path, const char *dest, ngi_stats *st, ngi_log_fn log, void *ctx);
int strcasecmp_ngi(const char *a, const char *b);
int strncasecmp_ngi(const char *a, const char *b, size_t n);
#ifdef __cplusplus
}
#endif
#endif
