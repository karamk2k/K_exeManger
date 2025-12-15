#include <stdio.h>
#include <unistd.h>
#include <sys/stat.h>
#include <time.h>
#include <limits.h>
#include <ftw.h>
#include <sys/types.h>
#include <dirent.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <ctype.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef struct desktop_app {
    int id;
    char *name; /* parsed Name= field */
    char *exec; /* parsed Exec= field */
    char *path; /* full path to .desktop file */
} desktop_app;

typedef struct desktop_apps {
    desktop_app *items;
    int count;
    int capacity;
} desktop_apps;

static void init_apps(desktop_apps *apps) {
    apps->items = NULL;
    apps->count = 0;
    apps->capacity = 0;
}

static int ensure_capacity(desktop_apps *apps) {
    if (apps->count < apps->capacity) return 1;
    int newcap = apps->capacity ? apps->capacity * 2 : 16;
    desktop_app *n = realloc(apps->items, newcap * sizeof(desktop_app));
    if (!n) return 0;
    apps->items = n;
    apps->capacity = newcap;
    return 1;
}

/* forward decl for sanitizer used in add_app */
static char *sanitize_exec(const char *s);

static void add_app(desktop_apps *apps, int id, const char *name) {
    if (!ensure_capacity(apps)) return;
    apps->items[apps->count].id = id;
    apps->items[apps->count].path = strdup(name);
    apps->items[apps->count].name = NULL;
    apps->items[apps->count].exec = NULL;
    /* parse .desktop file for Name and Exec */
    {
        FILE *f = fopen(name, "r");
        if (f) {
            char *line = NULL;
            size_t llen = 0;
            ssize_t nread;
            while ((nread = getline(&line, &llen, f)) != -1) {
                /* trim trailing newline/carriage */
                while (nread > 0 && (line[nread-1] == '\n' || line[nread-1] == '\r')) {
                    line[--nread] = '\0';
                }
                if (!apps->items[apps->count].name && strncmp(line, "Name=", 5) == 0) {
                    apps->items[apps->count].name = strdup(line + 5);
                } else if (!apps->items[apps->count].exec && strncmp(line, "Exec=", 5) == 0) {
                    char *raw = strdup(line + 5);
                    if (raw) {
                        char *clean = sanitize_exec(raw);
                        free(raw);
                        apps->items[apps->count].exec = clean;
                    } else {
                        apps->items[apps->count].exec = NULL;
                    }
                }
                if (apps->items[apps->count].name && apps->items[apps->count].exec) break;
            }
            free(line);
            fclose(f);
        }
    }
    /* fallback to filename if Name not found */
    if (!apps->items[apps->count].name) {
        const char *b = strrchr(name, '/');
        if (b) b++;
        else b = name;
        apps->items[apps->count].name = strdup(b);
    }
    apps->count++;
}

desktop_app get_by_id(int id, desktop_apps *apps) {
    for (int i = 0; i < apps->count; i++) {
        if (apps->items[i].id == id) return apps->items[i];
    }
    desktop_app empty = { -1, NULL, NULL, NULL };
    return empty;
}

void free_apps(desktop_apps *apps) {
    if (!apps->items) return;
    for (int i = 0; i < apps->count; i++) {
        free(apps->items[i].name);
        free(apps->items[i].exec);
        free(apps->items[i].path);
    }
    free(apps->items);
    apps->items = NULL;
    apps->count = 0;
    apps->capacity = 0;
}

void free_app_by_id(int id, desktop_apps *apps) {
    for (int i = 0; i < apps->count; i++) {
        if (apps->items[i].id == id) {
            free(apps->items[i].name);
            free(apps->items[i].exec);
            free(apps->items[i].path);
            for (int j = i; j < apps->count - 1; j++) {
                apps->items[j] = apps->items[j + 1];
            }
            apps->count--;
            return;
        }
    }
}

void list_desktop_files(const char *dir_path, desktop_apps *apps) {
    DIR *dir = opendir(dir_path);
    if (!dir) {
        fprintf(stderr, "warning: cannot open '%s': %s\n", dir_path, strerror(errno));
        return;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strstr(entry->d_name, ".desktop")) {
            int id = apps->count; /* sequential id */
            char full[PATH_MAX];
            if (snprintf(full, sizeof(full), "%s/%s", dir_path, entry->d_name) < (int)sizeof(full)) {
                add_app(apps, id, full);
            } else {
                fprintf(stderr, "warning: path too long, skipping %s/%s\n", dir_path, entry->d_name);
            }
        }
    }
    closedir(dir);
}

