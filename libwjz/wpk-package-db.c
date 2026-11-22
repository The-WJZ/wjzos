#define _GNU_SOURCE
#include "wpk-package-db.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <json-glib/json-glib.h>

static const char *json_get_str(JsonObject *obj, const char *key, const char *def) {
    if (json_object_has_member(obj, key)) {
        JsonNode *n = json_object_get_member(obj, key);
        if (n && JSON_NODE_HOLDS_VALUE(n)) return json_object_get_string_member(obj, key);
    }
    return def;
}
static gint64 json_get_int(JsonObject *obj, const char *key, gint64 def) {
    if (json_object_has_member(obj, key)) {
        JsonNode *n = json_object_get_member(obj, key);
        if (n && JSON_NODE_HOLDS_VALUE(n)) return json_object_get_int_member(obj, key);
    }
    return def;
}

PackageDB *pkgdb_open(const char *db_path) {
    PackageDB *db = calloc(1, sizeof(PackageDB));
    db->db_path = strdup(db_path);
    db->capacity = 64;
    db->pkgs = calloc(db->capacity, sizeof(InstalledPkg));
    gchar *c = NULL; gsize l; GError *err = NULL;
    if (!g_file_get_contents(db_path, &c, &l, &err)) { if (err) g_error_free(err); return db; }
    JsonParser *p = json_parser_new();
    if (!json_parser_load_from_data(p, c, l, &err)) { g_free(c); g_object_unref(p); if (err) g_error_free(err); return db; }
    JsonObject *root = json_node_get_object(json_parser_get_root(p));
    GList *members = json_object_get_members(root);
    for (GList *i = members; i; i = i->next) {
        const char *name = i->data;
        JsonObject *pkg = json_object_get_object_member(root, name);
        if (!pkg) continue;
        if (db->count >= db->capacity) { db->capacity *= 2; db->pkgs = realloc(db->pkgs, db->capacity * sizeof(InstalledPkg)); }
        InstalledPkg *p2 = &db->pkgs[db->count++];
        p2->name = strdup(name); p2->version = strdup(json_get_str(pkg, "version", "?"));
        p2->release = (int)json_get_int(pkg, "release", 1);
        p2->type = strdup(json_get_str(pkg, "type", "native"));
        p2->arch = strdup(json_get_str(pkg, "arch", "any"));
        p2->description = strdup(json_get_str(pkg, "description", ""));
        p2->installed_at = strdup(json_get_str(pkg, "installed_at", ""));
        p2->install_dir = strdup(json_get_str(pkg, "install_dir", ""));
        p2->source = strdup(json_get_str(pkg, "source", ""));
    }
    g_list_free(members); g_object_unref(p); g_free(c);
    return db;
}

void pkgdb_free(PackageDB *db) {
    if (!db) return;
    for (int i = 0; i < db->count; i++) {
        free(db->pkgs[i].name); free(db->pkgs[i].version); free(db->pkgs[i].type);
        free(db->pkgs[i].arch); free(db->pkgs[i].description); free(db->pkgs[i].installed_at);
        free(db->pkgs[i].install_dir); free(db->pkgs[i].source);
    }
    free(db->pkgs); free(db->db_path); free(db);
}

int pkgdb_add(PackageDB *db, const InstalledPkg *pkg) {
    char *n = strdup(pkg->name), *v = strdup(pkg->version), *t = strdup(pkg->type);
    char *a = strdup(pkg->arch), *d = strdup(pkg->description), *at = strdup(pkg->installed_at);
    char *dir = strdup(pkg->install_dir), *s = strdup(pkg->source);
    int rel = pkg->release;
    for (int i = 0; i < db->count; i++) {
        if (strcmp(db->pkgs[i].name, pkg->name) == 0) {
            free(db->pkgs[i].name); free(db->pkgs[i].version); free(db->pkgs[i].type);
            free(db->pkgs[i].arch); free(db->pkgs[i].description); free(db->pkgs[i].installed_at);
            free(db->pkgs[i].install_dir); free(db->pkgs[i].source);
            db->pkgs[i].name = n; db->pkgs[i].version = v; db->pkgs[i].release = rel;
            db->pkgs[i].type = t; db->pkgs[i].arch = a; db->pkgs[i].description = d;
            db->pkgs[i].installed_at = at; db->pkgs[i].install_dir = dir; db->pkgs[i].source = s;
            return pkgdb_save(db);
        }
    }
    if (db->count >= db->capacity) { db->capacity *= 2; db->pkgs = realloc(db->pkgs, db->capacity * sizeof(InstalledPkg)); }
    db->pkgs[db->count].name = n; db->pkgs[db->count].version = v; db->pkgs[db->count].release = rel;
    db->pkgs[db->count].type = t; db->pkgs[db->count].arch = a; db->pkgs[db->count].description = d;
    db->pkgs[db->count].installed_at = at; db->pkgs[db->count].install_dir = dir;
    db->pkgs[db->count].source = s; db->count++;
    return pkgdb_save(db);
}

