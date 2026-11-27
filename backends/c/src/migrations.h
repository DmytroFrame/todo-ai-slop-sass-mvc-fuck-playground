#ifndef TASKLY_MIGRATIONS_H
#define TASKLY_MIGRATIONS_H

#include <stddef.h>

/* One file of spec/db/migrations/postgres, embedded at build time. */
typedef struct {
    int version;               /* NNNN from NNNN_name.sql */
    const char *name;          /* "name" from NNNN_name.sql */
    const unsigned char *sql;  /* exact file bytes (checksummed) */
    size_t len;
} migration_t;

extern const migration_t MIGRATIONS[];  /* in version order */
extern const int MIGRATION_COUNT;

#endif