/* Build a list of standard desktop directories from XDG env vars and scan them. */
int scan_desktop_dirs(desktop_apps *apps) {
    const char *xdg_data_home = getenv("XDG_DATA_HOME");
    const char *xdg_data_dirs = getenv("XDG_DATA_DIRS");
    char path[PATH_MAX];
    int scanned = 0;

    /* XDG_DATA_HOME (default ~/.local/share) */
    if (!xdg_data_home) {
        const char *home = getenv("HOME");
        if (home) {
            snprintf(path, sizeof(path), "%s/.local/share/applications", home);
            list_desktop_files(path, apps);
            scanned++;
        }
    } else {
        snprintf(path, sizeof(path), "%s/applications", xdg_data_home);
        list_desktop_files(path, apps);
        scanned++;
    }

    /* XDG_DATA_DIRS (colon-separated), default /usr/local/share:/usr/share */
    if (!xdg_data_dirs) xdg_data_dirs = "/usr/local/share:/usr/share";

    char *dirs = strdup(xdg_data_dirs);
    if (!dirs) {
        fprintf(stderr, "error: strdup failed for XDG_DATA_DIRS\n");
        return scanned;
    }
    char *token = strtok(dirs, ":");
    while (token) {
        snprintf(path, sizeof(path), "%s/applications", token);
        list_desktop_files(path, apps);
        scanned++;
        token = strtok(NULL, ":");
    }
    free(dirs);
    return scanned;
}

static int strcasestr_contains(const char *hay, const char *needle) {
    if (!hay || !needle) return 0;
    size_t hn = strlen(hay), nn = strlen(needle);
    if (nn == 0) return 1;
    for (size_t i = 0; i + nn <= hn; i++) {
        size_t j;
        for (j = 0; j < nn; j++) {
            if (tolower((unsigned char)hay[i+j]) != tolower((unsigned char)needle[j])) break;
        }
        if (j == nn) return 1;
    }
    return 0;
}

/* forward decl */
static char *sanitize_exec(const char *s);

/* Remove desktop Exec field codes (like %U, %f) and @@ markers, compress spaces. */
static char *sanitize_exec(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *tmp = malloc(n + 1);
    if (!tmp) return NULL;
    size_t o = 0;
    int started = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '%') {
            if (i + 1 < n) i++; /* skip the field code char */
            continue;
        }
        if (c == '@') continue; /* skip @@ markers */
        if (c == '\t' || c == '\r') c = ' ';
        if (c == ' ') {
            if (!started) continue; /* skip leading spaces */
            if (o > 0 && tmp[o-1] == ' ') continue; /* compress */
            tmp[o++] = ' ';
        } else {
            tmp[o++] = c;
            started = 1;
        }
    }
    if (o > 0 && tmp[o-1] == ' ') o--; /* trim trailing */
    tmp[o] = '\0';
    char *res = realloc(tmp, o + 1);
    return res ? res : tmp;
}

static void print_usage_and_list(desktop_apps *apps) {
    printf("Usage: %s [options]\n", "./main");
    printf("Options:\n");
    printf("  -h, --help       Show this help and list available entries\n");
    printf("  -s=QUERY         Search entries by name/exec/path (case-insensitive)\n");
    printf("  -a, --all        Show all entries\n");
    printf("  -d=ID            Delete entry by id (removes the .desktop file)\n");
    printf("  -i=EXEC|ICON|NAME  Insert new app: create .desktop pointing to EXEC; optional ICON path and NAME\n");
    printf("\nAvailable entries:\n");
    for (int i = 0; i < apps->count; i++) {
        printf("%3d: %s\n", apps->items[i].id, apps->items[i].name ? apps->items[i].name : apps->items[i].path);
    }
}

/* Create a simple .desktop file pointing to `exec_path` in the user's applications dir.
    Optional `icon_path` and `display_name` may be provided. out_path (if non-NULL)
    will contain the created full path. Returns 0 on success. */