int pkgdb_remove(PackageDB *db, const char *name) {
    for (int i = 0; i < db->count; i++) {
        if (strcmp(db->pkgs[i].name, name) == 0) {
            free(db->pkgs[i].name); free(db->pkgs[i].version); free(db->pkgs[i].type);
            free(db->pkgs[i].arch); free(db->pkgs[i].description); free(db->pkgs[i].installed_at);
            free(db->pkgs[i].install_dir); free(db->pkgs[i].source);
            memmove(&db->pkgs[i], &db->pkgs[i + 1], (db->count - i - 1) * sizeof(InstalledPkg));
            db->count--; return pkgdb_save(db);
        }
    }
    return -1;
}

const InstalledPkg *pkgdb_get(const PackageDB *db, const char *name) {
    for (int i = 0; i < db->count; i++) if (strcmp(db->pkgs[i].name, name) == 0) return &db->pkgs[i];
    return NULL;
}

int pkgdb_save(PackageDB *db) {
    JsonBuilder *b = json_builder_new();
    json_builder_begin_object(b);
    for (int i = 0; i < db->count; i++) {
        json_builder_set_member_name(b, db->pkgs[i].name);
        json_builder_begin_object(b);
        json_builder_set_member_name(b, "version"); json_builder_add_string_value(b, db->pkgs[i].version);
        json_builder_set_member_name(b, "release"); json_builder_add_int_value(b, db->pkgs[i].release);
        json_builder_set_member_name(b, "type"); json_builder_add_string_value(b, db->pkgs[i].type);
        json_builder_set_member_name(b, "arch"); json_builder_add_string_value(b, db->pkgs[i].arch);
        json_builder_set_member_name(b, "description"); json_builder_add_string_value(b, db->pkgs[i].description);
        json_builder_set_member_name(b, "installed_at"); json_builder_add_string_value(b, db->pkgs[i].installed_at);
        json_builder_set_member_name(b, "install_dir"); json_builder_add_string_value(b, db->pkgs[i].install_dir);
        json_builder_set_member_name(b, "source"); json_builder_add_string_value(b, db->pkgs[i].source);
        json_builder_end_object(b);
    }
    json_builder_end_object(b);
    JsonGenerator *g = json_generator_new();
    JsonNode *root = json_builder_get_root(b);
    json_generator_set_root(g, root); json_generator_set_pretty(g, TRUE);
    gchar *str = json_generator_to_data(g, NULL);
    gchar *dir = g_path_get_dirname(db->db_path);
    g_mkdir_with_parents(dir, 0755); g_free(dir);
    FILE *f = fopen(db->db_path, "w");
    if (!f) { g_free(str); json_node_free(root); g_object_unref(g); g_object_unref(b); return -1; }
    fputs(str, f); fclose(f);
    g_free(str); json_node_free(root); g_object_unref(g); g_object_unref(b);
    return 0;
}

void pkgdb_list(const PackageDB *db, bool verbose) {
    if (db->count == 0) { printf("  没有安装任何 .wpk 包\n"); return; }
    printf("\n  共 %d 个包\n\n", db->count);
    printf("  %-22s %-14s %-10s %-10s %s\n", "名称", "版本", "类型", "架构", "描述");
    for (int i = 0; i < db->count; i++) {
        const InstalledPkg *p = &db->pkgs[i];
        char ver[32]; snprintf(ver, sizeof(ver), "%s-%d", p->version, p->release);
        const char *col = "";
        if (strcmp(p->type, "native") == 0) col = "\033[32m";
        if (strcmp(p->type, "android") == 0) col = "\033[33m";
        if (strcmp(p->type, "windows") == 0) col = "\033[34m";
        printf("  %-22s %-14s %s%-10s\033[0m %-10s %.30s\n", p->name, ver, col, p->type, p->arch, p->description);
        if (verbose) printf("    安装于: %s\n    目录: %s\n", p->installed_at, p->install_dir);
    }
    printf("\n");
}