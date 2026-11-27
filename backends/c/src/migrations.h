#ifndef TASKLY_MIGRATIONS_H
#define TASKLY_MIGRATIONS_H

#include <stddef.h>

/* One file of spec/db/migrations/<engine>, embedded at build time. */
typedef struct {
    int version;               /* NNNN from NNNN_name.sql */
    const char *name;          /* "name" from NNNN_name.sql */
    const unsigned char *sql;  /* exact file bytes (checksummed) */
    size_t len;
} migration_t;

/* In version order. */
extern const migration_t MIGRATIONS_POSTGRES[];
extern const int MIGRATION_COUNT_POSTGRES;
extern const migration_t MIGRATIONS_SQLITE[];
extern const int MIGRATION_COUNT_SQLITE;

#endif
