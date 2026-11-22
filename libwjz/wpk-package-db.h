#ifndef WPK_PACKAGE_DB_H
#define WPK_PACKAGE_DB_H

#include <stdbool.h>

typedef struct {
    char *name;
    char *version;
    int   release;
    char *type;
    char *arch;
    char *description;
    char *installed_at;
    char *install_dir;
    char *source;
} InstalledPkg;

typedef struct {
    InstalledPkg *pkgs;
    int count;
    int capacity;
    char *db_path;
} PackageDB;

PackageDB         *pkgdb_open(const char *db_path);
void               pkgdb_free(PackageDB *db);
int                pkgdb_add(PackageDB *db, const InstalledPkg *pkg);
int                pkgdb_remove(PackageDB *db, const char *name);
const InstalledPkg *pkgdb_get(const PackageDB *db, const char *name);
int                pkgdb_save(PackageDB *db);
void               pkgdb_list(const PackageDB *db, bool verbose);

#endif