static int create_desktop_file(const char *exec_path, const char *icon_path, const char *display_name, char *out_path, size_t out_sz) {
    const char *xdg = getenv("XDG_DATA_HOME");
    char target_dir[PATH_MAX];
    if (xdg && xdg[0]) {
        snprintf(target_dir, sizeof(target_dir), "%s/applications", xdg);
    } else {
        const char *home = getenv("HOME");
        if (!home) return -1;
        snprintf(target_dir, sizeof(target_dir), "%s/.local/share/applications", home);
    }
    /* try to create the dir if it doesn't exist */
    if (mkdir(target_dir, 0755) && errno != EEXIST) {
        /* ignore errors if exists */
    }

    /* check if a .desktop already references this exec (avoid duplicates) */
    {
        DIR *d = opendir(target_dir);
        if (d) {
            struct dirent *e;
            char buf[PATH_MAX];
            char *san = sanitize_exec(exec_path);
            while ((e = readdir(d)) != NULL) {
                if (!strstr(e->d_name, ".desktop")) continue;
                if (snprintf(buf, sizeof(buf), "%s/%s", target_dir, e->d_name) >= (int)sizeof(buf)) continue;
                FILE *f = fopen(buf, "r");
                if (!f) continue;
                char *line = NULL; size_t llen = 0; ssize_t nread;
                while ((nread = getline(&line, &llen, f)) != -1) {
                        if (strncmp(line, "Exec=", 5) == 0) {
                            /* try exact match first (trim newline) */
                            char *val = line + 5;
                            size_t vlen = strlen(val);
                            while (vlen > 0 && (val[vlen-1] == '\n' || val[vlen-1] == '\r')) val[--vlen] = '\0';
                            if (strcmp(val, exec_path) == 0) {
                                if (out_path && out_sz>0) strncpy(out_path, buf, out_sz-1);
                                if (out_path) out_path[out_sz-1] = '\0';
                                free(line);
                                fclose(f);
                                closedir(d);
                                free(san);
                                return 1;
                            }
                            /* fallback to sanitized compare */
                            char *raw = strdup(val);
                            if (raw) {
                                char *clean = sanitize_exec(raw);
                                free(raw);
                                if (clean && san && strcmp(clean, san) == 0) {
                                    if (out_path && out_sz>0) strncpy(out_path, buf, out_sz-1);
                                    if (out_path) out_path[out_sz-1] = '\0';
                                    free(clean);
                                    free(line);
                                    fclose(f);
                                    closedir(d);
                                    free(san);
                                    return 1;
                                }
                                free(clean);
                            }
                        }
                }
                free(line);
                fclose(f);
            }
            free(san);
            closedir(d);
        }
    }

    /* if icon_path not provided, search only in the exec's directory for .svg/.png (prefer .svg) */
    char *found_icon = NULL;
    if (!icon_path || !icon_path[0]) {
        char dirbuf[PATH_MAX];
        const char *slash = strrchr(exec_path, '/');
        if (slash) {
            size_t len = slash - exec_path;
            if (len >= sizeof(dirbuf)) len = sizeof(dirbuf) - 1;
            memcpy(dirbuf, exec_path, len);
            dirbuf[len] = '\0';
        } else {
            snprintf(dirbuf, sizeof(dirbuf), ".");
        }
        DIR *d = opendir(dirbuf);
        if (d) {
            struct dirent *ent;
            /* prefer svg first */
            while ((ent = readdir(d)) != NULL) {
                size_t ln = strlen(ent->d_name);
                if (ln > 4 && strcasecmp(ent->d_name + ln - 4, ".svg") == 0) {
                    char full[PATH_MAX]; snprintf(full, sizeof(full), "%s/%s", dirbuf, ent->d_name);
                    found_icon = strdup(full); break;
                }
            }
            if (!found_icon) {
                rewinddir(d);
                while ((ent = readdir(d)) != NULL) {
                    size_t ln = strlen(ent->d_name);
                    if (ln > 4 && strcasecmp(ent->d_name + ln - 4, ".png") == 0) {
                        char full[PATH_MAX]; snprintf(full, sizeof(full), "%s/%s", dirbuf, ent->d_name);
                        found_icon = strdup(full); break;
                    }
                }
            }
            closedir(d);
        }
    }

    const char *base = strrchr(exec_path, '/');
    if (base) base++; else base = exec_path;
    char namebuf[256];
    /* replace spaces with - in base for filename */
    size_t bi = 0;
    for (size_t i = 0; i < strlen(base) && bi + 1 < sizeof(namebuf); i++) {
        char c = base[i];
        namebuf[bi++] = (c == ' ') ? '-' : c;
    }
    namebuf[bi] = '\0';

    time_t t = time(NULL);
    char candidate[PATH_MAX];
    for (int attempt = 0; attempt < 10; attempt++) {
        snprintf(candidate, sizeof(candidate), "%s/%s-%ld-%d.desktop", target_dir, namebuf, (long)t, attempt);
        if (access(candidate, F_OK) != 0) break;
    }

    FILE *f = fopen(candidate, "w");
    if (!f) {
        if (found_icon) free(found_icon);
        return -1;
    }
    const char *display = display_name ? display_name : base;
    const char *icon_to_use = icon_path;
    if (found_icon) icon_to_use = found_icon;
    fprintf(f, "[Desktop Entry]\nType=Application\nName=%s\nExec=%s\n", display, exec_path);
    if (icon_to_use && icon_to_use[0]) fprintf(f, "Icon=%s\n", icon_to_use);
    fprintf(f, "Terminal=false\nCategories=Utility;\n");
    fclose(f);
    chmod(candidate, 0644);
    if (out_path && out_sz > 0) strncpy(out_path, candidate, out_sz-1);
    if (out_path) out_path[out_sz-1] = '\0';
    if (found_icon) free(found_icon);
    return 0;
}

/* Delete .desktop file at given index in apps (index, not id). Returns 0 on success. */
static int delete_index(int index, desktop_apps *apps) {
    if (!apps || index < 0 || index >= apps->count) return -1;
    const char *p = apps->items[index].path;
    if (p) {
        if (unlink(p) != 0) return -1;
    }
    /* free and shift */
    free(apps->items[index].name);
    free(apps->items[index].exec);
    free(apps->items[index].path);
    for (int j = index; j < apps->count - 1; j++) apps->items[j] = apps->items[j+1];
    apps->count--;
    return 0;
}

int main(int argc, char **argv) {
    desktop_apps apps;
    init_apps(&apps);

    int scanned = scan_desktop_dirs(&apps);
    if (scanned == 0) {
        fprintf(stderr, "warning: no desktop directories scanned; check XDG vars or default locations\n");
    }

    /* parse CLI args */
    char *search = NULL;
    int show_help = 0;
    int show_all = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            show_help = 1;
        } else if (strcmp(argv[i], "-a") == 0 || strcmp(argv[i], "--all") == 0) {
            show_all = 1;
        } else if (strncmp(argv[i], "-d=", 3) == 0) {
            /* delete by id */
            char *arg = argv[i] + 3;
            char *endp = NULL;
            long id = strtol(arg, &endp, 10);
            if (endp == arg) {
                fprintf(stderr, "warning: invalid id for -d: %s\n", arg);
            } else {
                if (delete_index((int)id, &apps) == 0) {
                    printf("deleted entry %ld\n", id);
                } else {
                    fprintf(stderr, "error: failed to delete entry %ld\n", id);
                }
                free(search);
                free_apps(&apps);
                return 0;
            }
        } else if (strncmp(argv[i], "-s=", 3) == 0) {
            free(search);
            search = strdup(argv[i] + 3);
        } else if (strncmp(argv[i], "--search=", 9) == 0) {
            free(search);
            search = strdup(argv[i] + 9);
        } else if (strncmp(argv[i], "-i=", 3) == 0) {
            char *execarg = argv[i] + 3;
            /* support optional ICON and NAME separated by '|' : EXEC|ICON|NAME */
            char *copy = strdup(execarg);
            char *parts[3] = {NULL, NULL, NULL};
            int pi = 0;
            char *tok = strtok(copy, "|");
            while (tok && pi < 3) { parts[pi++] = tok; tok = strtok(NULL, "|"); }
            const char *execp = parts[0];
            const char *iconp = parts[1];
            const char *namep = parts[2];
            char newpath[PATH_MAX];
            int rc = create_desktop_file(execp, iconp, namep, newpath, sizeof(newpath));
            if (rc == 0) {
                printf("created: %s\n", newpath);
                int id = apps.count;
                add_app(&apps, id, newpath);
            } else if (rc == 1) {
                printf("exists: %s\n", newpath);
                int id = apps.count;
                add_app(&apps, id, newpath);
            } else {
                fprintf(stderr, "error: failed to create desktop file for %s\n", execp);
            }
            free(copy);
            free(search);
            free_apps(&apps);
            return 0;
        } else if (strcmp(argv[i], "-s") == 0) {
            if (i + 1 < argc) {
                free(search);
                search = strdup(argv[++i]);
            } else {
                fprintf(stderr, "warning: -s requires an argument\n");
            }
        } else {
            fprintf(stderr, "warning: unknown argument '%s'\n", argv[i]);
        }
    }

    if (show_help) {
        print_usage_and_list(&apps);
        free(search);
        free_apps(&apps);
        return 0;
    }

    int found = 0;
    for (int i = 0; i < apps.count; i++) {
        int match = 0;
        if (search) {
            if (strcasestr_contains(apps.items[i].name, search)) match = 1;
            else if (strcasestr_contains(apps.items[i].exec, search)) match = 1;
            else if (strcasestr_contains(apps.items[i].path, search)) match = 1;
        } else if (show_all) {
            match = 1;
        }

        if (match) {
            printf("%d: %s\n    exec: %s\n    path: %s\n", apps.items[i].id,
                   apps.items[i].name ? apps.items[i].name : "(unknown)",
                   apps.items[i].exec ? apps.items[i].exec : "(none)",
                   apps.items[i].path ? apps.items[i].path : "(none)");
            found++;
        }
    }

    if (search && found == 0) {
        printf("No matches for '%s'\n", search);
    }

    free(search);
    free_apps(&apps);
    return 0;
}

